import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { installNativeUiObserver, readNativeUi } from '../../tools/client/native-ui.mjs';

const inputs = {assets:process.env.WORLD_CANDIDATE_ASSETS, binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY};

// A real candidate gateway and disposable v1 SQLite owner. No seeded client
// inventory, injected game commands, public socket or production credentials.
test('cold respawn retains equipped Fossil, all 96 talents and 569 unlocked Gallery tiles on mobile', {
  skip:!(inputs.assets && inputs.binary && process.env.WORLD_BROWSER), timeout:120000,
}, async t => {
  const saveDirectory = await mkdtemp(path.join(tmpdir(), 'cf-fossil-test-'));
  const db = path.join(saveDirectory, 'cf6185d2-preview.sqlite3');
  let gateway;
  t.after(async () => {
    await gateway?.close();
    await rm(saveDirectory, {recursive:true, force:true});
  });
  gateway = await startCandidateLocalGateway({...inputs, saveDirectory});
  const {url} = gateway;
  const browser = await chromium.launch({executablePath:process.env.WORLD_BROWSER, args:[
    '--no-proxy-server', '--disable-quic', '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  ]});
  t.after(() => browser.close());
  const context = await browser.newContext({serviceWorkers:'block', locale:'en-US',
    viewport:{width:1280, height:720}, hasTouch:true, isMobile:true, deviceScaleFactor:1});
  await context.route('**/*', route => new URL(route.request().url()).origin === url ? route.continue() : route.abort());
  await context.addInitScript(installNativeUiObserver);
  await context.addInitScript(() => {
    if (location.origin.startsWith('http')) localStorage.setItem('florrio_tutorial','complete');
  });
  const page = await context.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  const wait = ms => page.waitForTimeout(ms);
  const until = async (fn, note, timeout=15000) => {
    const end = Date.now()+timeout;
    do {
      assert.deepEqual(errors, []);
      const value = await fn();
      if (value) return value;
      await wait(70);
    } while (Date.now() < end);
    throw new Error(note + '; visible: ' + (await readNativeUi(page)).slice(-12).map(l=>l.text));
  };
  const visible = async (...texts) => (await readNativeUi(page)).find(l => texts.includes(l.text));
  const painted = (...texts) => until(() => visible(...texts), 'Missing label: '+texts.join(' or '), 25000);
  const click = async text => {
    await painted(text);
    await wait(450);
    const {x,y} = await painted(text);
    await page.touchscreen.tap(x,y);
    await wait(450);
  };
  const start = async (level, ready='Ready') => {
    await painted(ready);
    await wait(700);
    for (let i=0;i<3 && !await visible(level);++i) {
      if (await visible(ready)) await click(ready);
      await wait(500);
    }
    await painted(level);
    await wait(450);
  };
  const stop = async () => {await page.goto('about:blank'); await gateway.close();};
  const resume = async (zh=false) => {
    gateway = await startCandidateLocalGateway({...inputs,saveDirectory,port:Number(new URL(url).port)});
    await page.goto(url);
    const [guest,skip,ready,level] = zh ? ['以游客身份游玩','跳过','开始','200级'] :
      ['Play as guest','Skip','Ready','Lvl 200'];
    if ((await painted(guest,skip,ready)).text===guest) await click(guest);
    if ((await painted(skip,ready)).text===skip) await click(skip);
    await start(level,ready);
  };
  // Inspect only the native account, followed flower and slot component.
  const slot = type => until(() => page.evaluate(expected => {
    const heap=window.Module.HEAPU8, d=new DataView(heap.buffer), ptr=p=>d.getUint32(p,true);
    const actor=ptr(ptr(ptr(4575808))+96), flower=actor && ptr(actor+76);
    return flower && heap[flower+24]===expected &&
      Array.from({length:9},(_,i)=>ptr(5134072+(1190+i)*4)).every(n=>n===20) && ptr(5134072+1199*4)===0;
  },type),'Fossil native inventory and loadout disagree');

  await page.goto(url);
  if ((await painted('Play as guest','OK')).text==='Play as guest') await click('Play as guest');
  await painted('OK');
  const name = page.locator('input.textInput[maxlength="13"]');
  await name.tap();
  await name.fill('Fossil_11');
  await click('OK');
  await start('Lvl 1');
  await painted('Basic');
  await stop();
  const op=(script,...args)=>execFileSync('python3',['tools/candidate/'+script+'.py',db,...args],{encoding:'utf8'});
  const owner=['--nickname','Fossil_11','--apply'];
  op('set_owner_test_level',...owner);
  op('grant_owner_equipment','data/catalog/catalog.json','--apply');
  assert.match(op('grant_owner_fossil','--nickname','Fossil_11'),/topped_up=9 .*applied=0/);
  assert.match(op('grant_owner_fossil',...owner),/topped_up=9 .*applied=1/);
  assert.match(op('grant_owner_fossil',...owner),/topped_up=0 .*applied=1/);
  const unlock=JSON.parse(op('grant_owner_talents_gallery',...owner));
  assert.equal(unlock.talents,96);
  await resume();
  await slot(1);
  // The native remote settings handshake may show the centered keyboard
  // layout even in landscape touch emulation. Locate the first *rendered*
  // Basic tile instead of assuming the touch layout's x=87. All five
  // starter Basics are on the primary row before the first equipment edit.
  await page.evaluate(()=>{
    const rendered=window.__worldNativeUi.rendered;
    const record=rendered.set;
    const positions=new Map();
    rendered.set=function(text,label){
      if(text==='Basic' && label.y>innerHeight*.75)
        positions.set(Math.round(label.x),label);
      return record.call(this,text,label);
    };
    window.__observedStarterTiles=positions;
  });
  const target=await until(()=>page.evaluate(()=>{
    const tiles=Array.from(window.__observedStarterTiles.values())
      .filter(label=>performance.now()-label.at<300)
      .sort((a,b)=>a.x-b.x);
    return tiles.length > 0 && {x:tiles[0].x,y:tiles[0].y-12};
  }),'Native first starter Basic was not painted');
  const touch=await context.newCDPSession(page);
  await page.touchscreen.tap(29,577);
  await wait(700);
  await painted('Inventory');
  await wait(650);
  const search=page.locator('input.textInput[maxlength="20"]:visible');
  await search.tap();
  await search.fill('Fossil');
  await painted('Fossil');
  await wait(800);
  // With one result per row under the Eternal header, drag its real tile to
  // the occupied primary slot. Confirm that the native count drops by one.
  const header=await painted('Eternal');
  const {x:tx,y:ty}=target;
  const from={x:header.x,y:header.y+40};
  await touch.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[from]});
  await wait(180);
  for(let j=1;j<=12;j++) {
    await touch.send('Input.dispatchTouchEvent',{type:'touchMove',touchPoints:[{x:from.x+(tx-from.x)*j/12,y:from.y+(ty-from.y)*j/12}]});
    await wait(35);
  }
  await touch.send('Input.dispatchTouchEvent',{type:'touchEnd',touchPoints:[]});
  await wait(700);
  await slot(119);
  await painted('x19');
  await page.evaluate(()=>localStorage.setItem('florrio_lang','zh_CN'));
  await stop();
  // Simulate a committed death in a disposable v1 owner database only;
  // the UI, gateway, complete talent set and equipment remain unmodified.
  execFileSync('python3',['-c',`import sqlite3,sys,struct
with sqlite3.connect(sys.argv[1]) as db:
    blob,=db.execute("SELECT actor from cf_preview_guest where slot=1").fetchone()
    ptr=blob.index(0,blob.index(0,1)+1)+1
    assert blob[ptr+48:ptr+51]==bytes([200,1,96])
    assert blob[ptr+147:ptr+149]==bytes([119,8])
    dead=blob[:ptr+16]+bytes(8)+blob[ptr+24:]
    db.execute("INSERT INTO cf_preview_death(slot, actor) VALUES(1,?)",(dead,))
`,db]);
  await resume(true);
  await slot(119);
  const worn=await painted('化石');
  assert.ok(Math.abs(worn.x-target.x)<25 && Math.abs(worn.y-target.y)<25);
  await page.touchscreen.tap(29,577);
  await painted('背包');
  await wait(650);
  await search.tap();
  await search.fill('化石');
  await wait(800);
  await painted('x19');
  const summary=await page.evaluate(()=>{
    const h=window.Module.HEAPU8, bits=n=>n.toString(2).replace(/0/g,'').length;
    const gallery=Array.from(h.slice(5138888,5138973));
    return [Array.from(h.slice(5138872,5138886)).reduce((n,b)=>n+bits(b),0),gallery.filter(Boolean).length,gallery.reduce((n,b)=>n+bits(b),0)];
  });
  assert.deepEqual(summary,[96,72,569]);
  await stop();
  const result=JSON.parse(execFileSync('python3',['-c',`import sqlite3,sys,struct,json
db=sqlite3.connect('file:'+sys.argv[1]+'?mode=ro',uri=True)
blob,=db.execute("SELECT actor from cf_preview_guest where slot=1").fetchone()
ptr=blob.index(0,blob.index(0,1)+1)+1
assert blob[ptr+48:ptr+51]==bytes([200,1,96])
assert blob[ptr+147:ptr+149]==bytes([119,8])
assert db.execute('SELECT COUNT(*) FROM cf_preview_death').fetchone()==(0,)
print(json.dumps(struct.unpack_from('<2d',blob,ptr+16)))
`,db],{encoding:'utf8'}));
  console.log('Combined mobile profile',summary,'saved HP',result);
  assert.ok(result[0]>65535 && result[0]===result[1]);
  assert.deepEqual(errors,[]);
});
