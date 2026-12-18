import assert from 'node:assert/strict';
import http from 'node:http';
import { randomBytes } from 'node:crypto';
import { link, mkdir, mkdtemp, rm, symlink, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { checkExistingStateSeparation, planCoexistence } from '../../tools/candidate/coexistence.mjs';
import { startWorldHost } from '../../tools/client/serve.mjs';

const expected = {
  legacy: { publicOrigin:'https://play.example.test', loopbackPort:8490,
    releaseDir:'/opt/florr-stable', stateDir:'/var/lib/florr-stable',
    database:'/var/lib/florr-stable/guests.sqlite', service:'florr.service' },
  preview: { publicOrigin:'https://preview.example.test', loopbackPort:18490,
    releaseDir:'/opt/florr-preview', stateDir:'/var/lib/florr-preview',
    database:'/var/lib/florr-preview/cf6185d2-preview.sqlite3', service:'florr-preview.service' },
};
test('two independent origins, listeners, releases and SQLite targets are required', () => {
  const plan = planCoexistence(expected);
  assert.equal(plan.legacy.bind, '127.0.0.1');
  assert.equal(plan.preview.bind, '127.0.0.1');
  assert.equal(plan.previewStartAllowed, false);
  assert.equal(plan.preview.exposeAdmin, false);
  for (const override of [
    {publicOrigin:'https://play.example.test:8443'},
    {publicOrigin:'https://preview.example.test/new'}, {publicOrigin:'https://under_score.example.test'},
    {publicOrigin:'https://[::1]'}, {publicOrigin:'https://192.0.2.9'},
    {publicOrigin:'http://preview.example.test'},
    {publicOrigin:'https://user:pass@preview.example.test'},
    {loopbackPort:8490}, {service:expected.legacy.service},
    {releaseDir:'/opt/florr-stable/preview'},
    {stateDir:'/var/lib/florr-stable',database:expected.legacy.database},
    {database:'/var/lib/florr-stable/guests.sqlite'},
    {releaseDir:'/var/lib/florr-stable/old'},
    {stateDir:'/var/lib/florr-preview/../florr-stable'},
    {exposeAdmin:true}, {bind:"0.0.0.0"},
  ]) assert.throws(() => planCoexistence({legacy:expected.legacy, preview:{...expected.preview,...override}}));
  assert.throws(() => planCoexistence({
    legacy:{...expected.legacy,publicOrigin:'https://one.florr.io'},
    preview:{...expected.preview,publicOrigin:'https://two.florr.io'},
  }), /relying party/i);
  assert.equal(planCoexistence({legacy:{...expected.legacy,publicOrigin:'https://192.0.2.9'},
    preview:expected.preview}).legacy.publicOrigin,'https://192.0.2.9');
});

test('filesystem aliases fail closed even when the configured names differ', async t => {
  const directory = await mkdtemp(path.join(tmpdir(), 'florr-dual-plan-'));
  t.after(() => rm(directory, {recursive:true,force:true}));
  const legacy = {...expected.legacy, releaseDir:path.join(directory,'release-a'),
    stateDir:path.join(directory,'state-a'), database:path.join(directory,'state-a','a.sqlite')};
  const preview = {...expected.preview, releaseDir:path.join(directory,'release-b'),
    stateDir:path.join(directory,'state-b'), database:path.join(directory,'state-b','b.sqlite3')};
  await Promise.all([legacy.releaseDir,legacy.stateDir,preview.releaseDir,preview.stateDir].map(dir=>mkdir(dir)));
  await writeFile(legacy.database, 'fixture, never read as a database');
  const plan = planCoexistence({legacy,preview});
  assert.ok(checkExistingStateSeparation(plan).namedStorageIdentitiesVerified);
  assert.equal(checkExistingStateSeparation(plan).previewStartAllowed,false);
  await link(legacy.database,preview.database);
  assert.throws(() => checkExistingStateSeparation(plan), /unsafe sqlite/i);
  await rm(preview.database);
  await symlink(legacy.database,preview.database);
  assert.throws(() => checkExistingStateSeparation(plan), /unsafe sqlite/i);
  await rm(preview.database);
  await symlink(legacy.database,preview.database + '-wal');
  assert.throws(() => checkExistingStateSeparation(plan), /unsafe sqlite/i);
});

async function account(url, route, input, origin = new URL(url).origin) {
  const reply = await fetch(new URL('/world/accounts/' + route, url), {
    method:'POST', headers:{origin, 'content-type':'application/json'},
    body:JSON.stringify(input), signal:AbortSignal.timeout(4500),
  });
  const json = await reply.json();
  return {status:reply.status, token:json.token};
}

function upgrade(url, origin) {
  return new Promise((resolve,reject) => {
    const request = http.get(new URL('/world/socket/world-latency', url), {
      headers: {Origin:origin, Upgrade:'websocket', Connection:'Upgrade',
        'Sec-WebSocket-Key': randomBytes(16).toString('base64'), 'Sec-WebSocket-Version':'13'},
    });
    request.setTimeout(4000, () => request.destroy(new Error('Upgrade timed out')));
    request.on('upgrade', (reply,socket) => {socket.destroy(); resolve(reply.statusCode);});
    request.on('response', reply => {reply.resume(); resolve(reply.statusCode);});
    request.on('error', reject);
  });
}

const {WORLD_DUAL_LEGACY_BINARY: legacyBinary, WORLD_DUAL_PREVIEW_BINARY: previewBinary} = process.env;

test('two real local game processes: own accounts, cross-origin separation and independent shutdown', {
  skip: !legacyBinary || !previewBinary, timeout: 45000,
}, async () => {
  assert.ok(!process.env.WORLD_ADMIN_PORT && !process.env.WORLD_ADMIN_TOKEN,
    'Run with no inherited administrative listeners or tokens');
  const directory = await mkdtemp(path.join(tmpdir(), 'florr-dual-'));
  const options = {guestEntry:true, passwordAccounts:true, port:0, host:'127.0.0.1',
    quickStartMaps:false, throttleIdle:true};
  let legacy, preview;
  try {
    legacy = await startWorldHost({...options,nativeBinary:path.resolve(legacyBinary),database:path.join(directory,'legacy.sqlite')});
    preview = await startWorldHost({...options,nativeBinary:path.resolve(previewBinary),database:path.join(directory,'preview.sqlite')});
    const a = new URL(legacy.url).origin, b = new URL(preview.url).origin;
    assert.notEqual(a,b);
    const health = url => fetch(new URL('/world/health', url),{signal:AbortSignal.timeout(4000)});
    const healthBefore = await Promise.all([health(legacy.url),health(preview.url)]);
    assert.deepEqual(healthBefore.map(r=>r.status),[200,200]);
    const [previous, candidate] = await Promise.all(healthBefore.map(r=>r.json()));
    assert.equal(previous.build,candidate.build,'rehearsal uses the same legacy wire build');
    assert.notEqual(previous.sourceSha256,candidate.sourceSha256,'use two distinct compiled server revisions');
    await assert.rejects(startWorldHost({...options,port:Number(new URL(legacy.url).port),
      nativeBinary:path.resolve(previewBinary),database:path.join(directory,'collision.sqlite')}),{code:'EADDRINUSE'});
    assert.equal((await health(legacy.url)).status,200);
    const sampleA = {username:'DualPetal', password:randomBytes(18).toString('hex')};
    const sampleB = {...sampleA,password:randomBytes(18).toString('hex')};
    const registeredA = await account(legacy.url,'register',sampleA);
    assert.equal(registeredA.status,201);
    assert.equal((await account(preview.url,'token',sampleA)).status,401);
    const registeredB = await account(preview.url,'register',sampleB);
    assert.equal(registeredB.status,201);
    assert.equal(Boolean(registeredA.token && registeredB.token && registeredA.token !== registeredB.token),true);
    assert.equal((await account(legacy.url,'token',sampleB)).status,401);
    assert.equal((await account(legacy.url,'token',sampleA,b)).status,403);
    assert.equal((await account(preview.url,'token',sampleB,a)).status,403);
    assert.equal(await upgrade(legacy.url,a),101);
    assert.equal(await upgrade(preview.url,b),101);
    assert.equal(await upgrade(legacy.url,b),403);
    assert.equal(await upgrade(preview.url,a),403);
    await preview.close();
    assert.equal((await health(legacy.url)).status,200);
    assert.equal((await account(legacy.url,'token',sampleA)).status,200);
    assert.equal(await upgrade(legacy.url,a),101);
  } finally {
    await Promise.allSettled([legacy?.close(),preview?.close()]);
    await rm(directory,{recursive:true,force:true});
  }
});

test('the new panel can pause and stop only the real candidate while the old game stays online', {
  skip: !legacyBinary || !process.env.WORLD_CANDIDATE_GATEWAY_BINARY ||
        !process.env.WORLD_CANDIDATE_ASSETS, timeout:45000,
}, async t => {
  assert.ok(!process.env.WORLD_ADMIN_PORT && !process.env.WORLD_ADMIN_TOKEN,
    'Run with no inherited old administrator settings');
  const { startCandidateLocalGateway } = await import('../../tools/candidate/local-gateway.mjs');
  const { startDualAdmin } = await import('../../tools/candidate/dual-admin.mjs');
  const directory=await mkdtemp(path.join(tmpdir(),'florr-new-and-old-'));
  const token=randomBytes(32).toString('hex');
  const old=await startWorldHost({port:0,host:'127.0.0.1',guestEntry:true,passwordAccounts:true,
    nativeBinary:path.resolve(legacyBinary),database:path.join(directory,'legacy.sqlite')});
  t.after(async()=>{await old.close();await rm(directory,{recursive:true,force:true});});
  const preview=await startCandidateLocalGateway({assets:process.env.WORLD_CANDIDATE_ASSETS,
    binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY,adminToken:token});
  t.after(preview.close);
  assert.notEqual(new URL(old.url).port,new URL(preview.url).port);
  const legacyEntry=new URL('/unchanged-admin-entry',old.url).href;
  const panel=await startDualAdmin({legacyAdmin:legacyEntry,adminToken:token,
    candidatePort:Number(new URL(preview.url).port)});
  t.after(panel.close);
  const get=(base,route)=>fetch(new URL(route,base),{signal:AbortSignal.timeout(4500)});
  const health=async()=> {
    const reply=await get(old.url,'/world/health');
    assert.equal(reply.status,200);
    const data=await reply.json();
    return { revision:data.revision,build:data.build,source:data.sourceSha256 };
  };
  const previous=await health();
  const who={username:'StagingHold',password:randomBytes(18).toString('hex')};
  assert.equal((await account(old.url,'register',who)).status,201);
  const routing=await(await get(panel.url,'/panel/entry')).json();
  assert.equal(routing.adminUrl,legacyEntry);
  const fetched=await(await get(panel.url,'/panel/status')).json();
  assert.equal(fetched.preview.state,'verified');
  const action=await fetch(new URL('/panel/admissions/close',panel.url),{
    method:'POST',headers:{Origin:panel.url,'Sec-Fetch-Site':'same-origin',
      'x-florr-panel-csrf':fetched.preview.admission.csrf},signal:AbortSignal.timeout(4500),
  });
  assert.deepEqual(await action.json(),{state:'available',open:false});
  assert.equal(await upgrade(old.url,new URL(old.url).origin),101);
  assert.deepEqual(await health(),previous);
  await preview.close();
  const unavailable=await(await get(panel.url,'/panel/status')).json();
  assert.equal(unavailable.preview.state,'unavailable');
  assert.deepEqual(await health(),previous);
  assert.equal((await account(old.url,'token',who)).status,200);
  assert.equal(await upgrade(old.url,new URL(old.url).origin),101);
});
