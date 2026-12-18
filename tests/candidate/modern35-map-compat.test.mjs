import assert from 'node:assert/strict';
import test from 'node:test';
import { comparePinnedMapGeometry, auditModern35MapCompatibility, checkTilesetGeometry } from '../../tools/candidate/modern35-sync.mjs';

const enabled=[{
  id:'garden',asset:'maps/garden.tmj',route:'map-0',compiledSha256:'a'.repeat(64)
}];
const map=(width=10)=>Buffer.from(JSON.stringify({width, layers:[{id:1}]}));
const readSource=()=>Buffer.from('{"layers":[{"id":1}], "width":10}');

test('latest authored terrain requires precise baseline bytes and matching candidate source',()=>{
  assert.equal(comparePinnedMapGeometry(enabled,new Map([['maps/garden.tmj',map()]]),
    new Map([['maps/garden.tmj',map()]]),readSource).length,1);
  assert.throws(()=>comparePinnedMapGeometry(enabled,new Map([['maps/garden.tmj',map()]]),
    new Map([['maps/garden.tmj',map(11)]]),readSource),/pinned client map changed/);
  assert.throws(()=>comparePinnedMapGeometry(enabled,new Map([['maps/garden.tmj',map(11)]]),
    new Map([['maps/garden.tmj',map(11)]]),readSource),/differs from authoritative map source/);
  assert.throws(()=>comparePinnedMapGeometry(enabled,new Map(),new Map(),readSource),/pinned client map absent/);
});
test('art paths can differ but tile collision cannot',()=>{
  const ts=(image,size)=>Buffer.from(JSON.stringify({tiles:[{id:1,image,objectgroup:{objects:[{width:size}]}}]}));
  assert.doesNotThrow(()=>checkTilesetGeometry(ts('one.svg',20),ts('two.svg',20)));
  assert.throws(()=>checkTilesetGeometry(ts('one.svg',20),ts('one.svg',21)),/differs from authoritative tileset geometry/);
});
const modernAssets=process.env.WORLD_MODERN35_ASSETS,baseAssets=process.env.WORLD_CANDIDATE_ASSETS;
test('actual pinned 35adb4f files verify all enabled map sources but not inactive/dynamic entry',{skip:!modernAssets||!baseAssets},()=>{
  const r=auditModern35MapCompatibility({modernAssets,baseAssets});
  assert.deepEqual(r.enabled.map(m=>m.id),[
    'ant_hell','desert','factory','garden','hel','jungle','ocean','sewers','training_grounds'
  ]);
  assert.equal(r.knownStaticTransferCount,21);
  assert.equal(r.tilesetsVerified,2);
  assert.equal(r.crystalRoom.authoredAssetPresent,true);
  assert.equal(r.crystalRoom.enabledInCandidate,false);
  assert.deepEqual(r.unresolvedDynamicMaps,['br/pyramid','pyramid']);
  assert.equal(r.officialGameplayVerified,false);
  assert.equal(r.canActivate,false);
});
