import assert from 'node:assert/strict';
import test from 'node:test';
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { adaptNativePreview, mapCandidateGuestUrl, verifyCandidateAssets, candidateIdentity } from '../../tools/candidate/native-preview.mjs';

const root = 'http://localhost:17897';
test('discovery maps only original allow-listed, non-credentialed endpoints to this loopback port', () => {
  assert.equal(mapCandidateGuestUrl(root, 'https://api.n.m28.io/endpoint/florrio-map-0-green/findEach/', 'http'),
    root + '/world/discovery/endpoint/florrio-map-0-green/findEach/');
  for (const url of ['https://elsewhere.test/', 'https://api.n.m28.io/other', 'https://guest@api.n.m28.io/endpoint/latency/findEach/', 'https://api.n.m28.io:8443/server/foo/', 'http://localhost:17897/admin', 'http://api.n.m28.io/server/foo/']) {
    assert.throws(() => mapCandidateGuestUrl(root, url, 'http'));
  }
  assert.throws(() => mapCandidateGuestUrl('https://example.com', 'https://api.n.m28.io/endpoint/latency/findEach/', 'http'));
});
test('socket routing accepts only explicitly reserved test fixture names, never arbitrary hosts/ports', () => {
  for (const input of ['wss://world-map-0.s.m28n.net/', 'ws://127.0.0.1:443/']) {
    assert.equal(mapCandidateGuestUrl(root, input, 'socket'), 'ws://localhost:17897/world/socket/world-map-0');
  }
  assert.equal(mapCandidateGuestUrl(root, 'ws://world-latency.s.m28n.net/', 'socket'), 'ws://localhost:17897/world/socket/world-latency');
  for (const input of ['wss://attacker.test/', 'https://world-map-0.s.m28n.net/', 'wss://official-map.s.m28n.net/', 'ws://127.0.0.1:1234/', 'wss://world-map-0.s.m28n.net/?key=value']) {
    assert.throws(() => mapCandidateGuestUrl(root, input, 'socket'));
  }
});
test('alternate or damaged JS/WASM never receive a preview adaptation', () => {
  assert.throws(() => adaptNativePreview(Buffer.from('x')), /SHA-256/);
  assert.throws(() => verifyCandidateAssets(Buffer.from('other'),Buffer.alloc(8)), /SHA-256/);
});
test('real candidate JS edits exactly two unique bridge calls, and accepts only matching original WASM', {
  skip: !process.env.WORLD_CANDIDATE_ASSETS,
}, () => {
  const dir = process.env.WORLD_CANDIDATE_ASSETS;
  const js = readFileSync(path.join(dir,'client.js')), wasm = readFileSync(path.join(dir,'client.wasm'));
  const derived = adaptNativePreview(js);
  const pristine = js.toString('utf8');
  assert.equal(derived.edits.length, 2);
  assert.equal(verifyCandidateAssets(js, wasm), candidateIdentity.build);
  let reversed = derived.source;
  for (const {before, after} of derived.edits) reversed = reversed.replace(after, before);
  assert.equal(reversed, pristine);
  assert.match(derived.source, /\(new URL\(a\)\)\.hostname!=\(new URL\(b\.url\)\)\.hostname/);
  assert.throws(() => verifyCandidateAssets(js, Buffer.alloc(9)), /WASM SHA-256/);
});

test('opted-in beta only maps the exact configured HTTPS origin and uses WSS', () => {
  const origin='https://florr-beta.example.org';
  const route='https://api.n.m28.io/endpoint/latency/findEach/';
  assert.equal(mapCandidateGuestUrl(origin,route,'http',origin),origin+'/world/discovery/endpoint/latency/findEach/');
  assert.equal(mapCandidateGuestUrl(origin,'ws://world-latency.s.m28n.net/','socket',origin),
    'wss://florr-beta.example.org/world/socket/world-latency');
  for (const wrong of ['https://elsewhere.example.org','http://florr-beta.example.org','https://florr-beta.example.org:444',
    'https://florr-beta.example.org/path','https://user@florr-beta.example.org','http://localhost:17897'])
    assert.throws(() => mapCandidateGuestUrl(wrong,route,'http',origin));
  assert.throws(() => mapCandidateGuestUrl(origin,route,'http'));
});
