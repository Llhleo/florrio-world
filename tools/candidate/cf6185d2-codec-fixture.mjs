// Run just the candidate's transport functions against owned buffers in a JS
// WebAssembly engine. Imports trap, so the module cannot do I/O or start the game.
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';

const wasmSha256 = 'bdb01c53285ef8b3cf8b70556845f896b289772119faecc5dd513df77a838959';
const initial = [1243639170, 2282157121];
const operations = [
  ['encode_client', 4812, 5010, 4464, 0],
  ['decode_client', 4812, 5010, 4464, 1],
  ['decode_server', 3558, 3906, 5946, 1],
  ['encode_server', 3558, 3906, 5946, 0],
];
const payload = (opcode, length) =>
  Buffer.from(Array.from({ length }, (_, i) => i ? (i * 73 + length * 19) & 255 : opcode));

export function nativeCodecFixture(wasm) {
  if (createHash('sha256').update(wasm).digest('hex') !== wasmSha256)
    throw Error('Expected exact cf6185d2 WASM SHA-256');
  const module = new WebAssembly.Module(wasm);
  const imports = Object.create(null);
  for (const { module: scope, name, kind } of WebAssembly.Module.imports(module)) {
    if (kind !== 'function') throw Error('Unexpected non-function WASM import');
    (imports[scope] ??= Object.create(null))[name] = () => { throw Error('Unexpected external WASM call'); };
  }
  const { exports } = new WebAssembly.Instance(module, imports);
  const keyDigest = createHash('sha256').update(new Uint8Array(exports.Of.buffer, 4393872, 256)).digest('hex');
  if (keyDigest !== '160ed0c247c246bafd982300300b298d347758992e86521cdab1e0cce7ee83d1')
    throw Error('Unexpected cf6185d2 inner framing digest');
  const scratch = exports.Qf(4096 + 128);
  const frame = scratch, argument = scratch + 16, state = scratch + 24, key = scratch + 32;
  const data = scratch + 40;
  const bytes = new Uint8Array(exports.Of.buffer), words = new Uint32Array(exports.Of.buffer);
  const rows = [];
  try {
    for (const [op, header, schedule, body, inverse] of operations) {
      function sample(chain, input, before = initial) {
        words.set([data, input.length, state, inverse], frame / 4);
        words.set(before, state / 4);
        bytes.set(input, data);
        // f4636/f5211 and f2509 take [frame*,key*]; f4673/f5283 reverse it.
        words.set([frame, key], argument / 4);
        if (exports.Dg.get(header)(0, argument)) {
          words.set([key, frame], argument / 4);
          exports.Dg.get(schedule)(0, argument);
          words.set([frame, key], argument / 4);
          exports.Dg.get(body)(0, argument);
        }
        const after = [...words.slice(state / 4, state / 4 + 2)];
        rows.push([op, chain, input.toString('hex'),
          Buffer.from(bytes.slice(data, data + input.length)).toString('hex'), ...before, ...after].join('\t'));
        return after;
      }
      for (let code = 0; code < 100; ++code) sample('opcode', payload(code, 17));
      for (const length of [1, 2, 5, 6, 17, 257, 4096]) sample('length', payload(5, length));
      [48, 5, 3, 1, 64, 4, 66, 99, 0, 67, 2, 65, 5].reduce(
        (before, code, i) => sample('ordered', payload(code, i % 3 ? 19 : 1), before), initial);
    }
  } finally { exports.Rf(scratch); }
  return '# cf6185d2 WASM offline outer transport; tools/candidate/cf6185d2-codec-fixture.mjs\n' + rows.join('\n') + '\n';
}

if (process.argv[1] && pathToFileURL(process.argv[1]).href === import.meta.url) {
  if (process.argv.length !== 3) throw Error('Usage: node cf6185d2-codec-fixture.mjs /path/to/client.wasm');
  process.stdout.write(nativeCodecFixture(readFileSync(process.argv[2])));
}
