import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import test from 'node:test';
import { inspectModernClient } from '../../tools/candidate/dec18-native-smoke.mjs';
import { runNativeBrowserFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const latest=process.env.WORLD_MODERN35_ASSETS, baseline=process.env.WORLD_CANDIDATE_ASSETS;
const executablePath=process.env.WORLD_BROWSER, builder=process.env.WORLD_CANDIDATE_BOOTSTRAP_BINARY;
const enabled=Boolean(executablePath&&latest&&baseline&&builder);
function readSceneFixture() {
  const lines=execFileSync(builder,['--bootstrap','scene'],{encoding:'utf8',timeout:5000,maxBuffer:65536})
    .trim().split('\n');
  assert.equal(lines.length,5);
  return lines.map(line=>{
    assert.match(line,/^(?:[0-9a-f]{2}){1,2048}$/);
    return Buffer.from(line,'hex');
  });
}

test('the unchanged CF starter works through native Ready and Garden but fails at identity on stock 35adb4f',{
  skip:!enabled,timeout:120000,
},async()=>{
  const frames=readSceneFixture(), syntheticCfIdentity=frames[0];

  const old=await inspectModernClient({directory:baseline,baseline:true,executablePath,syntheticCfIdentity});
  assert.deepEqual(old.greeting,{length:86,matchesCurrentAnonymousBuild:true,type:48});
  assert.equal(old.syntheticReply?.sent,true);
  assert.equal(old.syntheticReply.identityState,'synthetic');

  const positive=await runNativeBrowserFixture({
    directory:baseline,executablePath,guest:true,
    guestBootstrap:{expectedStage:'scene',createFrames:()=>frames,observeWithExecutable:builder},
  });
  assert.equal(positive.continuedNetworkRequests,0);
  assert.deepEqual(positive.errors,[]);
  assert.equal(positive.lobbyObservation.stage,'lobby');
  assert.equal(positive.sceneObservation.stage,'player');
  assert.deepEqual(positive.sceneObservation.playerPosition,{x:720,y:1000});
  assert.ok(positive.snapshotObservation.some(record=>/^ready-request 1 [1-9]\d*$/.test(record)));

  const modern=await inspectModernClient({directory:latest,executablePath,syntheticCfIdentity});
  assert.deepEqual(modern.greeting,{length:86,matchesCurrentAnonymousBuild:true,type:48});
  assert.equal(modern.syntheticReply?.sent,true);
  assert.equal(modern.syntheticReply.identityState,'absent');
  assert.equal(modern.syntheticReply.sawConnecting,true);
  // At least three binary frames after the one synthetic reply. A stalled
  // guest must not be mistaken for one whose socket was never opened.
  assert.ok(modern.syntheticReply.subsequentBinaryMessages>=3);
});
