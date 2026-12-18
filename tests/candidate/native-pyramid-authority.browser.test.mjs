import assert from 'node:assert/strict';
import test from 'node:test';
import { mkdtemp,writeFile,rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { loadPyramidSamples } from '../../tools/candidate/modern35-pyramid.mjs';
import { physicsFixture,shapes } from '../../tools/candidate/pyramid-physics-fixture.mjs';
import { runNativeAuthorityRespawnFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory=process.env.WORLD_CANDIDATE_ASSETS, modern=process.env.WORLD_MODERN35_ASSETS;
const executablePath=process.env.WORLD_BROWSER,authorityBinary=process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const sourceRoot=fileURLToPath(new URL('../../',import.meta.url));
test('stock CF: Ready, seeded Desert–Pyramid passage, wall, native return (private QA only)',{
  skip:!directory||!modern||!executablePath||!authorityBinary,timeout:150000,
},async t=>{
  const table=shapes(directory,modern);
  const pyramidSeed=77; // Deliberately not the default projection seed.
  let geometry;
  const [cf,latest]=loadPyramidSamples(directory,modern,[pyramidSeed],(seed,walls)=>{
    const {map}=physicsFixture(walls,table);
    assert.equal(seed,pyramidSeed);
    // Only offline-test geometry. Keep the 35-only #85 and all save data out of CF.
    map.pyramidSeed=seed;
    map.warps=[{id:'pyramid/to_desert',name:'to_desert',kind:'warp',map:'desert',warpPoint:'to_pyramid',
      x:16384,y:32128,shape:{kind:'point',points:[[16384,32128]]}}];
    geometry=map;
  });
  assert.deepEqual(cf[0].walls,latest[0].walls);
  assert.ok(geometry);
  const stage=await mkdtemp(join(tmpdir(),'m28-pyramid-private-'));
  const pyramidPath=join(stage,'disposable-geometry.json');
  try {
    await writeFile(pyramidPath,JSON.stringify(geometry),{mode:0o600,flag:'wx'});
    const p=await runNativeAuthorityRespawnFixture({directory,executablePath,authorityBinary,sourceRoot,
      map:'pyramid',pyramidPath,pyramidSeed});
    assert.equal(p.continuedNetworkRequests,0);assert.deepEqual(p.errors,[]);
    assert.deepEqual(p.greetingKinds,['anonymous']);assert.equal(p.connections,1);assert.equal(p.mapSockets,1);
    assert.deepEqual([p.firstScene.regionKind,p.destination.regionKind,p.homeScene.regionKind],[2,20,2]);
    assert.deepEqual([p.firstScene.regionSeed,p.destination.regionSeed,p.homeScene.regionSeed],[1,77,1]);
    assert.equal(p.arrival.dwell>=20,true);assert.ok(p.movedDistance>155 && p.bodyPixels>50);
    assert.equal(p.atWall.regionSeed,77);assert.equal(p.confirmed.transfers,2);
    assert.equal(p.arrival.health,p.home.health);
    t.diagnostic(JSON.stringify({seed:p.destination.regionSeed,arrival:p.arrival.position,wall:p.reached.position,
      moved:p.movedDistance,returned:p.confirmed.position,uniqueTransport:p.connections,receipts:p.confirmed.transfers}));
  } finally { await rm(stage,{recursive:true,force:true}); }
});
