import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtemp, rm, stat } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { root } from '../tools/client/verify.mjs';
import { startWorldHost } from '../tools/client/serve.mjs';

const nativeBinary = process.env.WORLD_TEST_NATIVE_BINARY || path.join(root, 'build/world/native/world_host');

test('front-end API, CLI and native executable reject bad timing/worker settings before listening', async () => {
  const dir = await mkdtemp(path.join(tmpdir(), 'florr-invalid-options-'));
  const db = path.join(dir, 'must-not-exist.sqlite');
  try {
    for (const [option, property, max] of [
      ['tick-ms', 'tickMs', 1_000], ['publish-ms', 'publishMs', 86_400_000], ['world-threads', 'worldThreads', 64],
    ]) {
      for (const value of [null, '2', false, NaN, Infinity, -1, 0, 1.2, max + 1]) {
        await assert.rejects(startWorldHost({ [property]: value }), /must be a decimal integer/);
      }
      for (const value of ['', '-1', '0', '+2', '0x10', '2.5', '2e1', '2 ', ' 2', String(max + 1), '99999999999999999999']) {
        const result = spawnSync(nativeBinary, ['--database', db, '--' + option, value], { encoding: 'utf8', timeout: 3000 });
        assert.equal(result.status, 1, result.error?.message);
        assert.match(result.stderr, /must be a decimal integer/);
        assert.equal(result.stdout, '');
      }
      for (const args of [['--' + option + '=0x10'], ['--' + option, '2', '--' + option, '3']]) {
        const result = spawnSync(process.execPath, ['tools/client/serve.mjs', ...args], { encoding: 'utf8', timeout: 3000 });
        assert.equal(result.status, 1);
        assert.match(result.stderr, /decimal integer|Duplicate option/);
      }
      for (const args of [['--' + option], ['--' + option, '2', '--' + option, '3']]) {
        const result = spawnSync(nativeBinary, ['--database', db, ...args], { encoding: 'utf8', timeout: 3000 });
        assert.equal(result.status, 1);
        assert.match(result.stderr, /Missing option value|Duplicate option/);
        assert.equal(result.stdout, '');
      }
    }
    await assert.rejects(stat(db), { code: 'ENOENT' });
  } finally { await rm(dir, { recursive: true, force: true }); }
});

test('actual loopback host forwards optional cadences independently; health only exposes immutable build identity', async () => {
  const dir = await mkdtemp(path.join(tmpdir(), 'florr-runtime-http-'));
  try {
    let immutable;
    for (const options of [{}, { tickMs: 30 }, { publishMs: 75 }, { tickMs: 25, publishMs: 40, worldThreads: 2 }]) {
      const host = await startWorldHost({ ...options, database: path.join(dir, 'test.sqlite'), nativeBinary });
      try {
        const response = await fetch(new URL('world/health', host.url));
        assert.equal(response.status, 200);
        const health = await response.json();
        const expected = { stepMs: options.tickMs ?? 50, publishMs: options.publishMs ?? 50, worldThreads: options.worldThreads ?? 1 };
        assert.deepEqual(health.simulation, expected);
        const startup = JSON.parse(host.nativeLog.split('\n').find(line => line.startsWith('{"event":"startup"')));
        for (const [key,value] of Object.entries(expected)) assert.equal(startup.simulation[key], value);
        assert.match(health.builtAtUtc, /^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$/);
        assert.match(health.sourceSha256, /^[0-9a-f]{64}$/);
        for (const key of ['environment', 'runtime', 'os', 'pid', 'cwd', 'paths', 'sourceFiles'])
          assert.equal(Object.hasOwn(health, key), false);
        assert.equal(health.worldMaps.index, 'data/maps/index.json');
        assert.ok(!JSON.stringify(health).includes(root));
        immutable ??= health.sourceSha256;
        assert.equal(health.sourceSha256, immutable);
      } finally { await host.close(); }
    }
  } finally { await rm(dir, { recursive: true, force: true }); }
});
