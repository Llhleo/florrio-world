import assert from 'node:assert/strict';
import test from 'node:test';
import { readFileSync } from 'node:fs';
import { applyVerifiedDisplayDeltas, compareCatalogBalance, readNativeCatalogRows } from '../../tools/candidate/catalog-balance.mjs';

const old = {petals:[{id:1,sid:'basic',rarities:[{rarity:0,raw:{
  tooltip:[['Petal/Attribute/Health',10],['Petal/Attribute/Damage',10],['Petal/Attribute/Armor',0]],
  reloadTime:2500,
}}]}],mobs:[{id:10,sid:'beetle',rarities:[{rarity:0,raw:{
  tooltip:[['Mob/Attribute/HealthRange',60,100],['Mob/Attribute/Damage',15]],
}}]}]};

test('compare explicit numerics by stable ID, SID, real rank and stat key, not tooltip labels', () => {
  const current={
    petals:[{id:1,sid:'basic',rarities:[
      {tooltip:[['Petal/Attribute/Health',10,'tough'],['Petal/Attribute/Damage',11,'pierce']],reloadTime:2500},
      {tooltip:[['Petal/Attribute/Damage',33,'pierce']]},
    ]},{id:119,sid:'fossil',rarities:[{}]}],
    mobs:[{id:10,sid:'beetle',rarities:[{tooltip:[
      ['Mob/Attribute/HealthRange',60,100,'armored'],['Mob/Attribute/Damage',15,'pierce'],
    ]}]}],
  };
  const r=compareCatalogBalance(old,current);
  assert.deepEqual(r.numericDifferences,[{
    category:'petals',id:1,sid:'basic',rarity:0,key:'Damage',private:[10],official:[11],
  }]);
  assert.deepEqual(r.added,[{category:'petals',id:119,sid:'fossil'}]);
  assert.deepEqual(r.ambiguousOrMissing.map(v=>[v.key,v.rarity,v.side]),[['Armor',0,'official'],['Damage',1,'private']]);
  assert.equal(r.equalNumericFields,4);
  assert.equal(r.isServerParityProof,false);
});

test('ambiguous numeric data and stable-ID collision are never treated as matches', () => {
  const conflicting = {id:1,sid:'renamed',rarities:[{}]};
  const duplicate = {...old.petals[0],rarities:[{tooltip:[['Petal/Attribute/Health',1],['Petal/Attribute/Health',2]]}]};
  assert.throws(()=>compareCatalogBalance(old,{petals:[conflicting],mobs:[]}), /identity conflict/i);
  assert.throws(()=>compareCatalogBalance(old,{petals:[duplicate],mobs:[]}), /duplicate tooltip/i);
});

test('browser reader rejects missing exports without fabricating a catalog', () => {
  assert.throws(()=>readNativeCatalogRows({}), /exports unavailable/i);
});

test('candidate numeric overlay updates only recognized matching copies of a field', () => {
  const base = structuredClone(old);
  const rec = base.petals[0].rarities[0];
  rec.derived = {damage:10, attributes:{damage:10,unrelated:3}, body:{contact_damage:10}};
  const changed={category:'petals',id:1,sid:'basic',rarity:0,key:'Damage',private:[10],official:[11]};
  const updated=applyVerifiedDisplayDeltas(base,[changed]);
  assert.deepEqual(updated.petals[0].rarities[0].derived,{damage:11, attributes:{damage:11,unrelated:3},body:{contact_damage:11}});
  assert.equal(updated.petals[0].rarities[0].raw.tooltip[1][1],11);
  assert.equal(rec.derived.damage,10);
  assert.throws(()=>applyVerifiedDisplayDeltas(base,[{...changed,private:[999]}]),/previous value/i);
  assert.throws(()=>applyVerifiedDisplayDeltas(base,[{...changed,category:'mobs'}]),/unsupported/i);
});

test('frozen 125 exact display deltas apply atomically to the actual base catalog', () => {
  const read = file=>JSON.parse(readFileSync(new URL(file,import.meta.url),'utf8'));
  const base=read('../../data/catalog/catalog.json');
  const evidence=read('../../data/candidates/cf6185d2-display-deltas.json');
  assert.equal(evidence.legacyBuild,base.clientBuild);
  assert.equal(evidence.deltas.length,125);
  const preview=applyVerifiedDisplayDeltas(base,evidence.deltas);
  const damage=(source,sid)=>source.petals.find(row=>row.sid===sid).rarities[0].derived.damage;
  assert.deepEqual(['grapes','pollen','sawblade'].map(sid=>damage(preview,sid)),[3.75,47.5,38]);
  assert.deepEqual(['grapes','pollen','sawblade'].map(sid=>damage(base,sid)),[3,38,40]);
});
