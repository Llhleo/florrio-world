import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { activeBuild, inspectCandidate, summarizeWasmAbi, validateEvidence } from '../tools/client/candidate-preflight.mjs';

test('Fossil metadata is verified as client evidence, not injected into the legacy catalog', () => {
  const result = inspectCandidate();
  assert.equal(result.activeBuild, '367f7f58cf1d58cdab9c5375804f83d84adb471f');
  assert.equal(result.candidateBuild, 'cf6185d2dc13ee53eb001bc77cf608c2106c6e61');
  assert.equal(activeBuild, result.activeBuild);
  assert.equal(result.fossil.id, 119);
  assert.equal(result.fossil.serverEnabled, false);
  assert.equal(result.fossil.rankStats[0].armor, 3.2);
  assert.equal(result.fossil.rankStats[0].reloadMs, 10000);
  assert.equal(result.fossil.rankStats[7].reloadMs, null);
  assert.equal(result.fossil.dropsFrom[0].chance, null);
  assert.equal(result.newNativeUiKeys.includes('UI/Dummy/BaseArmor'), true);
  assert.equal(result.wireCompatible, false);
  assert.equal(result.canActivate, false);
});

test('legacy and unknown byte input never pass the candidate artifact hash gate', (t) => {
  const folder = mkdtempSync(path.join(tmpdir(), 'florr-client-candidate-'));
  t.after(() => rmSync(folder, { recursive: true, force: true }));
  writeFileSync(path.join(folder, 'client.js'), 'not the exact build');
  assert.throws(() => inspectCandidate({ snapshot: folder }), /candidate client\.js SHA-256 mismatch/i);
});

test('validation rejects fabricated rarity drops, unknown values and duplicate UI evidence', () => {
  const source = inspectCandidate().evidence;
  for (const bad of [
    (e) => { e.fossil.rankStats[1].rarityIndex = 0; },
    (e) => { e.fossil.rankStats[1].reloadMs = -1000; },
    (e) => { e.fossil.dropsFrom[0].chance = 1; },
    (e) => { e.newNativeUiKeys.push(e.newNativeUiKeys[0]); },
    (e) => { e.hashes['client.wasm'] = 'not-a-hash'; },
  ]) {
    const mutated = structuredClone(source);
    bad(mutated);
    assert.throws(() => validateEvidence(mutated));
  }
});

test('the explicit activation gate fails even when evidence is internally consistent', () => {
  const process = spawnSync(globalThis.process.execPath, ['tools/client/candidate-preflight.mjs', '--require-ready'], { encoding: 'utf8' });
  assert.equal(process.status, 2, process.stderr);
  assert.equal(JSON.parse(process.stdout).canActivate, false);
  assert.match(process.stderr, /not compatible|not ready/i);
});

test('WASM inspection compiles declarations but does not execute an instance', () => {
  const empty = Buffer.from('0061736d01000000', 'hex');
  assert.deepEqual(summarizeWasmAbi(empty), { imports: [], exports: [] });
  assert.throws(() => summarizeWasmAbi(Buffer.from('not wasm')), WebAssembly.CompileError);
});
