import test from 'node:test';
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { createHash } from 'node:crypto';
import * as protocol from '../tools/client/protocol.mjs';

import { runtimeLayout } from '../tools/client/runtime-layout.mjs';

const file = (name) => new URL(`../${name}`, import.meta.url);
test('C++ and browser protocol registries select the same build and wire IDs', async () => {
  const header = await readFile(file('server/wire/protocol.hpp'), 'utf8');
  const manifest = JSON.parse(await readFile(file('reference/client-manifest.json'), 'utf8'));
  assert.equal(protocol.buildHash, manifest.buildHash);
  assert.equal(header.match(/std::string_view build = "([^"]+)"/)[1], protocol.buildHash);
  for (const name of ['client_command', 'server_command', 'entity_field', 'entity_component',
    'entity_header', 'tags', 'profile', 'transport', 'codec']) {
    const body = header.match(new RegExp(`namespace ${name} \\{([\\s\\S]*?)\\n\\}`))[1];
    const entries = [...body.matchAll(/std::uint32_t (\w+) = (\d+)U;/g)]
      .map(([, key, value]) => [key, Number(value)]);
    assert.deepEqual(Object.fromEntries(entries), protocol[name], `${name} registry drift`);
  }
  for (const name of ['client_reserved', 'server_reserved', 'client_reserved_permutation_order',
    'server_reserved_permutation_order']) {
    const values = header.match(new RegExp(`${name}\\{([^}]+)\\}`))[1]
      .split(',').map(value => Number(value.trim()));
    assert.deepEqual(values, protocol[name], `${name} registry drift`);
  }
});
test('codec golden fixtures retain frozen-client identity and exact original samples', async () => {
  const [json, tsv, manifestBytes] = await Promise.all([
    readFile(file('docs/protocol/fixtures/codec-original.json')),
    readFile(file('docs/protocol/fixtures/codec-original.tsv'), 'utf8'),
    readFile(file('reference/client-manifest.json')),
  ]);
  const report = JSON.parse(json);
  const manifest = JSON.parse(manifestBytes);
  assert.equal(report.status, 'passed');
  assert.equal(report.buildHash, manifest.buildHash);
  assert.equal(report.manifestSha256, createHash('sha256').update(manifestBytes).digest('hex'));
  assert.equal(
    report.wasmSha256,
    manifest.files.find((f) => f.path.endsWith('/client.wasm')).sha256,
  );
  assert.equal(report.samples.length, 500);
  assert.equal(report.samples.filter((s) => s.acceptedByLocalPolicy).length, 476);
  const rows = report.samples.map((s) =>
    [
      s.operation,
      s.chain,
      Number(s.acceptedByLocalPolicy),
      s.inputHex || '-',
      s.outputHex || '-',
      ...s.before,
      ...s.after,
    ].join('\t'),
  );
  assert.deepEqual(
    tsv.split('\n').filter((s) => s && !s.startsWith('#')),
    rows,
  );
});

test('367f7f58 orbit speed uses its own native field, storage and rendering layout', async () => {
  const audit = JSON.parse(await readFile(file('docs/protocol/orbit-speed-367f7f58.json')));
  const fields = JSON.parse(await readFile(file('docs/protocol/projection-fields.json')));
  const wasm = await readFile(file(audit.artifact));
  assert.equal(createHash('sha256').update(wasm).digest('hex'), audit.wasmSha256);
  assert.equal(audit.buildHash, protocol.buildHash);
  assert.equal(protocol.entity_field.orbit_speed, audit.decoder.field);
  assert.notEqual(protocol.entity_field.orbit_speed, protocol.entity_field.health_flags);
  assert.equal(fields.fields.find(f => f.name === 'orbit_speed')?.id, audit.decoder.field);
  assert.equal(runtimeLayout.player.orbitSpeed, audit.decoder.destinationOffset);
  assert.equal(runtimeLayout.globals.orbitDialSpeed, audit.consumer.speedAddress);
  assert.equal(runtimeLayout.globals.orbitDialPhase, audit.consumer.phaseAddress);
  assert.equal(audit.consumer.dotCount, 5);
});
