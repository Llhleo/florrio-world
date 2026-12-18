import assert from 'node:assert/strict';
import test from 'node:test';
import { inspectModernClient } from '../../tools/candidate/dec18-native-smoke.mjs';
import { auditModernAudioDecode } from '../../tools/candidate/modern35-sync.mjs';

const modernAssets=process.env.WORLD_MODERN35_ASSETS, executablePath=process.env.WORLD_BROWSER;
const baseline=process.env.WORLD_CANDIDATE_ASSETS;

test('Chromium decodes the entire pinned stock MP3 inventory to finite non-silent PCM with network blocked',{
  skip:!modernAssets||!executablePath,timeout:45000,
},async()=>{
  const result=await auditModernAudioDecode({modernAssets,executablePath});
  assert.deepEqual([result.embeddedMp3,result.byteCount,result.ok,result.nonSilent,result.failedCount],
    [257,896884,257,257,0]);
  assert.equal(result.sampleRate,48000);
  assert.equal(result.peakChannels,1);
  // Container padding and codec implementation versions can differ: require
  // credible decoded durations without mistaking exact PCM for game timing.
  assert.ok(result.minFrames>=2000&&result.maxFrames<60000);
  assert.ok(result.totalFrames>2800000&&result.totalFrames<2900000);
  assert.equal(result.blockedRequests,0);
  assert.equal(result.inGamePlaybackVerified,false);
  assert.equal(result.canActivate,false);
});

test('audio audit rejects a historical client before starting a browser',{skip:!baseline},async()=>{
  await assert.rejects(auditModernAudioDecode({modernAssets:baseline,executablePath:'/not-used'}),
    /client\.js SHA-256 mismatch/);
});

// This is a reproducible PREFLIGHT observation for this exact pin. It does
// not require silence in gameplay or establish that in-game audio works.
test('stock guest can operate pre-world settings, without a pre-world Audio tab or observed live audio', {
  skip:!modernAssets||!executablePath,timeout:90000,
},async()=>{
  const run=await inspectModernClient({directory:modernAssets,executablePath,titleAudio:true});
  assert.equal(run.greeting?.matchesCurrentAnonymousBuild,true);
  assert.deepEqual(run.connectingMenu,{
    tabs:['Game','Graphics','Controls','Credits'],audioTabPainted:false,
    controlsPainted:true,creditsPainted:true,liveDecode:0,liveGraphConnections:0,
    liveBufferStarts:0,mediaPlay:0,inGamePlaybackVerified:false,
  });
});
