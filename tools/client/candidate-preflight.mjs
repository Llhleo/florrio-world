// Reports candidate evidence but never writes a manifest, activates a client,
// enables new inventory IDs, or opens a network connection.
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { buildHash as activeBuild } from './protocol.mjs';

export { activeBuild };
const expected = 'cf6185d2dc13ee53eb001bc77cf608c2106c6e61';
const candidateFile = new URL('../../data/candidates/cf6185d2.json', import.meta.url);
const readJson = (file) => JSON.parse(readFileSync(file, 'utf8'));
const artifacts = ['client.js', 'client.wasm'];
const activeWasm = new URL('../../reference/2026-12-04/client.wasm', import.meta.url);
const hash = (bytes) => createHash('sha256').update(bytes).digest('hex');
const nonnegative = (value) => typeof value === 'number' && Number.isFinite(value) && value >= 0;

export function validateEvidence(e) {
  if (e?.schema !== 'world.client-candidate/1' || e.build !== expected ||
      typeof e.comparedTo !== 'string' || !/^[a-f0-9]{40}$/.test(e.comparedTo) ||
      e.evidenceKind !== 'official-client-catalog-extract' ||
      artifacts.some((a) => typeof e.hashes?.[a] !== 'string' || !/^[a-f0-9]{64}$/.test(e.hashes[a]))) {
    throw new Error('Invalid candidate identity or artifact SHA-256');
  }
  const f = e.fossil;
  if (f?.id !== 119 || f.sid !== 'fossil' || f.bodyType !== 'normal' || f.damageType !== 'normal' ||
      !Array.isArray(f.rankStats) || f.rankStats.length !== 9 ||
      !Array.from(f.rankStats).every((r, i) => r?.rarityIndex === i &&
        ['health', 'armor', 'damage'].every((stat) => nonnegative(r[stat])) &&
        (i === 0 ? r.reloadMs === 10000 : r.reloadMs === null))) {
    throw new Error('Invalid Fossil ID, rarity evidence, or cooldown');
  }
  if (!Array.isArray(f.dropsFrom) || f.dropsFrom.length !== 1 ||
      f.dropsFrom[0]?.id !== 79 || f.dropsFrom[0].sid !== 'tomb' ||
      f.dropsFrom[0].chance !== null || f.dropsFrom[0].clientBaseChanceField !== 1) {
    throw new Error('Unknown server drop chance must remain null');
  }
  if (!Array.isArray(e.newNativeUiKeys) || !e.newNativeUiKeys.length ||
      e.newNativeUiKeys.some((key) => typeof key !== 'string' || !/^UI\/(?:[A-Za-z0-9]+\/)*[A-Za-z0-9]+$/.test(key)) ||
      new Set(e.newNativeUiKeys).size !== e.newNativeUiKeys.length) {
    throw new Error('Invalid or duplicated native interface key');
  }
  return e;
}

export function summarizeWasmAbi(bytes) {
  // Compile the binary for declaration introspection; never instantiate it.
  const module = new WebAssembly.Module(bytes);
  return { imports: WebAssembly.Module.imports(module), exports: WebAssembly.Module.exports(module) };
}

function compareWasmAbi(beforeBytes, afterBytes) {
  const before = summarizeWasmAbi(beforeBytes);
  const after = summarizeWasmAbi(afterBytes);
  const identity = (entry) => JSON.stringify([entry.kind, entry.module ?? '', entry.name]);
  function summarize(beforeEntries, afterEntries) {
    const prior = new Set(beforeEntries.map(identity));
    const next = new Set(afterEntries.map(identity));
    return { activeCount: beforeEntries.length, candidateCount: afterEntries.length,
      added: afterEntries.filter((entry) => !prior.has(identity(entry))),
      removed: beforeEntries.filter((entry) => !next.has(identity(entry))) };
  }
  return { imports: summarize(before.imports, after.imports), exports: summarize(before.exports, after.exports) };
}

export function inspectCandidate({ snapshot } = {}) {
  const evidence = validateEvidence(readJson(candidateFile));
  let wasmAbi = null;
  const verifiedArtifacts = snapshot
    ? artifacts.map((file) => {
        const bytes = readFileSync(path.join(snapshot, file));
        if (hash(bytes) !== evidence.hashes[file]) throw new Error(`Candidate ${file} SHA-256 mismatch`);
        if (file === 'client.wasm') wasmAbi = compareWasmAbi(readFileSync(activeWasm), bytes);
        return { file, sha256: evidence.hashes[file], bytes: bytes.length };
      })
    : [];
  return {
    activeBuild,
    candidateBuild: evidence.build,
    comparedTo: evidence.comparedTo,
    artifactsVerified: verifiedArtifacts.length === artifacts.length,
    verifiedArtifacts,
    wasmAbi,
    wireCompatible: false,
    canActivate: false,
    activationBlockers: [
      'The current gateway remains a single-guest loopback proof; independent public HTTPS, production authentication and full account persistence are not verified',
      'Full native browser traversal, combat, death/respawn, and reconnect are not verified end to end on every planned map',
      'The candidate uses the native tooltip matchup table and diagram-derived petal contacts locally; official damage settlement, collision scale and other contact paths remain unverified',
      'Fossil ID 119 passes isolated pickup/equipment protocol conformance; natural acquisition, live equip effects, and saved loadout are not verified',
      'Two-section admission controls pass local isolation tests; public operator authentication and a separate management origin are not configured',
    ],
    fossil: { ...evidence.fossil, serverEnabled: false },
    newNativeUiKeys: evidence.newNativeUiKeys,
    evidence,
  };
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  try {
    let snapshot;
    let requireReady = false;
    const args = process.argv.slice(2);
    for (let i = 0; i < args.length; i++) {
      if (args[i] === '--snapshot' && args[i+1] && !args[i+1].startsWith('--') && !snapshot) snapshot = args[++i];
      else if (args[i] === '--require-ready' && !requireReady) requireReady = true;
      else throw new Error('Usage: node tools/client/candidate-preflight.mjs [--snapshot DIR] [--require-ready]');
    }
    const result = inspectCandidate({ snapshot });
    console.log(JSON.stringify(result, null, 2));
    if (requireReady && !result.canActivate) {
      console.error('Candidate is not ready for activation; see activationBlockers.');
      process.exitCode = 2;
    }
  } catch (error) {
    console.error(error.message);
    process.exitCode = 1;
  }
}
