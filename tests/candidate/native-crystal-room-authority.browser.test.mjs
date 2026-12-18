import assert from 'node:assert/strict';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { runNativeAuthorityRespawnFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory=process.env.WORLD_CANDIDATE_ASSETS, executablePath=process.env.WORLD_BROWSER;
const authorityBinary=process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const sourceRoot=fileURLToPath(new URL('../../',import.meta.url));
test('CF native: private Crystal Room roundtrip through both authored doors', {
  skip:!directory||!executablePath||!authorityBinary,timeout:150000,
},async t=>{
  const p=await runNativeAuthorityRespawnFixture({directory,executablePath,authorityBinary,sourceRoot,
    map:'crystal_room',portalProfile:'isolated'});
  assert.equal(p.continuedNetworkRequests,0);assert.deepEqual(p.errors,[]);
  assert.deepEqual(p.greetingKinds,['anonymous']);assert.equal(p.connections,1);assert.equal(p.mapSockets,1);
  assert.deepEqual([p.firstScene.regionKind,p.destination.regionKind,p.homeScene.regionKind],[1,21,1]);
  assert.deepEqual([p.firstScene.regionSeed,p.destination.regionSeed,p.homeScene.regionSeed],[1,1,1]);
  assert.deepEqual(p.arrival.returnGate,[1536,2560]);
  assert.deepEqual(p.arrival.position,[1536,2304]);assert.equal(p.arrival.dwell>=20,true);
  assert.ok(p.movedDistance>155 && p.bodyPixels>50);
  assert.equal(p.atWall.regionKind,21);assert.equal(p.confirmed.transfers,2);
  assert.equal(p.arrival.health,p.home.health);
  assert.deepEqual(p.home.position,[31688,20736]); // Authority's free landing outside Garden #267.
  assert.ok(Math.hypot(p.confirmed.position[0]-31688,p.confirmed.position[1]-20736)<12);
  t.diagnostic(JSON.stringify({nativeKind:p.destination.regionKind,arrival:p.arrival.position,
    wall:p.reached.position,moved:p.movedDistance,returned:p.confirmed.position,
    uniqueTransport:p.connections,receipts:p.confirmed.transfers}));
});
