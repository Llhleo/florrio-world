import assert from 'node:assert/strict';
import test from 'node:test';
import { createHash } from 'node:crypto';
import { execFile } from 'node:child_process';
import { mkdtemp, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { promisify } from 'node:util';
import { runNativeBrowserFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const exec = promisify(execFile);
const directory = process.env.WORLD_CANDIDATE_ASSETS;
const executablePath = process.env.WORLD_BROWSER;
const bootstrapBinary = process.env.WORLD_CANDIDATE_BOOTSTRAP_BINARY;
const authorityBinary = process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const authorityRoot = process.env.WORLD_CANDIDATE_AUTHORITY_ROOT ?? fileURLToPath(new URL('../../', import.meta.url));
const browserInputs = { directory, executablePath, guest: true };
const browserTest = { skip: !directory || !executablePath, timeout: 45000 };

test('cf6185d2 native client boots, exposes Fossil, and emits a validated guest greeting', {
  ...browserTest,
}, async () => {
  let verifiedDigest;
  let parsedByNative = false;
  const helloBinary = process.env.WORLD_CANDIDATE_HELLO_BINARY;
  const report = await runNativeBrowserFixture({
    ...browserInputs,
    async onAnonymousGreeting(bytes) {
      verifiedDigest = createHash('sha256').update(bytes).digest('hex');
      if (!helloBinary) return;
      const temp = await mkdtemp(path.join(tmpdir(), 'world-candidate-guest-'));
      try {
        const greeting = path.join(temp, 'empty-guest.bin');
        await writeFile(greeting, bytes, { mode: 0o600 });
        const { stdout } = await exec(helloBinary, [greeting], { timeout: 5000 });
        assert.match(stdout, /candidate guest hello:.*passed/);
        parsedByNative = true;
      } finally {
        await rm(temp, { recursive: true, force: true });
      }
    },
  });
  assert.equal(report.build, 'cf6185d2dc13ee53eb001bc77cf608c2106c6e61');
  assert.ok(report.nativeGuestButton);
  assert.equal(report.catalog.petalCount, 119);
  assert.equal(report.catalog.fossilId, 119);
  assert.equal(report.continuedNetworkRequests, 0);
  assert.deepEqual(report.errors, []);
  assert.ok(report.firstGameFrame?.matchesPublicAnonymousGreeting);
  assert.equal(report.firstGameFrame.bytes, 86);
  assert.equal(report.firstGameFrame.publicGreetingSHA256, verifiedDigest);
  if (helloBinary) assert.equal(parsedByNative, true);
  assert.ok(report.paths.includes('/world/socket/world-map-0'), JSON.stringify(report.paths));
  assert.deepEqual(report.guestObservation, {
    stage: 'greeting', responseFrameCount: 0, identity: 'absent', profileReady: false,
    nicknameMatched: false, fossilCount: 0, trailingProgress: 0, nativeReadyDrawn: false,
  });
});

test('guest preview rejects a mixed reply batch rather than send a valid prefix', browserTest, async () => {
  let generated = false;
  await assert.rejects(runNativeBrowserFixture({
    ...browserInputs,
    guestBootstrap: {
      expectedStage: 'identity',
      createFrames(bytes) {
        assert.equal(bytes.length, 86);
        generated = true;
        return [Uint8Array.of(0), 'this is not a binary reply'];
      },
    },
  }), /Invalid local candidate bootstrap frames/);
  assert.equal(generated, true);
});

test('native catalog callback confirms preview Dust alongside petal and mob rows without joining', browserTest, async () => {
  let callbackCount = 0;
  const report = await runNativeBrowserFixture({
    directory, executablePath, candidateDustBalance: true,
    async onNativeCatalog({ petals, mobs }) {
      callbackCount++;
      assert.equal(petals.length, 119);
      assert.equal(mobs.length, 73);
      const fossil = petals.find(row => row.sid === 'fossil');
      assert.equal(fossil?.id, 119);
      assert.equal(fossil.rarities[0].tooltip.find(([key]) => key === 'Petal/Attribute/Health')?.[1], 102);
      const dust = petals.find(row => row.sid === 'dust');
      const perParticle = dust.rarities.map(row => row.tooltip?.find(([key]) => key === 'Petal/Attribute/Damage')?.[1]);
      assert.deepEqual(perParticle,
        [5.416666507720947,16.25,48.75,146.25,438.75,1316.25,3948.75,11846.25,35538.75,undefined]);
      assert.equal(dust.rarities[0].numCopies, 3);
      assert.equal(dust.rarities[0].reloadTime, 800);
      const tomb = mobs.find(row => row.sid === 'tomb');
      assert.equal(tomb?.id, 79);
      assert.ok(tomb.drops.some(drop => drop.type === 119));
    },
  });
  assert.equal(callbackCount, 1);
  assert.equal(report.continuedNetworkRequests, 0);
  assert.equal(report.guestObservation.stage, 'title');
  assert.equal(report.firstGameFrame, null);
  assert.ok(!report.paths.some(p => p.startsWith('/world/socket/world-map-')));
});

async function localFrames(stage) {
  const { stdout } = await exec(bootstrapBinary, ['--bootstrap', stage], { timeout: 5000, maxBuffer: 128 * 1024 });
  return parseHexFrames(stdout);
}

function parseHexFrames(stdout) {
  return stdout.trim().split(/\r?\n/).map(line => {
    assert.match(line, /^(?:[0-9a-f]{2})+$/i);
    return Buffer.from(line, 'hex');
  });
}

test('native browser accepts synthetic identity without claiming a profile', {
  ...browserTest, skip: !directory || !executablePath || !bootstrapBinary,
}, async () => {
  const report = await runNativeBrowserFixture({
    ...browserInputs,
    guestBootstrap: { expectedStage: 'identity', createFrames: () => localFrames('identity') },
  });
  assert.equal(report.continuedNetworkRequests, 0);
  assert.deepEqual(report.errors, []);
  assert.deepEqual(report.guestObservation, {
    stage: 'identity', responseFrameCount: 1, identity: 'synthetic', profileReady: false,
    nicknameMatched: false, fossilCount: 0, trailingProgress: 0, nativeReadyDrawn: false,
  });
});

test('an identity-only response cannot satisfy the versioned native profile gate', {
  ...browserTest, skip: !directory || !executablePath || !bootstrapBinary,
}, async () => {
  await assert.rejects(runNativeBrowserFixture({
    ...browserInputs,
    guestBootstrap: { expectedStage: 'profile', createFrames: () => localFrames('identity') },
  }), /Native guest did not reach expected profile stage.*"stage":"identity"/);
});

test('native browser consumes the synthetic profile through candidate-only inventory and progress fields', {
  ...browserTest, skip: !directory || !executablePath || !bootstrapBinary,
}, async () => {
  const report = await runNativeBrowserFixture({
    ...browserInputs,
    guestBootstrap: { expectedStage: 'profile', createFrames: () => localFrames('profile') },
  });
  assert.equal(report.continuedNetworkRequests, 0);
  assert.deepEqual(report.errors, []);
  const obs = report.guestObservation;
  assert.equal(obs.stage, 'profile');
  assert.ok(obs.responseFrameCount > 0);
  assert.equal(obs.identity, 'synthetic');
  assert.equal(obs.profileReady, true);
  assert.equal(obs.nicknameMatched, true);
  assert.equal(obs.fossilCount, 7);
  assert.equal(obs.trailingProgress, 37);
});

test('a profile alone leaves the native initial request pending and does not acknowledge a world tick', {
  ...browserTest, skip: !directory || !executablePath || !bootstrapBinary,
}, async () => {
  const report = await runNativeBrowserFixture({
    ...browserInputs,
    guestBootstrap: { expectedStage: 'profile', createFrames: () => localFrames('profile'), observeWithExecutable: bootstrapBinary },
  });
  assert.equal(report.guestObservation.stage, 'profile');
  assert.deepEqual(report.snapshotObservation, ['initial-request 1 1']);
});

test('the empty candidate snapshot receives epoch/tick 1/1 and advances the native queue to epoch/sequence 1/2', {
  ...browserTest, skip: !directory || !executablePath || !bootstrapBinary,
}, async () => {
  const report = await runNativeBrowserFixture({
    ...browserInputs,
    guestBootstrap: { expectedStage: 'snapshot', createFrames: () => localFrames('snapshot'), observeWithExecutable: bootstrapBinary },
  });
  assert.equal(report.continuedNetworkRequests, 0);
  assert.deepEqual(report.errors, []);
  assert.equal(report.guestObservation.stage, 'profile');
  assert.equal(report.guestObservation.responseFrameCount, 3);
  assert.deepEqual(report.snapshotObservation, ['initial-request 1 1', 'receipt 1 1', 'following-request 1 2']);
  assert.deepEqual(report.sceneObservation, {
    stage: 'connection', viewCount: 0, viewFlags: null, followsPlayer: false,
    readyVisible: false, playerVisible: false, regionKind: null, regionSeed: null, playerPosition: null,
  });
});

test('Garden lobby projection draws an actual Ready button without a followed player', {
  ...browserTest, skip: !directory || !executablePath || !bootstrapBinary,
}, async () => {
  const report = await runNativeBrowserFixture({
    ...browserInputs,
    guestBootstrap: { expectedStage: 'lobby', createFrames: () => localFrames('lobby'), observeWithExecutable: bootstrapBinary },
  });
  assert.equal(report.continuedNetworkRequests, 0);
  assert.deepEqual(report.errors, []);
  assert.deepEqual(report.sceneObservation, {
    stage: 'lobby', viewCount: 1, viewFlags: 4, followsPlayer: false,
    readyVisible: true, playerVisible: false, regionKind: 1, regionSeed: 1, playerPosition: null,
  });
  assert.ok(report.snapshotObservation.includes('receipt 1 2'));
});

test('clicking native Ready transitions from the Garden lobby to a drawn followed player', {
  ...browserTest, skip: !directory || !executablePath || !bootstrapBinary,
}, async () => {
  const report = await runNativeBrowserFixture({
    ...browserInputs,
    guestBootstrap: { expectedStage: 'scene', createFrames: () => localFrames('scene'), observeWithExecutable: bootstrapBinary },
  });
  assert.equal(report.continuedNetworkRequests, 0);
  assert.deepEqual(report.errors, []);
  assert.equal(report.lobbyObservation.stage, 'lobby');
  assert.deepEqual(report.sceneObservation, {
    stage: 'player', viewCount: 1, viewFlags: 0, followsPlayer: true,
    readyVisible: false, playerVisible: true, regionKind: 1, regionSeed: 1, playerPosition: { x: 720, y: 1000 },
  });
  const ready = report.snapshotObservation.findIndex(label => /^ready-request 1 [1-9]\d*$/.test(label));
  assert.ok(ready > report.snapshotObservation.indexOf('receipt 1 2'));
  assert.ok(report.snapshotObservation.indexOf('receipt 1 3') > ready);
});

test('actual native mouse input advances a Garden authority tick and the original client consumes the movement', {
  ...browserTest, skip: !directory || !executablePath || !bootstrapBinary || !authorityBinary,
}, async () => {
  let bootstrap;
  const report = await runNativeBrowserFixture({
    ...browserInputs,
    guestBootstrap: {
      expectedStage: 'movement', observeWithExecutable: bootstrapBinary,
      async createFrames() {
        const { stdout } = await exec(authorityBinary, [authorityRoot, '--start'], { timeout: 5000, maxBuffer: 128 * 1024 });
        bootstrap = parseHexFrames(stdout);
        return bootstrap;
      },
      async onReady(sequence) {
        const { stdout } = await exec(authorityBinary, [authorityRoot, '--start', String(sequence)],
          { timeout: 5000, maxBuffer: 128 * 1024 });
        const frames = parseHexFrames(stdout);
        assert.deepEqual(frames.slice(0,4), bootstrap.slice(0,4));
        assert.equal(frames.length, 5);
        return frames[4];
      },
      onMotion(replayFrames, afterFrameCount) {
        return new Promise((resolve, reject) => {
          const authority = execFile(authorityBinary, [authorityRoot, '--move', String(afterFrameCount)],
            { timeout: 5000, maxBuffer: 8192 }, (error, stdout) => {
              if (error) return reject(error);
              try {
                const moved = JSON.parse(stdout);
                const [frame] = parseHexFrames(moved.frame);
                return resolve({ ...moved, frame });
              } catch (failure) { return reject(failure); }
            });
          authority.stdin.on('error', reject);
          authority.stdin.end(replayFrames.join('\n') + '\n');
        });
      },
    },
  });
  assert.equal(report.continuedNetworkRequests, 0);
  assert.deepEqual(report.errors, []);
  assert.equal(report.sceneObservation.stage, 'player');
  assert.equal(report.movementObservation.motion.epoch, 1);
  assert.ok(report.movementObservation.motion.distance > 0);
  assert.equal(report.movementObservation.motion.sequence, report.movementObservation.authoritySequence);
  assert.deepEqual(report.movementObservation.before, [20736, 24320]);
  assert.ok(report.movementObservation.after[0] > report.movementObservation.before[0]);
  assert.ok(report.movementObservation.beforeBodyPixels > 100);
  assert.ok(report.movementObservation.afterBodyPixels > 100);
  assert.ok(report.snapshotObservation.includes('receipt 1 4'));
});
