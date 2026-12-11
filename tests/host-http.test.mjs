import assert from 'node:assert/strict';
import test from 'node:test';
import net from 'node:net';
import http from 'node:http';
import path from 'node:path';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { createHash } from 'node:crypto';
import { startWorldHost } from '../tools/client/serve.mjs';
import { root } from '../tools/client/verify.mjs';

function maskedFrame(opcode, bytes = Buffer.alloc(0)) {
  assert.ok(bytes.length < 126);
  const key = Buffer.from([0x41, 0x23, 0x85, 0x67]);
  const body = Buffer.from(bytes);
  for (let i = 0; i < body.length; ++i) body[i] ^= key[i & 3];
  return Buffer.concat([Buffer.from([0x80 | opcode, 0x80 | bytes.length]), key, body]);
}

function rawSocket(
  url,
  { origin = new URL(url).origin, route = '/world/socket/world-latency', early } = {},
) {
  const parsed = new URL(url);
  const socket = net.connect(Number(parsed.port), '127.0.0.1');
  const packets = [];
  let pending = Buffer.alloc(0),
    upgraded = false,
    waiter;
  function emit(packet) {
    packets.push(packet);
    waiter?.();
  }
  socket.on('error', (error) => emit({ error }));
  socket.on('close', () => emit({ ended: true }));
  socket.on('data', (chunk) => {
    pending = Buffer.concat([pending, chunk]);
    if (!upgraded) {
      const boundary = pending.indexOf('\r\n\r\n');
      if (boundary < 0) return;
      const header = pending.subarray(0, boundary).toString();
      pending = pending.subarray(boundary + 4);
      const status = Number(/^HTTP\/1.1 (\d+)/.exec(header)?.[1]);
      emit({ status, header });
      if (status !== 101) return;
      upgraded = true;
    }
    while (pending.length >= 2) {
      const opcode = pending[0] & 15;
      let size = pending[1] & 127,
        offset = 2;
      if (size === 126) {
        if (pending.length < 4) return;
        size = pending.readUInt16BE(2);
        offset = 4;
      }
      assert.notEqual(size, 127, 'Unexpected huge server frame');
      assert.equal(pending[1] & 128, 0, 'Server frames must be unmasked');
      if (pending.length < offset + size) return;
      const bytes = Buffer.from(pending.subarray(offset, offset + size));
      pending = pending.subarray(offset + size);
      emit({ opcode, bytes });
    }
  });
  socket.once('connect', () => {
    const request = Buffer.from(
      `GET ${route} HTTP/1.1\r\nHost: ${parsed.host}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\nOrigin: ${origin}\r\n\r\n`,
    );
    socket.write(early ? Buffer.concat([request, early]) : request);
  });
  return {
    socket,
    send(opcode, bytes) {
      socket.write(maskedFrame(opcode, bytes));
    },
    async next() {
      if (packets.length) return packets.shift();
      await new Promise((resolve, reject) => {
        const timeout = setTimeout(() => {
          waiter = undefined;
          reject(new Error('Socket fixture timed out'));
        }, 3000);
        waiter = () => {
          clearTimeout(timeout);
          waiter = undefined;
          resolve();
        };
      });
      const packet = packets.shift();
      if (packet.error) throw packet.error;
      return packet;
    },
    close() {
      socket.destroy();
    },
  };
}

