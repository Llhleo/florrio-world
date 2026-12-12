import assert from 'node:assert/strict';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { runNativeReconnectFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory = process.env.WORLD_CANDIDATE_ASSETS;
const executablePath = process.env.WORLD_BROWSER;
const authorityBinary = process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const sourceRoot = process.env.WORLD_CANDIDATE_AUTHORITY_ROOT ?? fileURLToPath(new URL('../../', import.meta.url));

test('real candidate reload restores the same moved Garden actor and renders it again', {
  skip: !directory || !executablePath || !authorityBinary, timeout: 45000,
}, async () => {
  const report = await runNativeReconnectFixture({directory, executablePath, authorityBinary, sourceRoot});
  assert.equal(report.continuedNetworkRequests, 0);
  assert.deepEqual(report.errors, []);
  assert.deepEqual(report.greetingKinds, ['anonymous', 'known-synthetic']);
  assert.equal(report.connections, 2);
  assert.equal(report.closedFirst, true);
  assert.ok(report.first.life > 0);
  assert.ok(report.moved.position[0] > report.first.position[0]);
  assert.equal(report.moved.life, report.first.life);
  assert.deepEqual(report.rejoined, report.moved);
  assert.equal(report.rejoinedScene.stage, 'player');
  assert.equal(report.rejoinedScene.regionKind, 1);
  assert.ok(report.beforeBodyPixels > 100 && report.rejoinedBodyPixels > 100);
});
