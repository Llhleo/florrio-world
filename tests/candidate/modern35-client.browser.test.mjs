import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { inspectModernClient, verifyModernClient } from '../../tools/candidate/dec18-native-smoke.mjs';

const latest=process.env.WORLD_MODERN35_ASSETS, baseline=process.env.WORLD_CANDIDATE_ASSETS;
const executablePath=process.env.WORLD_BROWSER;
const enabled=Boolean(executablePath&&latest&&baseline);
const rankIndices=Array.from({length:9},(_,i)=>i);
const lookup=(rows,sid)=>{const matches=rows.filter(row=>row.sid===sid);assert.equal(matches.length,1,sid);return matches[0];};
const tooltip=(row,rank,field)=>{const matches=row.rarities[rank].tooltip.filter(q=>q[0]===field);assert.equal(matches.length,1,field);return matches[0].slice(1);};
test('a damaged modern JS file fails before browser launch',()=>{
  assert.throws(()=>verifyModernClient(Buffer.from('bad'),Buffer.alloc(8)),/Unrecognized js/);
});

test('stock desktop/portrait modern guest and baseline desktop emit their own exact fresh greetings; native catalogs have only the characterized deltas',{skip:!enabled,timeout:180000},async()=>{
  const modernJs=readFileSync(path.join(latest,'client.js')),oldWasm=readFileSync(path.join(baseline,'client.wasm'));
  assert.throws(()=>verifyModernClient(modernJs,oldWasm),/Unrecognized wasm/);
  const current=await inspectModernClient({directory:latest,executablePath});
  const prior=await inspectModernClient({directory:baseline,executablePath,baseline:true});
  const mobile=await inspectModernClient({directory:latest,executablePath,portrait:true});
  for(const run of [current,prior,mobile]) {
    assert.equal(run.guestTitle,true);
    assert.deepEqual(run.syntheticRoutes,['local discovery fixture','local latency fixture','local socket fixture']);
    assert.deepEqual(run.greeting,{length:86,matchesCurrentAnonymousBuild:true,type:48});
  }
  assert.notEqual(current.build,prior.build);
  assert.deepEqual(mobile.catalog,current.catalog);
  const a=prior.catalog,b=current.catalog;
  assert.equal(a.talents.length,96);assert.deepEqual(a.talents,b.talents);
  assert.deepEqual([a.petals.length,a.mobs.length,b.petals.length,b.mobs.length],[119,73,120,75]);
  const extra=(before,after)=>after.filter(r=>!before.some(p=>p.id===r.id)).map(({id,sid})=>[id,sid]);
  assert.deepEqual(extra(a.petals,b.petals),[[120,'crystal']]);
  assert.deepEqual(extra(a.mobs,b.mobs),[[85,'scarab'],[86,'scarab_golden']]);
  assert.deepEqual(extra(b.petals,a.petals),[]);assert.deepEqual(extra(b.mobs,a.mobs),[]);
  const crystal=lookup(b.petals,'crystal');
  for(const r of rankIndices){
    assert.deepEqual(tooltip(crystal,r,'Petal/Attribute/Health'),[5*3**r,'normal']);
    assert.deepEqual(tooltip(crystal,r,'Petal/Attribute/Damage'),[10*3**r,'normal']);
  }
  assert.equal(crystal.rarities[0].reloadTime,2500);
  for(const [sid,count] of [['scarab',1],['scarab_golden',10]]) {
    const row=lookup(b.mobs,sid);
    assert.deepEqual(row.drops.find(x=>x.type===120),{type:120,baseChance:1,count});
    assert.deepEqual(tooltip(row,0,'Mob/Attribute/Health'),[20,'armored']);
    assert.deepEqual(tooltip(row,0,'Mob/Attribute/Damage'),[10,'normal']);
  }
  // Compare *all* common rows, with only observed public catalog deltas
  // removed from the comparison. No drop-rate/AI claim is made.
  for(const older of a.petals) {
    const newer=structuredClone(lookup(b.petals,older.sid));
    if(older.sid==='dust') for(const r of rankIndices) {
      const before=tooltip(older,r,'Petal/Attribute/Damage'),after=tooltip(newer,r,'Petal/Attribute/Damage');
      assert.ok(Math.abs(after[0]/before[0]-1.25)<1e-6);
      newer.rarities[r].tooltip.find(t=>t[0]==='Petal/Attribute/Damage')[1]=before[0];
    }
    assert.deepEqual(newer,older,older.sid);
  }
  let explicitCounts=0;
  for(const older of a.mobs) {
    const newer=structuredClone(lookup(b.mobs,older.sid));
    for(const entry of newer.drops??[]) {assert.equal(entry.count,1);delete entry.count;++explicitCounts;}
    if(older.sid==='rock'||older.sid==='fly') for(const r of rankIndices) {
      if(older.sid==='rock') {
        const field='Mob/Attribute/Damage';
        assert.equal(tooltip(older,r,field)[1],'blunt');
        assert.equal(tooltip(newer,r,field)[1],'normal');
        newer.rarities[r].tooltip.find(t=>t[0]===field)[2]='blunt';
      } else {
        for (const field of ['Mob/Attribute/Health','Mob/Attribute/Evasion']) {
          const [before]=tooltip(older,r,field),[after]=tooltip(newer,r,field);
          if(field.endsWith('/Health')) assert.equal(after,4*before);
          else {assert.ok(Math.abs(before-.9)<1e-6);assert.ok(Math.abs(after-.6)<1e-6);}
          newer.rarities[r].tooltip.find(t=>t[0]===field)[1]=before;
        }
      }
    }
    assert.deepEqual(newer,older,older.sid);
  }
  assert.equal(explicitCounts,174);
});

test('mixed-version probe refuses any reply other than the synthetic CF identity before launch',async()=>{
  await assert.rejects(inspectModernClient({syntheticCfIdentity:Buffer.alloc(19)}),/locally generated CF synthetic identity/);
});
