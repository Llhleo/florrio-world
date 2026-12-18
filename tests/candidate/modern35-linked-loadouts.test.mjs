import assert from 'node:assert/strict';
import test from 'node:test';
import { loadModernSyncPlan,verifyModern35LoadoutEvidence } from '../../tools/candidate/modern35-sync.mjs';
import { candidateIdentity } from '../../tools/candidate/native-preview.mjs';
import { modernClient } from '../../tools/candidate/modern35-identity.mjs';

const baseAssets=process.env.WORLD_CANDIDATE_ASSETS, modernAssets=process.env.WORLD_MODERN35_ASSETS;
test('an independently saved talent preset cannot satisfy the combined equipment/tree release gate',()=>{
  const plan=loadModernSyncPlan();
  const feature=plan.features.find(f=>f.id==='linked-talent-loadouts');
  assert.equal(feature.officialEvidence,'embedded-changelog');
  assert.match(feature.releaseGate,/actual gear, talents and effects/);
  assert.match(feature.releaseGate,/Independent talent preset switching does not satisfy/);
});
test('both pinned English changelogs distinguish the Dec 7 gear-triggered association from standalone talent presets',
  {skip:!baseAssets||!modernAssets},()=>{
  assert.deepEqual(verifyModern35LoadoutEvidence({baseAssets,modernAssets}),{
    baseline:candidateIdentity.build,target:modernClient.build,announcement:'2026-12-07',
    selectsAssociatedTreeOnGearLoad:true,nativePairSwitchVerified:false,serverParityVerified:false,
  });
  assert.throws(()=>verifyModern35LoadoutEvidence({baseAssets,modernAssets:baseAssets}),/SHA-256 mismatch/);
});
