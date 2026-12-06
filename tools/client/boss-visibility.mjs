import { createHash } from 'node:crypto';

const originalHash = '0eac9565f03db5cb53bd4efb5eeef9625d5ce96ea39e13d19e122f1ab4d31d10';
const firstDefinedFunction = 362;
const bossHud = 2391;

function readU32(bytes, offset) {
  let value = 0;
  for (let shift = 0; shift < 35 && offset < bytes.length; shift += 7) {
    const byte = bytes[offset++];
    value += (byte & 127) * 2 ** shift;
    if (!(byte & 128)) return [value, offset];
  }
  throw new Error('Invalid WASM section length');
}

function leb(value, signed = false) {
  const bytes = [];
  do {
    const byte = value & 127;
    value >>= 7;
    if ((value === 0 && (!signed || !(byte & 64))) || (signed && value === -1 && (byte & 64))) {
      bytes.push(byte);
      return Buffer.from(bytes);
    }
    bytes.push(byte | 128);
  } while (true);
}

const join = (...parts) => Buffer.concat(parts.map(part => Buffer.isBuffer(part) ? part : Buffer.from(part)));
const wrapped = (bytes) => join(leb(bytes.length), bytes);
const get = (local) => join([0x20], leb(local));
const set = (local) => join([0x21], leb(local));
const load = (opcode, align, offset) => join([opcode, align], leb(offset));
const word = (offset) => load(0x28, 2, offset);
const byte = (offset) => load(0x2d, 0, offset);
const float = (offset) => load(0x2a, 2, offset);
const double = (offset) => load(0x2b, 3, offset);
const int = (value) => join([0x41], leb(value, true));
function real(value) {
  const output = Buffer.alloc(5);
  output[0] = 0x43;
  output.writeFloatLE(value, 1);
  return output;
}

// Original f2391 receives the renderer owner through the same context
// argument used below. The camera is the native interpolated centre and zoom.
// Super+ candidates use a circle intersecting the actual canvas rectangle.
function viewportPredicate() {
  const entity = 0, context = 1, renderer = 2, transform = 3, radius = 4;
  const width = 5, height = 6, scale = 7, gapX = 8, gapY = 9, radiusPixels = 10;
  const earlyFalse = join([0x45, 0x04, 0x40], int(0), [0x0f, 0x0b]);
  const screenGap = (raw, cached, camera, extent, dest) => join(
    get(transform), byte(352), [0x04, 0x7d], // if cached world transform, result f32
    get(transform), double(cached), [0xb6, 0x05],
    get(transform), float(raw), [0x0b],
    get(renderer), float(camera), [0x93, 0x8b], // subtract centre, absolute
    get(scale), [0x94],
    get(extent), real(0.5), [0x94, 0x93], real(0), [0x97], set(dest),
  );
  return join(
    [2, 3, 0x7f, 6, 0x7d], // three i32 pointer locals, six f32 locals
    get(context), word(0), word(1388), int(28296), [0x6a], set(renderer),
    get(entity), word(84), set(transform), get(transform), earlyFalse,
    get(entity), word(64), set(radius), get(radius), earlyFalse,
    get(renderer), word(20), [0xb3], set(width),
    get(renderer), word(24), [0xb3], set(height),
    get(width), real(1920), [0x95], get(height), real(1080), [0x95, 0x97],
    get(renderer), float(12), [0x94], set(scale),
    get(scale), real(0), [0x5e], earlyFalse,
    screenGap(12, 360, 4, width, gapX),
    screenGap(28, 368, 8, height, gapY),
    get(radius), float(16), get(scale), [0x94], set(radiusPixels),
    get(gapX), get(gapX), [0x94], get(gapY), get(gapY), [0x94, 0x92],
    get(radiusPixels), get(radiusPixels), [0x94, 0x5f, 0x0b], // squared gap <= radius squared
  );
}

function gateBossCandidates(body, predicateIndex) {
  const gates = [[1, 11], [2, 8]].map(([entity, health]) => {
    // Immediately after native health_flags bit 4 rejection. The first loop
    // handles standalone bosses and the second handles multipart boss families.
    const anchor = join(get(entity), word(72), [0x22, health], byte(14), int(4), [0x71, 0x0d, 0]);
    const at = body.indexOf(anchor);
    if (at < 0 || body.indexOf(anchor, at + 1) !== -1)
      throw new Error('Expected one native boss candidate gate');
    return { offset: at + anchor.length, code: join(
      get(entity), get(22), [0x10], leb(predicateIndex), [0x45, 0x0d, 0],
    ) };
  }).sort((a, b) => a.offset - b.offset);
  return join(body.subarray(0, gates[0].offset), gates[0].code,
    body.subarray(gates[0].offset, gates[1].offset), gates[1].code, body.subarray(gates[1].offset));
}

