// Execute the actual loopback launchers. Never accept a deployed host,
// account, database or production target in this disposable private test.
import assert from 'node:assert/strict';
import { createHash, randomBytes } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { chmod, copyFile, lstat, mkdir, mkdtemp, readFile, readlink, realpath, rm } from 'node:fs/promises';
import http from 'node:http';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { planCoexistence, checkExistingStateSeparation } from '../../tools/candidate/coexistence.mjs';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { startWorldHost } from '../../tools/client/serve.mjs';
import { installNativeUiObserver, readNativeUi } from '../../tools/client/native-ui.mjs';
import { verifyModernClient } from '../../tools/candidate/modern35-identity.mjs';
import { candidateIdentity } from '../../tools/candidate/native-preview.mjs';

const {
  WORLD_DUAL_LEGACY_BINARY:legacyInput, WORLD_STAGING_PREVIOUS_BINARY:previousInput,
  WORLD_CANDIDATE_GATEWAY_BINARY:stagedInput, WORLD_CANDIDATE_ASSETS:assets,
  WORLD_MODERN35_ASSETS:modern, WORLD_BROWSER:executablePath,
}=process.env;
const hash=bytes=>createHash('sha256').update(bytes).digest('hex');
const hashFile=async file=>hash(await readFile(file));
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
async function until(read,why,timeout=9000) {
  const deadline=Date.now()+timeout;
  do {
    const result=await read();
    if(result)return result;
    await delay(60);
  } while(Date.now()<deadline);
  throw Error(why);
}
const SEED_LEGACY='StageLegacy', SEED_CANDIDATE='StageM28';
const dbName='cf6185d2-preview.sqlite3';

