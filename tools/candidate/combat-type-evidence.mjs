/*
 * Verify the exact public client's tooltip coefficients offline.
 * No client assets, instrumented modules, account data or network calls are emitted.
 */
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';

const wasmHash = 'bdb01c53285ef8b3cf8b70556845f896b289772119faecc5dd513df77a838959';
const attackTypes = ['normal', 'poison', 'lightning', 'blunt', 'pierce', 'soft'];
const bodyTypes = ['normal', 'armored', 'tough', 'soft'];
const expected = [
  [1, 1, 1, 1],
  [1, .7, .7, 1.3],
  [1, 1, 1, 1.3],
  [1, 1.3, .7, 1],
  [1, 1, 1.3, .7],
  [1, .5, .7, 1.3],
].map(row => row.map(Math.fround));
const table = 4395536;
const tooltipFn = 2539;
const trace = 128;

function unsigned(bytes, offset, signed = false) {
  let value = 0;
  let shift = 0;
  for (; offset < bytes.length && shift < 35; shift += 7) {
    const byte = bytes[offset++];
    value += (byte & 0x7f) * (2 ** shift);
    if (byte < 0x80) {
      return [signed && (byte & 0x40) ? value - 2 ** (shift + 7) : value, offset];
    }
  }
  assert.fail('Truncated or invalid section integer');
}

function varuint(value) {
  let next = value;
  const result = [];
  do {
    const byte = next & 0x7f;
    next >>>= 7;
    result.push(byte | (next ? 0x80 : 0));
  } while (next);
  return Buffer.from(result);
}

function sections(bytes) {
  const result = new Map();
  for (let offset = 8; offset < bytes.length;) {
    const id = bytes[offset];
    const [size, start] = unsigned(bytes, offset + 1);
    assert.ok(start + size <= bytes.length && !result.has(id));
    offset = start + size;
    result.set(id, bytes.subarray(start, offset));
  }
  return result;
}

function staticMatrix(data) {
  const bytes = Buffer.alloc(96);
  const [count, start] = unsigned(data, 0);
  let offset = start;
  for (let segment = 0; segment < count; ++segment) {
    const [flags, expression] = unsigned(data, offset);
    assert.equal(flags, 0);
    assert.equal(data[expression], 0x41);
    const [address, end] = unsigned(data, expression + 1, true);
    assert.equal(data[end], 0x0b);
    const [size, payload] = unsigned(data, end + 1);
    assert.ok(payload + size <= data.length);
    assert.ok(address >= trace + 6 * 4, 'Trace scratch overlaps initialized client data');
    const left = Math.max(address, table);
    const right = Math.min(address + size, table + bytes.length);
    if (right > left) data.copy(bytes, left - table, payload + left - address, payload + right - address);
    offset = payload + size;
  }
  assert.equal(offset, data.length);
  return attackTypes.map((_, row) => bodyTypes.map((__, column) => bytes.readFloatLE((row * 4 + column) * 4)));
}

