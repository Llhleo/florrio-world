import assert from 'node:assert/strict';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { runNativeAuthorityRespawnFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory=process.env.WORLD_CANDIDATE_ASSETS, executablePath=process.env.WORLD_BROWSER;
const authorityBinary=process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const sourceRoot=process.env.WORLD_CANDIDATE_AUTHORITY_ROOT ?? fileURLToPath(new URL('../../',import.meta.url));

test('the real candidate UI respawns through the fixed-clock Garden authority', {
  skip:!directory||!executablePath||!authorityBinary,timeout:45000,
},async()=>{
  const proof=await runNativeAuthorityRespawnFixture({directory,executablePath,authorityBinary,sourceRoot});
  assert.deepEqual(proof.errors,[]);
  assert.equal(proof.continuedNetworkRequests,0);
  assert.deepEqual(proof.greetingKinds,['anonymous']);
  assert.equal(proof.dead.life,proof.first.life);
  assert.equal(proof.dead.alive,false);
  assert.equal(proof.dead.health,0);
  assert.notEqual(proof.fresh.life,proof.first.life);
  assert.equal(proof.fresh.alive,true);
  assert.ok(proof.fresh.health>0 && proof.fresh.protected);
  assert.equal(proof.rendered.stage,'player');
  assert.equal(proof.renderedHandle,65537);
  assert.ok(proof.bodyPixels>100);
});

test('reloading a dead Garden guest before Continue shows full HP and equipment on Ready', {
  skip:!directory||!executablePath||!authorityBinary,timeout:45000,
},async t=>{
  const p=await runNativeAuthorityRespawnFixture({directory,executablePath,authorityBinary,sourceRoot,reloadWhileDead:true});
  t.diagnostic(JSON.stringify({dead:p.dead,fresh:p.fresh,hud:p.hud,bodyPixels:p.bodyPixels}));
  assert.deepEqual(p.errors,[]);
  assert.equal(p.continuedNetworkRequests,0);
  assert.deepEqual(p.greetingKinds,['anonymous','known-synthetic']);
  assert.equal(p.dead.alive,false);
  assert.equal(p.dead.health,0);
  assert.equal(p.fresh.alive,true);
  assert.notEqual(p.fresh.life,p.dead.life);
  assert.ok(p.fresh.health>0 && p.fresh.protected);
  assert.equal(p.rendered.stage,'player');
  assert.equal(p.rendered.regionKind,1);
  assert.ok(p.bodyPixels>100);
  assert.deepEqual(p.hud,{hp:255,guard:true,first:1});
});