function replaceInstruction(body, before, after) {
  const offset = body.indexOf(before);
  if (offset < 0 || body.indexOf(before, offset + 1) !== -1)
    throw new Error('Expected one native World instruction sequence');
  return join(body.subarray(0, offset), after, body.subarray(offset + before.length));
}

function adaptGuestTitle(body) {
  const guestStarted = 5082001;
  // f674 selects the title screen. Start through the same native guest flag
  // and initializer as the old Play as Guest button, before its login picker.
  const oldLogin = join(int(-1), set(0), int(guestStarted), byte(0), int(1),
    [0x71, 0x45, 0x0d, 1]);
  const guestLogin = join(int(guestStarted), byte(0), [0x45, 0x04, 0x40],
    int(guestStarted), int(1), [0x3a, 0, 0, 0x10], leb(857), [0x0b]);
  body = replaceInstruction(body, oldLogin, guestLogin);
  // f674 waits for the profile, then prompts unnamed players at level 11.
  const levelGate = join(int(5160892), word(0));
  return replaceInstruction(body, join(levelGate, int(11), [0x49]),
    join(levelGate, int(1), [0x49]));
}

function gateRarePetalParticles(body, flagIndex) {
  // f1971 is the native petal effect loop. The early rarity rejection is
  // followed by the emitter timer (+28) and number of live particles (+32).
  const rarityGate = join(get(11), byte(13), [0x22, 8], int(8), [0x49, 0x0d, 0]);
  const suppress = join([0x23], leb(flagIndex), [0x04, 0x40],
    get(11), int(0), [0x3a, 0, 32, 0x0c, 1, 0x0b]);
  return replaceInstruction(body, rarityGate, join(rarityGate, suppress));
}

export function adaptWorldWasm(original, { guestEntry = false } = {}) {
  if (createHash('sha256').update(original).digest('hex') !== originalHash)
    throw new Error('Unsupported native World build');
  const chunks = [original.subarray(0, 8)];
  let predicateIndex, particleFlagIndex;
  for (let offset = 8; offset < original.length;) {
    const section = original[offset];
    const [size, start] = readU32(original, offset + 1);
    const end = start + size;
    if (section === 3) {
      const [count, data] = readU32(original, start);
      predicateIndex = firstDefinedFunction + count;
      // 4 is the existing (i32, i32) -> i32 function signature.
      chunks.push(join([section], wrapped(join(leb(count + 1), original.subarray(data, end), leb(4)))));
    } else if (section === 6) {
      const [count, data] = readU32(original, start);
      // The frozen module imports functions and no globals.
      particleFlagIndex = count;
      chunks.push(join([section], wrapped(join(leb(count + 1), original.subarray(data, end),
        [0x7f, 1], int(0), [0x0b]))));
    } else if (section === 7) {
      const [count, data] = readU32(original, start);
      if (particleFlagIndex === undefined) throw new Error('Missing native WASM global section');
      const name = Buffer.from('world_hide_rare_petal_particles');
      chunks.push(join([section], wrapped(join(leb(count + 1), original.subarray(data, end),
        wrapped(name), [3], leb(particleFlagIndex)))));
    } else if (section === 10) {
      const [count, data] = readU32(original, start);
      if (firstDefinedFunction + count !== predicateIndex)
        throw new Error('Native WASM function and code sections disagree');
      const edits = new Map([[bossHud, (body) => gateBossCandidates(body, predicateIndex)]]);
      edits.set(1971, (body) => gateRarePetalParticles(body, particleFlagIndex));
      if (guestEntry) {
        edits.set(674, adaptGuestTitle);
        // Original Apple and Discord navigation callbacks, including the
        // account-link UI. A void function with no locals returns immediately.
        edits.set(3248, () => Buffer.from([0, 0x0b]));
        edits.set(3256, () => Buffer.from([0, 0x0b]));
      }
      const bodies = [leb(count + 1)];
      let at = data, copied = data;
      for (let index = firstDefinedFunction; index < predicateIndex; ++index) {
        const [length, begin] = readU32(original, at);
        const edit = edits.get(index);
        if (edit) {
          bodies.push(original.subarray(copied, at), wrapped(edit(original.subarray(begin, begin + length))));
          copied = begin + length;
        }
        at = begin + length;
      }
      bodies.push(original.subarray(copied, end), wrapped(viewportPredicate()));
      chunks.push(join([section], wrapped(join(...bodies))));
    } else {
      chunks.push(original.subarray(offset, end));
    }
    offset = end;
  }
  return Buffer.concat(chunks);
}
