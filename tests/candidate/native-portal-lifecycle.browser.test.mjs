import assert from 'node:assert/strict';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { runNativeAuthorityRespawnFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory=process.env.WORLD_CANDIDATE_ASSETS, executablePath=process.env.WORLD_BROWSER;
const authorityBinary=process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const sourceRoot=process.env.WORLD_CANDIDATE_AUTHORITY_ROOT ?? fileURLToPath(new URL('../../',import.meta.url));

// Only Desert has been validated end-to-end in the candidate browser harness.
for (const [map,kind] of Object.entries({desert:2})) {
  test('real native Garden entrance, battle, death, respawn and reload: '+map,{
    skip:!directory||!executablePath||!authorityBinary||process.env.WORLD_CANDIDATE_PORTAL_TRIAL!=="1",timeout:70000,
  },async t=>{
    const p=await runNativeAuthorityRespawnFixture({directory,executablePath,authorityBinary,sourceRoot,map});
    assert.deepEqual(p.errors,[]);
    assert.equal(p.continuedNetworkRequests,0);
    assert.deepEqual(p.greetingKinds,['anonymous','known-synthetic']);
    const r=p.portalTrial;
    assert.equal(r.stage.map,'garden');
    assert.equal(r.stage.inside,false);
    assert.equal(r.inside.inside,true);
    assert.equal(r.arrival.map,map);
    assert.ok(r.arrival.dwell>=20);
    assert.equal(r.destination.regionKind,kind);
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
    assert.ok(r.after.body>100);
    t.diagnostic(JSON.stringify({map,arrival:r.arrival.position,motion:r.moved.position,hp:r.hit.targetHp,client:r.health,rejoined:true}));
  });
}
