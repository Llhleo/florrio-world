import assert from 'node:assert/strict';
import test from 'node:test';
import { promisify } from 'node:util';
import { execFile } from 'node:child_process';
import { readFile } from 'node:fs/promises';
import { runNativeBrowserFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const exec = promisify(execFile);
const directory = process.env.WORLD_CANDIDATE_ASSETS;
const executablePath = process.env.WORLD_BROWSER;
const decoder = process.env.WORLD_CANDIDATE_BOOTSTRAP_BINARY;
const encoder = process.env.WORLD_CANDIDATE_MAP_BINARY;
const cases = [ ['desert',2], ['ocean',3], ['jungle',4], ['sewers',17], ['ant_hell',7], ['hel',16], ['factory',19], ['training_grounds',0] ];
const testOptions = {skip: !directory || !executablePath || !decoder || !encoder, timeout:45000};

async function spawnPoint(map) {
  return JSON.parse(await readFile(new URL(`../../data/maps/world/${map}.compiled.json`,import.meta.url),'utf8')).spawn;
}

async function mapFrames(...args) {
  const {stdout} = await exec(encoder,args.map(String),{timeout:5000,maxBuffer:16384});
  return stdout.trim().split('\n').map(line => {
    assert.match(line,/^(?:[\da-f]{2})+$/);
    return Buffer.from(line,'hex');
  });
}

for (const [map, kind] of cases) {
  test(`candidate Chromium opens and renders the ${map} region`, testOptions, async () => {
    const spawn = await spawnPoint(map);
    const report = await runNativeBrowserFixture({directory,executablePath,guest:true,guestBootstrap:{
      expectedStage:'scene', mapKind:kind, observeWithExecutable:decoder,
      createFrames: () => mapFrames(map,...spawn),
    }});
    assert.equal(report.continuedNetworkRequests,0);
    assert.deepEqual(report.errors,[]);
    assert.equal(report.lobbyObservation.regionKind,kind);
    assert.equal(report.sceneObservation.stage,'player');
    assert.equal(report.sceneObservation.regionKind,kind);
    assert.deepEqual(report.sceneObservation.playerPosition,{x:spawn[0],y:spawn[1]});
    assert.ok(report.mapBodyPixels>100);
    assert.ok(report.snapshotObservation.includes('receipt 1 3'));
  });
}

for (const [map, kind] of cases) {
  test(`candidate Chromium switches Garden to ${map} on its existing map socket`, testOptions, async () => {
    const garden = await spawnPoint('garden'), destination = await spawnPoint(map);
    const report = await runNativeBrowserFixture({directory,executablePath,guest:true,guestBootstrap:{
      expectedStage:'scene', switchMapKind:kind, observeWithExecutable:decoder,
      createFrames: () => mapFrames('garden',...garden,map,...destination),
    }});
    assert.equal(report.continuedNetworkRequests,0);
    assert.deepEqual(report.errors,[]);
    const change = report.mapSwitchObservation;
    assert.deepEqual(change.handlesBefore,{camera:32770,actor:32769,region:32771});
    assert.deepEqual(change.handlesAfter,{camera:32770,actor:65537,region:65539});
    assert.equal(change.mapSockets,1);
    assert.equal(change.before.regionKind,1);
    assert.equal(change.after.regionKind,kind);
    assert.deepEqual(change.before.playerPosition,{x:garden[0],y:garden[1]});
    assert.deepEqual(change.after.playerPosition,{x:destination[0],y:destination[1]});
    assert.ok(change.bodyPixels>100);
    assert.ok(report.snapshotObservation.includes('receipt 1 4'));
  });
}

test('candidate visual proof only: stock CF renders a seeded Pyramid region',testOptions,async ()=>{
  const point=[16128,16128];
  const v=await runNativeBrowserFixture({directory,executablePath,guest:true,guestBootstrap:{
    expectedStage:'scene',mapKind:20,observeWithExecutable:decoder,createFrames:()=>mapFrames('pyramid',...point),
  }});
  assert.deepEqual(v.errors,[]);assert.equal(v.continuedNetworkRequests,0);
  assert.equal(v.lobbyObservation.regionKind,20);assert.equal(v.sceneObservation.regionKind,20);
  assert.equal(v.sceneObservation.regionSeed,1);assert.equal(v.sceneObservation.stage,'player');
  assert.deepEqual(v.sceneObservation.playerPosition,{x:16128,y:16128});
  assert.ok(v.mapBodyPixels>100);assert.ok(v.snapshotObservation.includes('receipt 1 3'));
});

for(const [from,to] of [['desert','pyramid'],['pyramid','desert']]){
  test('candidate visual proof only: stock CF switches '+from+' to '+to+' on one map socket',testOptions,async ()=>{
    // Synthetic stand-ins at the known Desert entrance and inside the maze, not a portal hit.
    const map={desert:{kind:2,at:[22528,13550]},pyramid:{kind:20,at:[16128,16128]}};
    const a=map[from], b=map[to];
    const view=await runNativeBrowserFixture({directory,executablePath,guest:true,guestBootstrap:{
      expectedStage:'scene',mapKind:a.kind,switchMapKind:b.kind,observeWithExecutable:decoder,
      createFrames:()=>mapFrames(from,...a.at,to,...b.at),
    }});
    assert.deepEqual(view.errors,[]);assert.equal(view.continuedNetworkRequests,0);
    const swap=view.mapSwitchObservation;
    assert.equal(swap.mapSockets,1);
    assert.deepEqual(swap.handlesBefore,{camera:32770,actor:32769,region:32771});
    assert.deepEqual(swap.handlesAfter,{camera:32770,actor:65537,region:65539});
    for(const [scene,state] of [[swap.before,a],[swap.after,b]]){
      assert.equal(scene.stage,'player');
      assert.equal(scene.regionKind,state.kind);assert.equal(scene.regionSeed,1);
      assert.deepEqual(scene.playerPosition,{x:state.at[0],y:state.at[1]});
    }
    assert.ok(swap.bodyPixels>100);assert.ok(view.snapshotObservation.includes('receipt 1 4'));
  });
}