function sqlite(operation,file,to='') {
  return JSON.parse(execFileSync('python3',['-c',"import hashlib, json, sqlite3, sys\nfrom pathlib import Path\nop, rawfile, dest = sys.argv[1:]\nfile = Path(rawfile)\nif op == 'negative-clone':\n    with sqlite3.connect(file) as db:\n        cur = db.execute('UPDATE cf_preview_name SET nickname=? WHERE slot=1', ('WrongStage',))\n        assert cur.rowcount == 1\n    print('{}')\nelse:\n    with sqlite3.connect(file.as_uri()+'?mode=ro', uri=True) as db:\n        assert db.execute('PRAGMA integrity_check').fetchone() == ('ok',)\n        if op == 'backup':\n            with sqlite3.connect(dest) as copy:\n                db.backup(copy)\n            print('{}')\n        else:\n            actor, who = db.execute('SELECT actor, nickname FROM cf_preview_guest JOIN cf_preview_name USING(slot) WHERE slot=1').fetchone()\n            assert isinstance(actor, bytes) and actor\n            print(json.dumps({'appId':db.execute('PRAGMA application_id').fetchone()[0],\n              'schema':db.execute('PRAGMA user_version').fetchone()[0],\n              'nickname':who,'actorSize':len(actor),'actorSha':hashlib.sha256(actor).hexdigest()}))\n",operation,file,to],
    {encoding:'utf8',timeout:5000,stdio:['ignore','pipe','pipe']}));
}
async function backup(source,target) {
  const from=await lstat(source);
  assert.ok(from.isFile()&&from.nlink===1&&await realpath(source)===source);
  await assert.rejects(lstat(target),{code:'ENOENT'});
  sqlite('backup',source,target);
  await chmod(target,0o600);
  assert.deepEqual(sqlite('summary',target),sqlite('summary',source));
}
async function sqliteIdentity(file) {
  const observed={};
  for(const suffix of ['','-wal','-shm','-journal']) {
    const p=file+suffix;
    try {
      const st=await lstat(p,{bigint:true});
      assert.ok(st.isFile() && st.nlink===1n && await realpath(p)===p);
      observed[suffix]=[String(st.dev),String(st.ino),String(st.size),String(st.mtimeNs),await hashFile(p)];
    } catch (error) { if (!suffix || error.code!=='ENOENT') throw error; }
  }
  return observed;
}
async function installBinary(directory,incoming,name) {
  const final=path.join(directory,name);
  const sha=await hashFile(incoming);
  await copyFile(incoming,final);
  await chmod(final,0o700);
  assert.equal(await hashFile(final),sha);
  return {path:final,sha};
}
async function httpHealth(url,route) {
  const r=await fetch(new URL(route,url),{signal:AbortSignal.timeout(4500),redirect:'error'});
  assert.equal(r.status,200);
  return r.json();
}
async function retainedLegacySocket(url) {
  return new Promise((resolve,reject)=>{
    const request=http.get(new URL('/world/socket/world-latency',url),{
      headers:{Origin:new URL(url).origin,Upgrade:'websocket',Connection:'Upgrade',
        'Sec-WebSocket-Key':randomBytes(16).toString('base64'),'Sec-WebSocket-Version':'13'},
    });
    request.setTimeout(4000,()=>request.destroy(new Error('Old latency socket timed out')));
    request.once('error',reject);
    request.once('response',res=>{res.resume();reject(new Error('Old WebSocket not upgraded: '+res.statusCode));});
    request.once('upgrade',(response,socket)=>{
      socket.setTimeout(0);
      if(response.statusCode!==101){socket.destroy();reject(new Error('Wrong old WebSocket status'));return;}
      resolve(socket);
    });
  });
}
async function ping(socket) {
  const label=randomBytes(3), mask=randomBytes(4);
  const payload=Buffer.from(label.map((v,i)=>v^mask[i]));
  await new Promise((resolve,reject)=>{
    let bytes=Buffer.alloc(0);
    const timer=setTimeout(()=>finish(new Error('The unchanged old WebSocket did not answer')),4000);
    const finish=error=>{
      clearTimeout(timer);
      socket.off('data',received);socket.off('close',closed);socket.off('error',finish);
      if(error)reject(error);else resolve();
    };
    const closed=()=>finish(new Error('The unchanged old WebSocket was disconnected'));
    const received=chunk=>{
      bytes=Buffer.concat([bytes,chunk]);
      if(bytes.length>=5) {
        try {
          assert.equal(bytes[0],0x8a);assert.equal(bytes[1],3);
          assert.deepEqual(bytes.subarray(2,5),label);finish();
        } catch(error) {finish(error);}
      }
    };
    socket.on('data',received);
    socket.once('close',closed);socket.once('error',finish);
    socket.write(Buffer.concat([Buffer.from([0x89,0x83]),mask,payload]));
  });
}

async function ready(page,url,allowName=false) {
  await page.goto(url);
  const actual=async(...names)=>(await readNativeUi(page,450)).find(r=>names.includes(r.text));
  const wait=async(...names)=>{
    const limit=Date.now()+11000;
    do {
      const found=await actual(...names);
      if(found)return found;
      await delay(70);
    }while(Date.now()<limit);
    throw Error('Missing local native state: '+names.join('/'));
  };
  const click=async label=>{
    await page.mouse.move(label.x,label.y);
    await delay(120);
    const fresh=await wait(label.text);
    await page.mouse.click(fresh.x,fresh.y,{delay:60});
  };
  let entry=await wait('Play as guest','OK','Ready');
  if(entry.text==='Play as guest'){
    await click(entry);entry=await wait('OK','Ready');
  }
  if(entry.text==='OK') {
    assert.ok(allowName,'The restored synthetic guest should already have its name');
    await page.locator('input.textInput[maxlength="13"]').fill(SEED_CANDIDATE);
    await click(await wait('OK'));entry=await wait('Ready');
  }
  // The visible lobby button can precede its hit target during fade-in.
  // Wait for the native controls and an actual followed actor, not a HUD
  // nickname which is also drawn in the lobby. Poll outside the page for CSP.
  const attached=()=>page.evaluate(()=>{
    const h=window.Module?.HEAPU8;
    if(!h||h[4574880]!==1)return false;
    const d=new DataView(h.buffer), ptr=p=>p>0&&p+4<=h.length ? d.getUint32(p,true):0;
    const view=ptr(4575800)?ptr(ptr(4575808)):0;
    const own=ptr(view+96);
    return view && !(h[view+12]&4) && own && ptr(own+76) && ptr(own+68);
  });
  await delay(700);
  for (let n=0;n<3 && !await attached();++n) {
    const button=await actual('Ready');
    if(button) {
      await page.mouse.move(button.x,button.y);
      await delay(80);
      const current=await actual('Ready');
      if(current && !await attached()) await page.mouse.click(current.x,current.y,{delay:70});
    }
    await delay(600);
  }
  await page.mouse.move(640,450);
  await until(attached,'Native Ready did not produce a living controlled actor',12000);
  await wait(SEED_CANDIDATE);
  await wait('Lvl 1');
}
const position=page=>page.evaluate(()=>{
  const h=Module.HEAPU8,d=new DataView(h.buffer),p=x=>d.getUint32(x,true);
  const view=p(p(4575808)),actor=p(view+96),transform=p(actor+68);
  return [d.getFloat32(transform+40,true),d.getFloat32(transform+36,true)];
});
const distance=(a,b)=>Math.hypot(a[0]-b[0],a[1]-b[1]);

