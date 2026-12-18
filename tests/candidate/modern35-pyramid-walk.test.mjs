import test from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { loadPyramidSamples,pyramidSeeds } from '../../tools/candidate/modern35-pyramid.mjs';
import { physicsFixture,shapes } from '../../tools/candidate/pyramid-physics-fixture.mjs';

const base=process.env.WORLD_CANDIDATE_ASSETS,modern=process.env.WORLD_MODERN35_ASSETS;
const exe=process.env.WORLD_PYRAMID_WALK_BINARY;
test('six stock seeded wall layouts and actual C++ flower collision/movement', {
  skip:!base||!modern||!exe,timeout:120000,
},t=>{
  const table=shapes(base,modern);
  const golden={1:'bf372e59c2d9a8f1f8029b1ad18caf731b4984f5a1c7def4eba7fa2a2acdcf44',
    77:'6739de502294c7fae542d7a358d397e3df6a91b4f8486cd0faf4f47305ee0f8f'};
  const mazes=new Set();
  const [before,now]=loadPyramidSamples(base,modern,pyramidSeeds,(seed,walls)=>{
    const {sha256,map}=physicsFixture(walls,table);
    if(golden[seed])assert.equal(sha256,golden[seed]);
    const run=spawnSync(exe,[],{input:JSON.stringify(map),encoding:'utf8',timeout:15000,maxBuffer:2048});
    assert.ifError(run.error);assert.equal(run.status,0,'Seed '+seed+': '+run.stderr);
    const result=run.stdout.trim().split(' ');
    assert.deepEqual(result.slice(0,3),['226','194','225']);
    assert.match(result[3],/^[a-f0-9]{64}$/);mazes.add(result[3]);
  });
  for(let i=0;i<now.length;i++)assert.deepEqual(before[i].walls,now[i].walls);
  assert.equal(mazes.size,6);
  t.diagnostic('6 distinct mazes: 225 reachable rooms, 226 open/194 blocked passages, both directions/step modes.');
});

const router=process.env.WORLD_PYRAMID_TRANSFER_BINARY;
test('game router: Desert gate, seeded maze movement/reconnect and return (local only)',{
 skip:!base||!modern||!router,timeout:120000,
},t=>{
 const table=shapes(base,modern);
 loadPyramidSamples(base,modern,[1,77],(seed,walls)=>{
  const {map}=physicsFixture(walls,table);
  // This destination point is explicitly staged from historical upstream map evidence.
  // Most recent live portal position and timing have not been independently observed.
  map.warps.push({id:'pyramid/to_desert',name:'to_desert',kind:'warp',map:'desert',warpPoint:'to_pyramid',
    x:16384,y:32128,shape:{kind:'point',points:[[16384,32128]]}});
  const run=spawnSync(router,[process.cwd()],{input:JSON.stringify(map),encoding:'utf8',timeout:45000,maxBuffer:4096});
  assert.ifError(run.error);assert.equal(run.status,0,'Seed '+seed+': '+run.stderr);
  assert.match(run.stdout,/round trip \+ living reconnect passed/);
 });
 t.diagnostic('Private in-memory WorldRouter: two independent seeded runs. No shipping route or use of live data.');
});
