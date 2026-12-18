import assert from 'node:assert/strict';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { runNativeAuthorityRespawnFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory=process.env.WORLD_CANDIDATE_ASSETS, executablePath=process.env.WORLD_BROWSER;
const authorityBinary=process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const sourceRoot=process.env.WORLD_CANDIDATE_AUTHORITY_ROOT ?? fileURLToPath(new URL('../../',import.meta.url));

// Each case starts just outside its authored entrance. The stock cf6185d2 UI
// must drive the crossing, render a player, deal damage, respawn and reconnect.
// This does not use or qualify the newer 35adb4f client.
const cases=[
  ['desert',2,'wild'],['ocean',3,'wild'],['jungle',4,'wild'],['sewers',17,'wild'],
  ['ant_hell',7,'experienced'],['factory',19,'experienced'],
  ['ant_hell',7,'isolated'],['factory',19,'isolated'],
];
for (const [map,kind,portalProfile] of cases) {
  // Hostile high-tier entrances get two independent proofs: normal level-200
  // health amid the wild population, plus a controlled-population fresh guest.
  const scenario={wild:'wild ecology; fresh',experienced:'wild ecology; Lv200',isolated:'controlled population; fresh'}[portalProfile];
  test('real native Garden entrance, battle, death, respawn and reload: '+map+' ('+scenario+')',{
    skip:!directory||!executablePath||!authorityBinary||process.env.WORLD_CANDIDATE_PORTAL_TRIAL!=="1",timeout:70000,
  },async t=>{
    const p=await runNativeAuthorityRespawnFixture({directory,executablePath,authorityBinary,sourceRoot,map,portalProfile});
    assert.deepEqual(p.errors,[]);
    assert.equal(p.continuedNetworkRequests,0);
    assert.deepEqual(p.greetingKinds,['anonymous','known-synthetic']);
    const r=p.portalTrial;
    assert.equal(r.stage.map,'garden');
    assert.equal(r.stage.inside,false);
    assert.equal(r.inside.inside,true);
    assert.equal(r.arrival.map,map);
    assert.ok(r.arrival.dwell>=20);
    assert.equal(r.destination.stage,'player');
    assert.equal(r.destination.regionKind,kind);
    assert.equal(r.moved.map,map);
    assert.equal(r.before.targetHp,100);
    assert.ok(r.body>100);
    assert.equal(r.hit.attack,true);
    assert.ok(r.hit.targetHp<100 && r.hit.targetHp>0);
    assert.equal(r.health,Math.round(255*r.hit.targetHp/100));
    assert.equal(p.dead.life,r.arrival.life);
    assert.equal(p.dead.alive,false);
    assert.equal(p.dead.health,0);
    assert.notEqual(p.fresh.life,p.dead.life);
    assert.equal(p.fresh.alive,true);
    assert.ok(p.fresh.health>0 && p.fresh.protected);
    assert.equal(p.rendered.stage,'player');
    assert.equal(p.rendered.regionKind,kind);
    assert.equal(p.renderedHandle,98305);
    assert.ok(p.bodyPixels>100);
    assert.equal(r.rejoined.life,p.fresh.life);
    assert.equal(r.rejoined.map,map);
    assert.equal(r.after.scene.stage,'player');
    assert.equal(r.after.scene.regionKind,kind);
    assert.ok(r.after.body>100);
    t.diagnostic(JSON.stringify({map,arrival:r.arrival.position,motion:r.moved.position,dwell:r.arrival.dwell,hp:r.hit.targetHp,client:r.health,bodyPixels:[r.body,p.bodyPixels,r.after.body],rejoined:true}));
  });
}

test('Desert: real attack starts wild Mummy Undead, expiry removes its native entity',{
  skip:!directory||!executablePath||!authorityBinary||process.env.WORLD_CANDIDATE_PORTAL_TRIAL!=="1",timeout:70000,
},async t=>{
  const p=await runNativeAuthorityRespawnFixture({directory,executablePath,authorityBinary,sourceRoot,
    map:'desert',mummyEncounter:true});
  const r=p.portalTrial;
  assert.deepEqual(p.errors,[]);
  assert.equal(p.continuedNetworkRequests,0);
  assert.equal(r.arrival.map,'desert');
  assert.equal(r.destination.regionKind,2);
  assert.equal(r.before.targetHp,6);
  assert.equal(r.before.targetMaxHp,70);
  assert.equal(r.hit.attack,true);
  assert.equal(r.hit.targetHp,1);
  assert.equal(r.hit.targetEffects & 20,20);
  assert.equal(r.health,4);
  assert.equal(r.mummyGone,true);
  t.diagnostic('Real client: Garden → Desert, Basic hit, 1/70 HP (byte 4), then removal.');
});