test('World resource host and native socket boundaries', { timeout: 30000 }, async (t) => {
  const directory = await mkdtemp(path.join(tmpdir(), 'world-host-test-'));
  const hosts = [];
  try {
    await t.test('static resources use original identities and correct MIME', async () => {
      const host = await startWorldHost({ staticOnly: true });
      hosts.push(host);
      const html = await fetch(host.url);
      assert.equal(html.status, 200);
      assert.match(html.headers.get('content-security-policy'), /connect-src 'self'/);
      assert.ok(!(await html.text()).includes('<script src="/local.js">'));
      const original = host.manifest.files.find((file) => file.serveAt === '/client.js');
      const js = await fetch(host.url + 'client.js');
      assert.equal(
        createHash('sha256')
          .update(Buffer.from(await js.arrayBuffer()))
          .digest('hex'),
        original.sha256,
      );
      const wasm = await fetch(host.url + 'client.wasm', { method: 'HEAD' });
      assert.equal(wasm.headers.get('content-type'), 'application/wasm');
      const wasmFile = host.manifest.files.find(file => file.serveAt === '/client.wasm');
      const etag = `"${wasmFile.sha256}"`;
      assert.equal(wasm.headers.get('etag'), etag);
      assert.equal(wasm.headers.get('cache-control'), 'public, max-age=0, must-revalidate');
      assert.equal(wasm.headers.get('content-length'), String(wasmFile.bytes));
      assert.equal((await wasm.arrayBuffer()).byteLength, 0);
      for (const method of ['GET', 'HEAD']) {
        for (const validator of [etag, `W/${etag}`, `"old", W/${etag}`, '*']) {
          const cached = await fetch(host.url + 'client.wasm', {
            method, headers: { 'If-None-Match': validator },
          });
          assert.equal(cached.status, 304);
          assert.equal(cached.headers.get('etag'), etag);
          assert.equal(cached.headers.get('cache-control'), wasm.headers.get('cache-control'));
          assert.equal((await cached.arrayBuffer()).byteLength, 0);
        }
      }
      const fresh = await fetch(host.url + 'client.wasm', { headers: { 'If-None-Match': '"old"' } });
      assert.equal(fresh.status, 200);
      assert.equal(createHash('sha256').update(Buffer.from(await fresh.arrayBuffer())).digest('hex'), wasmFile.sha256);
      const script = await fetch(host.url + 'client.js', { method: 'HEAD', headers: { 'If-None-Match': '*' } });
      assert.equal(script.status, 200);
      assert.equal(script.headers.get('cache-control'), 'no-store');
      assert.equal((await fetch(host.url + 'unknown')).status, 404);
      assert.equal((await fetch(host.url, { method: 'POST' })).status, 405);
      const socket = rawSocket(host.url);
      try {
        assert.equal((await socket.next()).status, 503);
      } finally {
        socket.close();
      }
      await Promise.all([host.close(), host.close()]);
    });
    const host = await startWorldHost({ database: path.join(directory, 'production.sqlite') });
    hosts.push(host);
    await t.test('production WASM compresses and revalidates by variant', async () => {
      const url = new URL('client.wasm', host.url);
      const plain = await fetch(url, { method: 'HEAD', headers: { 'Accept-Encoding': 'gzip;q=0' } });
      const compressed = await fetch(url, { headers: { 'Accept-Encoding': 'gzip' } });
      assert.equal(compressed.headers.get('content-encoding'), 'gzip');
      assert.equal(compressed.headers.get('vary'), 'Accept-Encoding');
      assert.ok(Number(compressed.headers.get('content-length')) < Number(plain.headers.get('content-length')));
      assert.equal(createHash('sha256').update(Buffer.from(await compressed.arrayBuffer())).digest('hex'),
        host.adaptation.wasm.servedSha256);
      const cached = await fetch(url, { headers: {
        'Accept-Encoding': 'gzip', 'If-None-Match': compressed.headers.get('etag'),
      } });
      assert.equal(cached.status, 304);
      const adaptedTag = plain.headers.get('etag');
      const gzipTag = compressed.headers.get('etag');
      const rawTag = `"${host.manifest.files.find(f => f.serveAt === '/client.wasm').sha256}"`;
      assert.equal(adaptedTag, `"${host.adaptation.wasm.servedSha256}"`);
      assert.notEqual(adaptedTag, rawTag);
      assert.notEqual(gzipTag, adaptedTag);
      for (const [encoding, tag, other] of [['gzip', gzipTag, adaptedTag], ['identity', adaptedTag, gzipTag]]) {
        for (const method of ['GET', 'HEAD']) {
          const hit = await fetch(url, { method, headers: {
            'Accept-Encoding': encoding, 'If-None-Match': `"old", W/${tag}`,
          } });
          assert.equal(hit.status, 304);
          assert.equal(hit.headers.get('etag'), tag);
          assert.equal(hit.headers.get('vary'), 'Accept-Encoding');
          assert.equal((await hit.arrayBuffer()).byteLength, 0);
        }
        const miss = await fetch(url, { method: 'HEAD', headers: {
          'Accept-Encoding': encoding, 'If-None-Match': `${rawTag}, W/${other}`,
        } });
        assert.equal(miss.status, 200);
        assert.equal(miss.headers.get('etag'), tag);
      }
    });
    await t.test('local discovery and production routes are explicit', async () => {
      const page = await (await fetch(host.url)).text();
      assert.ok(page.indexOf('/local.js') < page.indexOf('/client.js'));
      const js = await fetch(host.url + 'client.js');
      assert.equal(
        createHash('sha256')
          .update(Buffer.from(await js.arrayBuffer()))
          .digest('hex'),
        host.adaptation.derived.sha256,
      );
      const discovery = await (
        await fetch(host.url + 'world/discovery/endpoint/florrio-map-0-green/findEach/')
      ).json();
      assert.deepEqual(
        Object.values(discovery.servers).map((item) => item.id),
        ['world-map-0', 'world-map-0', 'world-map-0'],
      );
      assert.equal((await fetch(host.url + 'world/health')).status, 200);
      assert.equal((await fetch(host.url + 'world/test/state')).status, 404);
      assert.equal(
        (await fetch(host.url + 'world/test/disconnect', { method: 'POST' })).status,
        404,
      );
      assert.equal(
        (await fetch(host.url + 'world/test/projection?step=delta', { method: 'POST' })).status,
        404,
      );
      assert.equal(
        (await fetch(host.url + 'world/test/notice', { method: 'POST' })).status,
        404,
      );
      assert.equal((await fetch(host.url + 'world/discovery/server/unknown')).status, 404);
      const forbidden = rawSocket(host.url, { origin: 'https://example.invalid' });
      try {
        assert.equal((await forbidden.next()).status, 403);
      } finally {
        forbidden.close();
      }
      const unknown = rawSocket(host.url, { route: '/world/socket/unknown' });
      try {
        assert.equal((await unknown.next()).status, 404);
      } finally {
        unknown.close();
      }
    });
    await t.test('latency echo retains an early frame sent with the HTTP upgrade', async () => {
      const socket = rawSocket(host.url, { early: maskedFrame(2, Buffer.from([0])) });
      try {
        assert.equal((await socket.next()).status, 101);
        assert.deepEqual(await socket.next(), { opcode: 2, bytes: Buffer.from([0]) });
        for (let i = 0; i < 5; ++i) {
          socket.send(2, Buffer.from([0]));
          assert.deepEqual(await socket.next(), { opcode: 2, bytes: Buffer.from([0]) });
        }
        socket.send(8, Buffer.from([3, 232]));
        const closed = await socket.next();
        assert.equal(closed.opcode, 8);
        assert.equal(closed.bytes.readUInt16BE(), 1000);
      } finally {
        socket.close();
      }
    });
    await t.test('latency rejects a game identification without touching its session', async () => {
      const socket = rawSocket(host.url);
      try {
        assert.equal((await socket.next()).status, 101);
        socket.send(2, Buffer.from([48]));
        const closed = await socket.next();
        assert.equal(closed.opcode, 8);
        assert.equal(closed.bytes.readUInt16BE(), 1002);
        socket.send(8, closed.bytes);
      } finally {
        socket.close();
      }
    });
    const dev = await startWorldHost({
      nativeBinary: path.join(root, 'build/world/native/world_host_dev'),
      database: path.join(directory, 'dev.sqlite'),
    });
    hosts.push(dev);
    await t.test('HTTP proxy gives native requests a 45-second idle timeout', async (st) => {
      const seen = [];
      const original = http.ClientRequest.prototype.setTimeout;
      st.mock.method(http.ClientRequest.prototype, 'setTimeout', function(timeout, ...rest) {
        seen.push(timeout);
        return original.call(this, timeout, ...rest);
      });
      const health = await fetch(new URL('world/health', host.url));
      assert.equal(health.status, 200);
      await health.arrayBuffer();
      assert.deepEqual(seen, [45000]);
    });
    await t.test('the literal loopback IP works with its matching origin through the game proxy', async () => {
      const ip = new URL(host.url);
      ip.hostname = '127.0.0.1';
      const socket = rawSocket(ip.href);
      try {
        assert.equal((await socket.next()).status, 101);
        socket.send(2, Buffer.from([0]));
        assert.deepEqual(await socket.next(), { opcode: 2, bytes: Buffer.from([0]) });
      } finally { socket.close(); }
      const mismatched = rawSocket(host.url, { origin: ip.origin });
      try {
        assert.equal((await mismatched.next()).status, 403);
      } finally { mismatched.close(); }
    });
    await t.test('normal latency close releases its native connection', async () => {
      const socket = rawSocket(dev.url);
      assert.equal((await socket.next()).status, 101);
      socket.send(2, Buffer.from([0]));
      await socket.next();
      let state = await (await fetch(dev.url + 'world/test/state')).json();
      assert.equal(state.connections.filter((item) => item.kind === 'latency').length, 1);
      const latency = state.connections.find((item) => item.kind === 'latency');
      assert.equal(latency.session.received, 0);
      socket.send(8, Buffer.from([3, 232]));
      assert.equal((await socket.next()).opcode, 8);
      socket.close();
      state = await (await fetch(dev.url + 'world/test/state')).json();
      assert.equal(state.connections.filter((item) => item.kind === 'latency').length, 0);
    });
    await t.test(
      'development disconnect uses a normal game close and preserves latency sockets',
      async () => {
        const game = rawSocket(dev.url, { route: '/world/socket/world-map-0' });
        const latency = rawSocket(dev.url);
        try {
          assert.equal((await game.next()).status, 101);
          assert.equal((await latency.next()).status, 101);
          const response = await fetch(dev.url + 'world/test/disconnect', { method: 'POST' });
          assert.equal(response.status, 200);
          assert.deepEqual(await response.json(), { closed: 1 });
          const closed = await game.next();
          assert.equal(closed.opcode, 8);
          assert.equal(closed.bytes.readUInt16BE(), 1000);
          game.send(8, closed.bytes);
          latency.send(2, Buffer.from([0]));
          assert.deepEqual(await latency.next(), { opcode: 2, bytes: Buffer.from([0]) });
          const state = await (await fetch(dev.url + 'world/test/state')).json();
          assert.equal(state.connections.filter((item) => item.kind === 'game').length, 0);
        } finally {
          game.close();
          latency.close();
        }
      },
    );
    await t.test(
      'projection control rejects requests without an identified publisher',
      async () => {
        const notice = await fetch(dev.url + 'world/test/notice', { method: 'POST' });
        assert.equal(notice.status, 200);
        assert.deepEqual(await notice.json(), { delivered: 0 });
        assert.equal(
          (await fetch(dev.url + 'world/test/projection?step=delta', { method: 'POST' })).status,
          409,
        );
        assert.equal(
          (await fetch(dev.url + 'world/test/projection?step=unknown', { method: 'POST' })).status,
          400,
        );
      },
    );
    await t.test('failed native launch releases the local listener', async () => {
      await assert.rejects(
        startWorldHost({ nativeBinary: path.join(directory, 'missing') }),
        /ENOENT/,
      );
    });
  } finally {
    await Promise.all(hosts.map((host) => host.close()));
    await rm(directory, { recursive: true, force: true });
  }
});
