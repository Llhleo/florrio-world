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
  assert.equal(staged.candidateDisplayEvidence.dustSourceBuild, metadata.ecbdece7Dust.officialBuild);
  assert.equal(staged.candidateDisplayEvidence.changes, 134);
  assert.equal(staged.candidateDisplayEvidence.isServerParityProof, false);
  assert.deepEqual(staged.mobs, old.mobs);
  assert.deepEqual(staged.localSimulation, old.localSimulation);
  const expected = structuredClone(old.petals);
  let damage = 0, reload = 0;
  for (const change of [...metadata.deltas, ...metadata.ecbdece7Dust.deltas]) {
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
  assert.deepEqual([damage, reload], [126, 8]);
  assert.deepEqual(staged.petals, expected);
});

test('candidate Dust contact damage matches the newer official native display for all nine ranks', () => {
  const expected = [5.416666507720947,16.25,48.75,146.25,438.75,1316.25,3948.75,11846.25,35538.75];
  const old = JSON.parse(base).petals.find(row => row.sid === 'dust');
  const dust = JSON.parse(buildCandidateCatalog(base, evidence)).petals.find(row => row.sid === 'dust');
  assert.equal(dust.rarities.filter(row => row?.status === 'exported').length, 9);
  for (const [index, damage] of expected.entries()) {
    const prior = structuredClone(old.rarities[index]);
    const display = prior.raw.tooltip.find(([key]) => key === 'Petal/Attribute/Damage');
    display[1] = damage;
    prior.derived.damage = prior.derived.attributes.damage = prior.derived.body.contact_damage = damage;
    assert.deepEqual(dust.rarities[index], prior);
  }
});

test('the overlay rejects an altered source even if it still parses', () => {
  const variant = JSON.parse(evidence);
  variant.deltas[0].official[0] += 1;
  assert.throws(() => buildCandidateCatalog(base, Buffer.from(JSON.stringify(variant))), /identity/);
  assert.throws(() => buildCandidateCatalog(Buffer.concat([base, Buffer.from(' ')]), evidence), /identity/);
});

const executable = process.env.WORLD_CANDIDATE_MECHANICS_BINARY;
test('native authority consumes the 134 staged values and rejects missing or stale packages', {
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
  assert.match(actual.stdout, /126 petal damage values, 8 Shovel reloads/);
  assert.match(actual.stdout, /9 candidate-only Fossil tiers materialized/);
  writeFileSync(file, base);
  const stale = run();
  assert.equal(stale.status, 1);
  assert.match(stale.stderr, /candidate catalog identity/);
  rmSync(file);
  assert.equal(run().status, 1);
});
