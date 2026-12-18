import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { auditModern35MapCompatibility } from './modern35-sync.mjs';

// Does not store the geometry, art or binaries or enable a map.
export function physicsFixture(walls,shapes) {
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
export function shapes(base,modern){
  assert.equal(auditModern35MapCompatibility({modernAssets:modern,baseAssets:base}).tilesetsVerified,2);
  const tiles=JSON.parse(readFileSync(new URL('../../reference/2026-12-04/embedded/tiles/tileset.tsj',import.meta.url)));
  assert.equal(tiles.tilewidth,256);assert.equal(tiles.tileheight,256);
  return new Map(tiles.tiles.map(tile=>[tile.id,tile]));
}
