import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';
import test from 'node:test';
import { adaptClient, bridgeIds } from '../tools/client/adapt.mjs';
import { adaptWorldWasm } from '../tools/client/boss-visibility.mjs';
import { discoveryResponse, routes } from '../tools/client/discovery.mjs';

const localSource = readFileSync(new URL('../web/local.js', import.meta.url), 'utf8');
function environment(origin = 'http://localhost:8490/', overrides = {}) {
  const storage = new Map([['florrio_tutorial', 'in-progress']]);
  const window = {
    location: { href: origin },
    localStorage: {
      getItem: key => storage.get(key),
      setItem: (key, value) => storage.set(key, value),
    },
    addEventListener() {},
    ...overrides,
  };
  const events = [];
  window.__worldObserve = (event) => events.push(event);
  vm.runInNewContext(localSource, { window, URL, performance, AbortSignal });
  return { window, events, storage };
}

test('local startup completes the tutorial before the frozen runtime loads', () => {
  assert.equal(environment().storage.get('florrio_tutorial'), 'complete');
});

test('the rare-particle preference controls only the exported native effect flag', () => {
  const { window, storage } = environment('https://localhost/?rare-particles=off');
  const flag = new WebAssembly.Global({ value: 'i32', mutable: true }, 0);
  window.Module = { asm: { world_hide_rare_petal_particles: flag } };
  window.__worldLocal.applyGraphics();
  assert.equal(flag.value, 1);
  storage.set('world_hide_rare_petal_particles', '0');
  window.__worldLocal.applyGraphics();
  assert.equal(flag.value, 0);
});

test('a running client picks up the latest TP cap and ignores invalid results', async () => {
  let value = 650;
  let refresh;
  let requests = 0;
  const flag = new WebAssembly.Global({ value: 'i32', mutable: true }, 0);
  const { window } = environment('http://localhost:8490/', {
    fetch: async (url, options) => {
      assert.equal(url, '/world/client-config');
      assert.equal(options.cache, 'no-store');
      ++requests;
      return { ok: true, json: async () => ({ talentLimit: value }) };
    },
    setInterval(callback) { refresh = callback; },
    Module: { asm: { world_talent_cap: flag } },
  });
  await window.__worldLocal.refreshTalentBudget();
  assert.equal(requests, 1, 'loading and explicit refresh share the same request');
  assert.equal(flag.value, 650);
  value = 45;
  refresh();
  await window.__worldLocal.refreshTalentBudget();
  assert.equal(flag.value, 45);
  value = -1;
  await window.__worldLocal.refreshTalentBudget();
  assert.equal(flag.value, 45);
});

test('a stale high TP response cannot update the next account', async () => {
  const grants = [];
  const boosted = 'a'.repeat(64);
  const ordinary = 'b'.repeat(64);
  const flag = new WebAssembly.Global({ value: 'i32', mutable: true }, 0);
  const { window, storage } = environment('http://localhost:8490/', {
    fetch: (_url, options) => new Promise(resolve => {
      grants.push({ authorization: options.headers?.Authorization,
        send: cap => resolve({ ok: true, json: async () => ({ talentLimit: cap }) }) });
    }),
    setInterval() {},
    Module: { asm: { world_talent_cap: flag } },
  });
  const anon = window.__worldLocal.refreshTalentBudget();
  assert.equal(grants[0].authorization, undefined);
  grants[0].send(399);
  await anon;
  storage.set('cp6_player_id', boosted);
  const old = window.__worldLocal.refreshTalentBudget();
  assert.equal(grants[1].authorization, 'Bearer ' + boosted);
  storage.set('cp6_player_id', ordinary);
  const active = window.__worldLocal.refreshTalentBudget();
  assert.equal(grants[2].authorization, 'Bearer ' + ordinary);
  grants[2].send(399);
  await active;
  grants[1].send(993);
  await old;
  assert.equal(flag.value, 399);
});

test('the original talent UI and buy gate share the server budget calculation', () => {
  const original = readFileSync(new URL('../reference/2026-12-04/client.wasm', import.meta.url));
  const module = new WebAssembly.Module(adaptWorldWasm(original, { testTalentBudget: true }));
  const imports = {};
  for (const { module: ns, name } of WebAssembly.Module.imports(module)) {
    (imports[ns] ??= {})[name] = () => 0;
  }
  const runtime = new WebAssembly.Instance(module, imports).exports;
  const memory = new DataView(runtime.Nf.buffer);
  const output = memory.byteLength - 16;
  // f895's load guards and active-account flag, with an otherwise empty profile.
  for (const flag of [5161056, 5161057, 5161048, 5536020]) memory.setUint8(flag, 1);
  function remaining(level, cap) {
    memory.setUint32(5160892, level, true);
    runtime.world_talent_cap.value = cap;
    runtime.test_talent_remaining(output);
    return memory.getUint32(output, true);
  }
  assert.equal(remaining(200, 0), 399); // native fallback prior to config load
  assert.equal(remaining(200, 650), 650);
  assert.equal(remaining(200, 45), 45);
  assert.equal(remaining(100, 650), 199);
  assert.equal(remaining(100, 45), 45);
  assert.equal(remaining(1, 399), 0);
  memory.setUint8(5154088, 128); // allocated talent 7
  memory.setUint32(5529764 + 7 * 56, 5, true);
  assert.equal(remaining(200, 650), 645);
  assert.equal(remaining(200, 993), 988);
  assert.equal(remaining(1, 45), 0); // no underflow when point cap is lowered
});

