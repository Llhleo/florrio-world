// Candidate only. Do not write this generated copy into data/catalog. Its
// public-client measurements are not evidence of live server settlement.
import { createHash } from 'node:crypto';
import { applyVerifiedDisplayDeltas } from './catalog-balance.mjs';

const baseSha256 = '8ec9c94173d5b7cfbc84f2c8a3f6a875b71c931a74c8f7f3634dba7e8db6c2ad';
const evidenceSha256 = 'abcdad4e4687a4fdb71806a2219620c2560aa8eab609fedd18061bd7fd4abeb3';
const digest = bytes => createHash('sha256').update(bytes).digest('hex');

export function buildCandidateCatalog(baseBytes, evidenceBytes) {
  if (digest(baseBytes) !== baseSha256 || digest(evidenceBytes) !== evidenceSha256)
    throw Error('Unrecognized candidate catalog source identity');
  const base = JSON.parse(baseBytes), evidence = JSON.parse(evidenceBytes);
  if (base.clientBuild !== evidence.legacyBuild ||
      evidence.officialBuild !== 'cf6185d2dc13ee53eb001bc77cf608c2106c6e61' ||
      evidence.deltas.length !== 125)
    throw Error('Unexpected cf6185d2 catalog evidence');
  const local = applyVerifiedDisplayDeltas(base, evidence.deltas);
  // Retain clientBuild to identify the original 118-entry schema and all
  // unchanged fields. Only this precisely delimited overlay is newer.
  local.version = 'cf6185d2-local-petal-overlay/1';
  local.candidateDisplayEvidence = {
    baseSha256, evidenceSha256, sourceBuild: evidence.officialBuild,
    changes: evidence.deltas.length, isServerParityProof: false,
  };
  return Buffer.from(JSON.stringify(local));
}
