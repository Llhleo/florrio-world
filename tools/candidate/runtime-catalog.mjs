// Candidate only. Do not write this generated copy into data/catalog. Its
// public-client measurements are not evidence of live server settlement.
import { createHash } from 'node:crypto';
import { applyVerifiedDisplayDeltas } from './catalog-balance.mjs';

const baseSha256 = '8ec9c94173d5b7cfbc84f2c8a3f6a875b71c931a74c8f7f3634dba7e8db6c2ad';
const evidenceSha256 = '04a3594537c35af48de3befd431a9946338d7cec6a84541fa01ada389fb7b814';
const digest = bytes => createHash('sha256').update(bytes).digest('hex');

export function buildCandidateCatalog(baseBytes, evidenceBytes) {
  if (digest(baseBytes) !== baseSha256 || digest(evidenceBytes) !== evidenceSha256)
    throw Error('Unrecognized candidate catalog source identity');
  const base = JSON.parse(baseBytes), evidence = JSON.parse(evidenceBytes);
  const dust = evidence.ecbdece7Dust;
  if (base.clientBuild !== evidence.legacyBuild ||
      evidence.officialBuild !== 'cf6185d2dc13ee53eb001bc77cf608c2106c6e61' ||
      evidence.deltas.length !== 125 ||
      dust.officialBuild !== 'ecbdece7e3bb3115707365a1ca941ac2111d620c' ||
      dust.officialWasmSha256 !== '2cc055c4c3ce885a810af595129909a4ad9bd1194ceef73f829b3ae53d79fb3e' ||
      dust.deltas.length !== 9 || !dust.deltas.every((row, rank) =>
        row.id === 111 && row.sid === 'dust' && row.rarity === rank && row.key === 'Damage'))
    throw Error('Unexpected cf6185d2 catalog evidence');
  const changes = [...evidence.deltas, ...dust.deltas];
  const local = applyVerifiedDisplayDeltas(base, changes);
  // Retain clientBuild to identify the original 118-entry schema and all
  // unchanged fields. Only this precisely delimited overlay is newer.
  local.version = 'cf6185d2-local-petal-overlay/2';
  local.candidateDisplayEvidence = {
    baseSha256, evidenceSha256, sourceBuild: evidence.officialBuild,
    dustSourceBuild: dust.officialBuild, changes: changes.length, isServerParityProof: false,
  };
  return Buffer.from(JSON.stringify(local));
}
