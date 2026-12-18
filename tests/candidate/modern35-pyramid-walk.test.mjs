import test from 'node:test';
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { spawnSync } from 'node:child_process';
import { loadPyramidSamples,pyramidSeeds } from '../../tools/candidate/modern35-pyramid.mjs';
import { auditModern35MapCompatibility } from '../../tools/candidate/modern35-sync.mjs';

// Does not store the geometry, art or binaries or enable a map.
function physicsFixture(walls,shapes) {
  assert.equal(walls.byteLength,63*63*4);
  const collision=[],hash=createHash('sha256');
  for(let i=0;i<63*63;i++){
    const gid=walls.readUInt32LE(i*4); if(gid===0) continue;
    const tileId=(gid & 0x1fffffff)-1;
    assert.ok(tileId>=120 && tileId<=123);
    const objects=shapes.get(tileId).objectgroup.objects;
    assert.equal(objects.length,1);
    const {x,y,width,height,polygon}=objects[0];
    const vertices=polygon??[[0,0],[width,0],[width,height],[0,height]].map(([x,y])=>({x,y}));
    const points=vertices.map(p=>{
      let a=x+p.x,b=y+p.y;
      if(gid & 0x20000000) [a,b]=[b,a];
      if(gid & 0x80000000) a=256-a;
      if(gid & 0x40000000) b=256-b;
      return [(i%63)*512+a*2,Math.floor(i/63)*512+b*2];
    });
    hash.update((polygon?'0:':'1:')+points.map(p=>p.join(',')).join(';')+'\n');
    collision.push(points);
  }
  assert.equal(collision.length,3066);
  const sha256=hash.digest('hex');
  const bounds={minX:0,minY:0,maxX:32256,maxY:32256};
  return {sha256,map:{schema:'world.compiled-map/1',source:{sha256},mapId:'pyramid',
    grid:{width:63,height:63,tileWidth:512},bounds,playableRegion:bounds,spawn:[16384,32128],
    collision,checkpoints:[],warps:[],respawnAreas:[],spawnAreas:[]}};
}
const base=process.env.WORLD_CANDIDATE_ASSETS,modern=process.env.WORLD_MODERN35_ASSETS;
const exe=process.env.WORLD_PYRAMID_WALK_BINARY;
function shapes(){
  assert.equal(auditModern35MapCompatibility({modernAssets:modern,baseAssets:base}).tilesetsVerified,2);
  const tiles=JSON.parse(readFileSync(new URL('../../reference/2026-12-04/embedded/tiles/tileset.tsj',import.meta.url)));
  assert.equal(tiles.tilewidth,256);assert.equal(tiles.tileheight,256);
  return new Map(tiles.tiles.map(tile=>[tile.id,tile]));
}
test('six stock seeded wall layouts and actual C++ flower collision/movement', {
  skip:!base||!modern||!exe,timeout:120000,
},t=>{
  const table=shapes();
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
 const table=shapes();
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
