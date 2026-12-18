import test from 'node:test';
import assert from 'node:assert/strict';
import {loadPyramidSamples,migrateOrdinaryPyramidPools,pyramidSeeds} from '../../tools/candidate/modern35-pyramid.mjs';
import {auditModern35MapCompatibility} from '../../tools/candidate/modern35-sync.mjs';

const ordinary={difficulty:15,capacity:31.25,force:255,max:255,pool:[[77,10],[79,1],[67,1]]};
const boss={difficulty:15,capacity:1,force:7,max:255,pool:[[78,1]]};
test('migration only changes the normal Pyramid pool, not its boss or another map',()=>{
  const changed=migrateOrdinaryPyramidPools('pyramid',[ordinary,boss]);
  assert.deepEqual(changed[0].pool,[...ordinary.pool,[85,1]]);
  assert.equal(ordinary.pool.length,3);
  assert.deepEqual(changed[1],boss);
  for(const map of ['desert','br/pyramid'])assert.throws(()=>migrateOrdinaryPyramidPools(map,[ordinary,boss]));
  for(const rows of [[ordinary,ordinary],[ordinary,boss,boss],[{...ordinary,pool:[[86,1]]},boss],changed])
    assert.throws(()=>migrateOrdinaryPyramidPools('pyramid',rows));
});

const baseAssets=process.env.WORLD_CANDIDATE_ASSETS,modernAssets=process.env.WORLD_MODERN35_ASSETS;
test('six stock Pyramid seeds: geometry unchanged, authoritative migration plan fits every generated mob row',{
  skip:!baseAssets||!modernAssets,timeout:60000,
},t=>{
  const terrain=auditModern35MapCompatibility({modernAssets,baseAssets});
  assert.equal(terrain.tilesetsVerified,2);
  const [base,current]=loadPyramidSamples(baseAssets,modernAssets);
  // Separately pinned to upstream 52618cae seed 1 and 77, NOT calculated from this target.
  const older={
    1:['c7617ffc84c5dc8034d99c534a4d49ecd4987e289fa08fe310ad8e900d43ee01','461cb33a956b66aef2e423d9176f61955e7178ef352e65f87d343eb0796f9e84'],
    77:['f4ccec143632e754f4df487b3dcda0ae60767ec5e002154bc605b36e83eacf8c','0b5479031c3a892fd2a27fa0464d185d564097cd2bb0712f909586c2580a5e43'],
  };
  let regular=0;
  base.forEach((a,i)=>{
    const b=current[i],expected=migrateOrdinaryPyramidPools('pyramid',a.regions);
    assert.equal(b.seed,pyramidSeeds[i]);
    assert.deepEqual(a.floor,b.floor);assert.deepEqual(a.walls,b.walls);
    assert.equal(a.walls.nonempty,3066);
    if(older[b.seed])assert.deepEqual([b.floor.sha,b.walls.sha],older[b.seed]);
    assert.deepEqual(b.regions,expected);
    regular+=b.regions.length-1;
  });
  assert.equal(regular,77);
  t.diagnostic('77 ordinary regions gained #85 at weight 1; 6 separate Super Pharaoh regions unchanged.');
});