function instrument(bytes, parts) {
  const original = new WebAssembly.Module(bytes);
  const imports = WebAssembly.Module.imports(original);
  assert.ok(imports.every(item => item.kind === 'function' && item.module === 'a'));
  const exportSection = parts.get(7);
  const [exportCount, exportStart] = unsigned(exportSection, 0);
  const exportName = Buffer.from('trace_type_tooltip');
  parts.set(7, Buffer.concat([varuint(exportCount + 1), exportSection.subarray(exportStart),
    varuint(exportName.length), exportName, Buffer.of(0), varuint(tooltipFn)]));

  const code = parts.get(10);
  const [functionCount, start] = unsigned(code, 0);
  let position = start;
  const exportedDefinition = tooltipFn - imports.length;
  for (let index = 0; index < functionCount; ++index) {
    const [size, first] = unsigned(code, position);
    const last = first + size;
    if (index === exportedDefinition) {
      const body = code.subarray(first, last);
      // Each of the native table loads: i32.const BASE; i32.add;
      // f32.load align=4; local.tee $14. The original float stays on
      // the stack; the probe copies the same native value to scratch.
      const load = Buffer.concat([Buffer.of(0x41), varuint(table), Buffer.from('6a2a0200220e', 'hex')]);
      const observe = Buffer.from('41800120014102746a200e380200', 'hex');
      const n1 = body.indexOf(load), n2 = body.indexOf(load, n1 + load.length);
      assert.ok(n1 >= 0 && n2 > n1 && body.indexOf(load, n2 + load.length) === -1);
      assert.equal(body.subarray(n1 - 11, n1).toString('hex'), '200541047420014102746a');
      assert.equal(body.subarray(n2 - 11, n2).toString('hex'), '200141047420054102746a');
      const changed = Buffer.concat([body.subarray(0, n1 + load.length), observe,
        body.subarray(n1 + load.length, n2 + load.length), observe, body.subarray(n2 + load.length)]);
      parts.set(10, Buffer.concat([code.subarray(0, position), varuint(changed.length), changed, code.subarray(last)]));
      break;
    }
    position = last;
  }
  const patched = Buffer.concat([bytes.subarray(0, 8), ...[...parts].map(([id, data]) =>
    Buffer.concat([Buffer.of(id), varuint(data.length), data]))]);
  const runtime = new WebAssembly.Module(patched);
  assert.deepEqual(WebAssembly.Module.imports(runtime), imports);
  return new WebAssembly.Instance(runtime, { a: Object.fromEntries(imports.map(({ name }) =>
    [name, () => 0])) }).exports;
}

function nativeMatrix(bytes, parts) {
  const wasm = instrument(bytes, parts);
  wasm.Pf(); // Original wasm global constructors.
  const from = wasm.Qf(16), result = wasm.Qf(32);
  assert.ok(from > 0 && result > 0);
  function probe(attackMode, type, width) {
    let memory = wasm.Of.buffer;
    new Float32Array(memory, trace, 6).fill(NaN);
    new Uint8Array(memory, from, 16).set([1, attackMode, type]);
    new Uint8Array(memory, result, 32).fill(0);
    wasm.trace_type_tooltip(result, from);
    memory = wasm.Of.buffer;
    const values = Array.from(new Float32Array(memory, trace, 6));
    assert.ok(values.slice(width).every(Number.isNaN), 'Unexpected tooltip iteration width');
    return values.slice(0, width);
  }
  const rows = attackTypes.map((_, id) => probe(1, id, 4));
  const columns = bodyTypes.map((_, id) => probe(0, id, 6));
  assert.deepEqual(rows, expected);
  assert.deepEqual(attackTypes.map((_, row) => columns.map(col => col[row])), rows);
  // Wasm source enum labels independently resolved from tooltip localization
  // branches (indices 0 use the default "normal" label).
  const memory = new Uint8Array(wasm.Of.buffer);
  const readAscii = address => Buffer.from(memory.slice(address, memory.indexOf(0, address))).toString('ascii');
  // These strings are the suffix inputs to the retained native translation paths.
  const attackNames = [386852, 383085, 393200, 370443, 399139, 370989];
  const bodyNames = [386852, 401288, 389614, 370989];
  assert.deepEqual(attackNames.map(readAscii), attackTypes);
  assert.deepEqual(bodyNames.map(readAscii), bodyTypes);
  return rows;
}

const input = process.argv[2];
assert.ok(input && process.argv.length === 3, 'Usage: node tools/candidate/combat-type-evidence.mjs <cf6185d2/client.wasm>');
const bytes = readFileSync(input);
assert.equal(createHash('sha256').update(bytes).digest('hex'), wasmHash, 'Different official client snapshot');
const parts = sections(bytes);
const data = staticMatrix(parts.get(11));
assert.deepEqual(data, expected);
const rendered = nativeMatrix(bytes, parts);
assert.deepEqual(data, rendered);
console.log(JSON.stringify({ client: 'cf6185d2dc13ee53eb001bc77cf608c2106c6e61',
  wasmSha256: wasmHash, scope: 'original client tooltips; not a server damage formula',
  verification: ['static data initializers', 'native tooltip attack and defense loops'],
  attackTypes, bodyTypes, coefficients: rendered.map(row => row.map(x => Number(x.toFixed(2)))),
}, null, 2));
