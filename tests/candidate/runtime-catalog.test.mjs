import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { buildCandidateCatalog } from '../../tools/candidate/runtime-catalog.mjs';

const base = readFileSync(new URL('../../data/catalog/catalog.json', import.meta.url));
const evidence = readFileSync(new URL('../../data/candidates/cf6185d2-display-deltas.json', import.meta.url));
const metadata = JSON.parse(evidence);

test('runtime catalog uses only pinned petal values and preserves unrelated data', () => {
  const old = JSON.parse(base);
  const staged = JSON.parse(buildCandidateCatalog(base, evidence));
  assert.equal(staged.clientBuild, old.clientBuild); // An overlay is not a full export.
  assert.equal(staged.candidateDisplayEvidence.sourceBuild, metadata.officialBuild);
  assert.equal(staged.candidateDisplayEvidence.isServerParityProof, false);
  assert.deepEqual(staged.mobs, old.mobs);
  assert.deepEqual(staged.localSimulation, old.localSimulation);
  const expected = structuredClone(old.petals);
  let damage = 0, reload = 0;
  for (const change of metadata.deltas) {
    const row = expected.find(v => v.id === change.id).rarities[change.rarity];
    const [after] = change.official;
    if (change.key === 'Damage') {
      row.raw.tooltip.find(v => v[0] === 'Petal/Attribute/Damage')[1] = after;
      row.derived.damage = row.derived.attributes.damage = row.derived.body.contact_damage = after;
      ++damage;
    } else {
      assert.equal(change.sid, 'shovel');
      row.raw.reloadTime = row.derived.reloadMs = after;
      ++reload;
    }
  }
  assert.deepEqual([damage, reload], [117, 8]);
  assert.deepEqual(staged.petals, expected);
});

test('the overlay rejects an altered source even if it still parses', () => {
  const variant = JSON.parse(evidence);
  variant.deltas[0].official[0] += 1;
  assert.throws(() => buildCandidateCatalog(base, Buffer.from(JSON.stringify(variant))), /identity/);
  assert.throws(() => buildCandidateCatalog(Buffer.concat([base, Buffer.from(' ')]), evidence), /identity/);
});

const executable = process.env.WORLD_CANDIDATE_MECHANICS_BINARY;
test('native authority consumes the 125 staged values and rejects missing or stale packages', {
  skip: !executable, timeout: 60000,
}, t => {
  const stage = mkdtempSync(path.join(tmpdir(), 'candidate-mechanics-'));
  t.after(() => rmSync(stage, { recursive: true, force: true }));
  const file = path.join(stage, 'candidate-catalog.json');
  const run = () => spawnSync(executable, ['--catalog', stage], { encoding: 'utf8', timeout: 15000 });
  const catalog = buildCandidateCatalog(base, evidence);
  writeFileSync(file, catalog, { mode: 0o600, flag: 'wx' });
  const actual = run();
  assert.equal(actual.status, 0, actual.stderr);
  assert.match(actual.stdout, /117 petal damage values, 8 Shovel reloads/);
  assert.match(actual.stdout, /9 candidate-only Fossil tiers materialized/);
  writeFileSync(file, base);
  const stale = run();
  assert.equal(stale.status, 1);
  assert.match(stale.stderr, /candidate catalog identity/);
  rmSync(file);
  assert.equal(run().status, 1);
});
