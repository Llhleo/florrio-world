import assert from 'node:assert/strict';
import net from 'node:net';
import path from 'node:path';
import test from 'node:test';
import { startWorldHost } from '../tools/client/serve.mjs';

function upgrade(url, origin) {
  const u = new URL(url);
  return new Promise((resolve, reject) => {
    const socket = net.connect(Number(u.port), u.hostname, () => {
      socket.write('GET /world/socket/world-latency HTTP/1.1\r\nHost: ' + u.host +
        '\r\nOrigin: ' + origin + '\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n' +
        'Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n');
    });
    socket.setTimeout(4000, () => socket.destroy(Error('upgrade timeout')));
    socket.once('error', reject);
    socket.once('data', data => { socket.destroy(); resolve(Number(data.toString().split(' ')[1])); });
  });
}

test('preview binds only the requested interface and keeps exact WebSocket origin checks', async () => {
  const host = await startWorldHost({ host: '127.0.0.1', publicHost: '127.0.0.1', database: ':memory:',
    nativeBinary: process.env.WORLD_TEST_NATIVE_BINARY || path.resolve('build/world/native/world_host') });
  try {
    const url = new URL(host.url);
    assert.equal(url.hostname, '127.0.0.1');
    assert.ok((await fetch(url)).ok);
    assert.equal(await upgrade(host.url, url.origin), 101);
    assert.equal(await upgrade(host.url, 'https://example.invalid'), 403);
    assert.equal(await upgrade(host.url, 'http://localhost:' + url.port), 403);
  } finally { await host.close(); }
});

test('wildcard bind needs an explicit advertised IP and never trusts request Host', async () => {
  await assert.rejects(startWorldHost({ host:'0.0.0.0', staticOnly:true }), /advertised IP/);
  await assert.rejects(startWorldHost({ host:'invalid.test', staticOnly:true }), /Invalid preview host/);
  const host = await startWorldHost({ host:'0.0.0.0', publicHost:'127.0.0.1', staticOnly:true });
  try { assert.equal(new URL(host.url).hostname, '127.0.0.1'); assert.ok((await fetch(host.url)).ok); }
  finally { await host.close(); }
});