test('actual two-service rehearsal: preflight, verified backup, bad health rollback, good local upgrade', {
  skip:!legacyInput||!previousInput||!stagedInput||!assets||!modern||!executablePath,timeout:145000,
},async t=>{
  assert.ok(!process.env.WORLD_ADMIN_PORT&&!process.env.WORLD_ADMIN_TOKEN,
    'No inherited legacy administrator listener or credentials');
  verifyModernClient(await readFile(path.join(modern,'client.js')),await readFile(path.join(modern,'client.wasm')));
  const base=await realpath(await mkdtemp(path.join(tmpdir(),'m28-safe-rehearsal-')));
  const mk=async name=>{const dir=path.join(base,name);await mkdir(dir,{mode:0o700});return dir;};
  let stable,gateway,legacySocket,browser;
  t.after(async()=>{
    legacySocket?.destroy();
    await Promise.allSettled([gateway?.close(),stable?.close(),browser?.close()]);
    await rm(base,{recursive:true,force:true});
  });
  const stableRelease=await mk('old-release'), previousRelease=await mk('previous-m28-release'), stagedRelease=await mk('candidate-m28-release');
  const oldState=await mk('old-state'), previousState=await mk('before-upgrade'), failedState=await mk('failed-staging'),
    recoveredState=await mk('restored-from-backup'), stagedState=await mk('verified-upgrade'), backupDir=await mk('backup'),
    previousGuests=await mk('previous-guest-root'), recoveryGuests=await mk('recovery-guest-root'), nextGuests=await mk('new-guest-root');
  const oldFile=path.join(oldState,'stable.sqlite'), previousFile=path.join(previousState,dbName),
    failedFile=path.join(failedState,dbName), recoveredFile=path.join(recoveredState,dbName), nextFile=path.join(stagedState,dbName),
    archivedFile=path.join(backupDir,'preserved.sqlite3');
  const legacyBinary=await installBinary(stableRelease,path.resolve(legacyInput),'world_host');
  const previous=await installBinary(previousRelease,path.resolve(previousInput),'world_cf_gateway');
  const staged=await installBinary(stagedRelease,path.resolve(stagedInput),'world_cf_gateway');
  assert.notEqual(previous.sha,staged.sha,'Rehearsal needs distinct real candidate binaries');
  stable=await startWorldHost({host:'127.0.0.1',port:0,nativeBinary:legacyBinary.path,database:oldFile,
    guestEntry:true,passwordAccounts:true,throttleIdle:true});
  const reg=await fetch(new URL('/world/accounts/register',stable.url),{
    method:'POST',headers:{Origin:new URL(stable.url).origin,'content-type':'application/json'},
    body:JSON.stringify({username:SEED_LEGACY,password:randomBytes(18).toString('hex')}),
    signal:AbortSignal.timeout(4500),redirect:'error',
  });
  assert.equal(reg.status,201);assert.ok((await reg.json()).token);
  legacySocket=await retainedLegacySocket(stable.url);
  const stableHealth=await httpHealth(stable.url,'/world/health');
  const stableDb=await sqliteIdentity(oldFile);
  const stableStart=stable.nativeLog.split('\n').filter(line=>line.includes('"event":"listening"'));
  assert.equal(stableStart.length,1);
  let stableChecks=0;
  async function oldUntouched() {
    assert.deepEqual(await httpHealth(stable.url,'/world/health'),stableHealth);
    await ping(legacySocket);
    assert.deepEqual(await sqliteIdentity(oldFile),stableDb);
    assert.deepEqual(stable.nativeLog.split('\n').filter(line=>line.includes('"event":"listening"')),stableStart);
    assert.equal(await hashFile(legacyBinary.path),legacyBinary.sha);
    ++stableChecks;
  }
  const privateStart=(binary,state,guests,port=0)=>startCandidateLocalGateway({assets,binary:binary.path,
    binarySha256:binary.sha,port,
    publicAccess:false,saveDirectory:state,guestDirectory:guests,startupTimeoutMs:30000});
  const verified=async (chosen,expected)=>{
    const health=await httpHealth(chosen.url,'/healthz');
    if (health.ok!==true||health.build!=='cf6185d2'||health.scope!=='loopback'||health.singleGuest!==false||
        health.productionReady!==false||health.publicMultiplayer!==undefined)
      throw Error('Staged health did not match the approved private multiplayer role');
    assert.equal(await readlink('/proc/'+chosen.pid+'/exe'),expected.path);
    assert.equal(await hashFile('/proc/'+chosen.pid+'/exe'),expected.sha);
    const boot=await fetch(new URL('/bootstrap.js',chosen.url),{signal:AbortSignal.timeout(4500)});
    assert.ok(boot.ok && (await boot.text()).includes(candidateIdentity.build));
  };
  gateway=await privateStart(previous,previousState,previousGuests);
  await verified(gateway,previous);
  const m28Address=gateway.url, port=Number(new URL(gateway.url).port), originalPid=gateway.pid;
  const topology=(releaseDir,stateDir,database)=>planCoexistence({
    legacy:{publicOrigin:'https://stable.example.test',loopbackPort:Number(new URL(stable.url).port),
      releaseDir:stableRelease,stateDir:oldState,database:oldFile,service:'old-fixture.service'},
    preview:{publicOrigin:'https://preview.example.test',loopbackPort:port,
      releaseDir,stateDir,database,service:'m28-fixture.service'},
  });
  const directoryCheck=checkExistingStateSeparation(topology(previousRelease,previousState,previousFile));
  assert.ok(directoryCheck.namedStorageIdentitiesVerified);
  assert.equal(directoryCheck.previewStartAllowed,false);
  await oldUntouched();

  browser=await chromium.launch({executablePath,args:['--no-proxy-server','--disable-quic',
    '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1']});
  const context=await browser.newContext({serviceWorkers:'block',locale:'en-US',viewport:{width:1280,height:900}});
  const origin=new URL(m28Address).origin;
  await context.route('**/*',r=>new URL(r.request().url()).origin===origin?r.continue():r.abort());
  await context.routeWebSocket('**/*',r=>new URL(r.url()).origin===origin.replace(/^http/,'ws')?r.connectToServer():r.close());
  await context.addInitScript(installNativeUiObserver);
  await context.addInitScript(()=>{if(location.protocol==='http:')localStorage.setItem('florrio_tutorial','complete');});
  const page=await context.newPage();
  const errors=[];page.on('pageerror',error=>errors.push(error.message));
  await ready(page,m28Address,true);
  const before=await position(page);
  await page.mouse.move(970,450);
  await page.keyboard.down('d');
  try {
    await until(async()=>distance(await position(page),before)>65,
      'The seed actor did not move in the native world',7500);
  } finally { await page.keyboard.up('d'); }
  await page.mouse.move(640,450);
  await delay(320);
  const wornPosition=await position(page);
  assert.ok(distance(wornPosition,before)>65);
  await page.goto('about:blank');await delay(240);
  await oldUntouched();

  await assert.rejects(startCandidateLocalGateway({assets,binary:previous.path,binarySha256:staged.sha,
    publicAccess:false,port,saveDirectory:previousState,guestDirectory:previousGuests}),
    /Candidate server executable SHA-256 mismatch/);
  await verified(gateway,previous);

  // The 35 files fail the actual CF asset gate before its binary starts,
  // while the previous candidate keeps its PID and working origin.
  await assert.rejects(startCandidateLocalGateway({assets:modern,binary:staged.path,binarySha256:staged.sha,
    publicAccess:false,port,saveDirectory:previousState,guestDirectory:previousGuests}),
    /Candidate (?:JS|WASM) SHA-256 mismatch/);
  assert.equal(gateway.pid,originalPid);
  await verified(gateway,previous);
  await oldUntouched();
  await gateway.close();gateway=undefined;

  const previousSummary=sqlite('summary',previousFile);
  assert.equal(previousSummary.nickname,SEED_CANDIDATE);
  assert.equal(previousSummary.appId,1128679504);
  await backup(previousFile,archivedFile);
  const archiveDigest=await hashFile(archivedFile);
  await chmod(archivedFile,0o400);
  const frozenBefore=await sqliteIdentity(previousFile);
  await backup(archivedFile,failedFile);
  // Mark only the isolated rejected trial. Restored state must not inherit it.
  sqlite('negative-clone',failedFile);
  assert.equal(sqlite('summary',failedFile).nickname,'WrongStage');
  assert.equal(checkExistingStateSeparation(topology(stagedRelease,failedState,failedFile)).previewStartAllowed,false);
  gateway=await privateStart(staged,failedState,undefined,port);
  const wrongHealth=await httpHealth(gateway.url,'/healthz');
  assert.equal(wrongHealth.ok,true);
  assert.equal(wrongHealth.singleGuest,true); // Real HTTP 200 is not enough.
  await assert.rejects(verified(gateway,staged),/approved private multiplayer role/);
  await oldUntouched();
  await gateway.close();gateway=undefined;
  assert.equal(sqlite('summary',failedFile).nickname,'WrongStage');

  await backup(archivedFile,recoveredFile);
  assert.deepEqual(sqlite('summary',recoveredFile),previousSummary);
  gateway=await privateStart(previous,recoveredState,recoveryGuests,port);
  assert.notEqual(gateway.pid,originalPid);
  await verified(gateway,previous);
  await ready(page,m28Address);
  const afterRollback=await position(page);
  assert.ok(distance(afterRollback,wornPosition)<28,'Rollback lost the living moved character');
  await page.goto('about:blank');await delay(200);
  await oldUntouched();
  await gateway.close();gateway=undefined;

  await backup(archivedFile,nextFile);
  assert.deepEqual(sqlite('summary',nextFile),previousSummary);
  assert.equal(checkExistingStateSeparation(topology(stagedRelease,stagedState,nextFile)).previewStartAllowed,false);
  gateway=await privateStart(staged,stagedState,nextGuests,port);
  await verified(gateway,staged);
  await ready(page,m28Address);
  const afterUpgrade=await position(page);
  assert.ok(distance(afterUpgrade,wornPosition)<28,'Verified upgrade lost the living character');
  assert.deepEqual(errors,[]);
  await oldUntouched();
  assert.deepEqual(await sqliteIdentity(previousFile),frozenBefore);
  assert.equal(await hashFile(archivedFile),archiveDigest);
  t.diagnostic(JSON.stringify({distinctBinaries:true,wrongBinaryRejected:true,normal35LaunchRejected:true,
    wrongHealthHttp200:wrongHealth.ok,rollbackRestoredName:true,livingMovement:distance(wornPosition,before),
    rollbackDistance:distance(afterRollback,wornPosition),upgradeDistance:distance(afterUpgrade,wornPosition),
    stableChecks,oldBytesAndHeldSocketUnchanged:true,productionReady:false}));
});
