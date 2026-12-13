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
