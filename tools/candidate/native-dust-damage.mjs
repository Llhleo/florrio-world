// Candidate-only, immutable official source asset stays on disk unmodified.
import { createHash } from 'node:crypto';
import { candidateIdentity } from './native-preview.mjs';

export function adaptCandidateDustDamage(wasm) {
  if (createHash('sha256').update(wasm).digest('hex') !== candidateIdentity.wasm)
    throw new Error('Candidate WASM SHA-256 mismatch');

  // In cf6185d2, Dust's pre-split damage is 13. The native calculator
  // divides by three and scales by rarity. Match only this instruction
  // and its surrounding bytes, never all occurrences of the number.
  const offset = 3236443;
  const context = Buffer.from('440000000000002a40a2b638023c', 'hex');
  if (!wasm.subarray(offset, offset + context.length).equals(context))
    throw new Error('Unexpected candidate Dust value');
  const updated = Buffer.from(wasm);
  updated.writeDoubleLE(16.25, offset + 1);
  if (!WebAssembly.validate(updated)) throw new Error('Invalid candidate WASM Dust adaptation');
  return updated;
}
