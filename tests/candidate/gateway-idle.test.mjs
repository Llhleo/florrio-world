import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { once } from 'node:events';
import { readFile } from 'node:fs/promises';
import http from 'node:http';
import test from 'node:test';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';

const assets = process.env.WORLD_CANDIDATE_ASSETS;
const binary = process.env.WORLD_CANDIDATE_GATEWAY_BINARY;
const enabled = assets && binary && process.env.WORLD_CANDIDATE_IDLE_PROBE === '1';
const game = '/world/socket/world-map-0';
const latency = '/world/socket/world-latency';

// A raw upgrade deliberately does not answer WebSocket ping. Browsers
// handle pong themselves, which can't model a radio that has gone offline.
async function silentPeer(t, url, route, hello) {
  const req = http.get(url + route, { headers: {
    Origin: url, Connection: 'Upgrade', Upgrade: 'websocket',
    'Sec-WebSocket-Key': randomBytes(16).toString('base64'), 'Sec-WebSocket-Version': '13',
  }});
  const [res, socket] = await Promise.race([
    once(req, 'upgrade'),
    once(req, 'response').then(([r]) => { r.resume(); assert.fail('Upgrade refused: ' + r.statusCode); }),
  ]);
  t.after(() => socket.destroy());
  assert.equal(res.statusCode, 101);
  const start = performance.now();
  const closed = once(socket, 'close').then(() => performance.now() - start);
  socket.resume();
  if (hello) {
    assert.ok(hello.length < 126);
    const mask = randomBytes(4);
    const profile = once(socket, 'data');
    socket.write(Buffer.concat([Buffer.of(0x82, 0x80 | hello.length), mask,
      hello.map((v, i) => v ^ mask[i % 4])]));
    const [data] = await profile;
    assert.equal(data[0] & 0x0f, 2, 'No binary profile after the admitted hello');
  }
  return { closed, socket };
}

test('only admitted guests get radio-stall grace; silent peers expire and release the slot', {
  skip: !enabled, timeout: 85000,
}, async t => {
  const fixture = await readFile(new URL('../fixtures/cf6185d2-empty-guest.bin', import.meta.url));
  const open = async () => {
    const gateway = await startCandidateLocalGateway({ assets, binary });
    t.after(gateway.close);
    return gateway.url;
  };
  const [unauth, admitted] = await Promise.all([open(), open()]);
  const [pending, probe, player] = await Promise.all([
    silentPeer(t, unauth, game), silentPeer(t, unauth, latency), silentPeer(t, admitted, game, fixture),
  ]);
  const [pendingMs, latencyMs, gameMs] = await Promise.all([pending.closed, probe.closed, player.closed]);
  t.diagnostic('Unauthenticated / latency / admitted close times (ms): ' +
    [pendingMs, latencyMs, gameMs].map(Math.round).join(' / '));
  for (const elapsed of [pendingMs, latencyMs]) assert.ok(elapsed >= 23000 && elapsed < 35000);
  assert.ok(gameMs >= 58000 && gameMs < 72000, 'Admitted guest idle timeout should be 60 seconds');
  const replacement = await silentPeer(t, admitted, game, fixture);
  replacement.socket.destroy();
});