test('only the frozen JS can produce an auditable network adaptation', () => {
  const { source, audit } = adaptClient();
  assert.equal(audit.changes.length, 2);
  assert.match(source, /new URL\(a\)\)\.hostname!=\(new URL\(b.url\)\)\.hostname/);
  const original = readFileSync(new URL('../reference/2026-12-04/client.js', import.meta.url));
  original[0] ^= 1;
  assert.throws(() => adaptClient({ source: original }), /Unsupported client build/);
});

test('discovery rewrites retain region/version input and never proxy unrelated APIs', () => {
  const { window, events } = environment();
  const adapter = window.__worldLocal;
  assert.equal(
    adapter.http('https://api.n.m28.io/endpoint/florrio-map-0-green/findEach/'),
    'http://localhost:8490/world/discovery/endpoint/florrio-map-0-green/findEach/',
  );
  assert.equal(
    adapter.http('https://api.n.m28.io/server/world-map-0'),
    'http://localhost:8490/world/discovery/server/world-map-0',
  );
  assert.equal(
    adapter.http('https://api.n.m28.io/endpoint/latency/findEach/'),
    'http://localhost:8490/world/discovery/endpoint/latency/findEach/',
  );
  for (const url of [
    'https://api.n.m28.io/endpoint/florrio-map-0-blue/findEach/',
    'https://api.n.m28.io/account/token',
    'https://example.org/endpoint/florrio-map-0-green/findEach/',
  ]) {
    assert.equal(adapter.http(url), url);
  }
  assert.equal(events.length, 6);
});

test('HTTP IP transport and region probes reach the same configured local service', () => {
  const { window } = environment();
  for (const url of [
    'ws://127.0.0.1:443',
    'ws://world-map-0.s.m28n.net',
    'wss://world-map-0.s.m28n.net:443/',
  ]) {
    assert.equal(window.__worldLocal.socket(url), 'ws://localhost:8490/world/socket/world-map-0');
  }
  assert.equal(
    environment('https://localhost:8443/').window.__worldLocal.socket(
      'wss://world-map-0.s.m28n.net/',
    ),
    'wss://localhost:8443/world/socket/world-map-0',
  );
  for (const url of [
    'ws://198.51.100.1:443/',
    'wss://example.org/',
    'wss://world-map-0.s.m28n.net/private',
    'wss://world-map-0.s.m28n.net/?token=unknown',
  ]) {
    assert.throws(() => window.__worldLocal.socket(url), /Unsupported World socket URL/);
  }
});

test('public HTTP and HTTPS origins use their own discovery and game sockets', () => {
  for (const scheme of ['http', 'https']) {
    const origin = `${scheme}://198.51.100.15`;
    const socketScheme = scheme === 'https' ? 'wss' : 'ws';
    const { window } = environment(`${origin}/`);
    assert.equal(window.__worldLocal.http('https://api.n.m28.io/server/world-map-0'),
                 `${origin}/world/discovery/server/world-map-0`);
    assert.equal(window.__worldLocal.socket('wss://world-map-0.s.m28n.net'),
                 `${socketScheme}://198.51.100.15/world/socket/world-map-0`);
  }
});

test('the actual adapted socket bridge retains hostname validation and message queue semantics', () => {
  const { window } = environment();
  const original = adaptClient().source;
  const begin = original.indexOf(`${bridgeIds.websocketConstruct}:`);
  const end = original.indexOf(`,${bridgeIds.websocketClose}:`, begin);
  const bridge = original.slice(begin, end);
  const buffers = new Uint8Array(64);
  const sockets = [];
  let signals = 0;
  class Socket {
    constructor(url) {
      this.url = url;
      sockets.push(this);
    }
  }
  const document = {
    getElementById() {
      throw new Error('Original hostname guard fired');
    },
  };
  const context = {
    window,
    URL,
    WebSocket: Socket,
    document,
    na: [],
    x: (v) => v,
    aa: () => 8,
    W: buffers,
    Sa: () => signals++,
  };
  const methods = vm.runInNewContext('({' + bridge + '})', context);
  assert.equal(methods[bridgeIds.websocketConstruct]('ws://127.0.0.1:443'), 0);
  const socket = sockets[0];
  assert.equal(socket.url, 'ws://localhost:8490/world/socket/world-map-0');
  assert.equal(socket.binaryType, 'arraybuffer');
  socket.onopen();
  const input = new Uint8Array([1, 128, 255]);
  socket.onmessage({ data: input.buffer });
  input.fill(0);
  assert.deepEqual([...buffers.subarray(8, 11)], [1, 128, 255]);
  assert.deepEqual(
    Array.from(socket.yh, (row) => Array.from(row)),
    [
      [2, 0, 0],
      [1, 8, 3],
    ],
  );
  assert.equal(signals, 2);
});

test('local routes preserve comma groups and fail closed for unimplemented worlds and invitations', () => {
  assert.deepEqual(routes[0].dungeons, ['training_grounds', 'garden', 'crystal_room']);
  assert.equal(routes[0].sourceTags.dungeon, 'training_grounds,garden,crystal_room');
  const map0 = discoveryResponse('/world/discovery/endpoint/florrio-map-0-green/findEach/');
  assert.deepEqual(Object.keys(map0.body.servers), [
    'vultr-miami',
    'vultr-frankfurt',
    'vultr-tokyo',
  ]);
  assert.equal(new Set(Object.values(map0.body.servers).map((server) => server.id)).size, 1);
  assert.deepEqual(
    discoveryResponse('/world/discovery/endpoint/florrio-map-1-green/findEach/').body,
    { servers: {} },
  );
  assert.equal(discoveryResponse('/world/discovery/server/unknown').status, 404);
  assert.equal(
    discoveryResponse('/world/discovery/endpoint/latency/findEach/').body.servers['vultr-tokyo'].id,
    'world-latency',
  );
  assert.equal(discoveryResponse('/world/discovery/endpoint/florrio-map-0-blue/findEach/'), null);
});
