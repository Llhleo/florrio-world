import assert from 'node:assert/strict';
import test from 'node:test';
import { loadModernSyncPlan, verifyModernDisplayCatalog, verifyModernResourceSync } from '../../tools/candidate/modern35-sync.mjs';

const modernAssets=process.env.WORLD_MODERN35_ASSETS, baseAssets=process.env.WORLD_CANDIDATE_ASSETS;
test('sync plan is portable, covers the new catalog/UI/audio and cannot assert activation',()=>{
  const plan=loadModernSyncPlan();
  assert.equal(plan.canActivate,false);
  assert.equal(plan.profileAndWorldRoundTrip,false);
  assert.equal(plan.displayCatalog.provesLiveBehavior,false);
  assert.equal(plan.resources.musicOrEffectsPlaybackVerifiedInGame,false);
  assert.deepEqual(plan.features.map(x=>x.id),[
    'crystal-scarabs','scarab-drop-counts','audio-and-settings','rock-fly-dust','relic-heal-share',
    'second-chance-warmup','linked-talent-loadouts','body-shapes-type-multipliers-dummy',
    'guild-officers','unique-discovery-announcements','map-art-crystal-room-and-rift','guest-account-linking',
  ]);
  assert.ok(plan.features.every(x=>x.officialEvidence&&x.releaseGate));
  assert.deepEqual(plan.displayCatalog.scarabs.map(x=>[x.id,x.crystalDropCount]),[[85,1],[86,10]]);
  assert.throws(()=>verifyModernDisplayCatalog({petals:[],mobs:[]}),/Wrong native catalog identity/);
});
test('both stock pairs certify audio bytes and localized settings without activation',{
  skip:!modernAssets||!baseAssets,
},()=>{
  const result=verifyModernResourceSync({modernAssets,baseAssets});
  assert.deepEqual(result,{
    build:'35adb4f26da97ae97769676c24d3f4136108e638',verifiedAssets:true,
    addedMp3:257,mediaBytes:896884,audioLocales:7,audioGroups:10,
    unchangedMaps:29,changedCommonResources:68,canActivate:false,
  });
  assert.throws(()=>verifyModernResourceSync({modernAssets:baseAssets,baseAssets}),/client\.js SHA-256 mismatch/);
});
