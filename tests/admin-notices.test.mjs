import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { test } from 'node:test';
import { startWorldHost } from '../tools/client/serve.mjs';

test('system notices require current, same-origin admin access; validate and throttle broadcasts', async () => {
  const temp = await mkdtemp(path.join(tmpdir(), 'private-notices-'));
  const secret = randomBytes(32).toString('hex');
  process.env.WORLD_ADMIN_TOKEN = secret;
  process.env.WORLD_ADMIN_PORT = '0';
  let host;
  try {
    host = await startWorldHost({database:path.join(temp, 'synthetic.sqlite'),
      nativeBinary:process.env.WORLD_TEST_NATIVE_BINARY});
    const port = /"event":"admin-listening","port":(\d+)/.exec(host.nativeLog)[1];
    const origin = 'http://127.0.0.1:' + port;
    const post = (data, headers = {}) => fetch(origin + '/api', {
      method:'POST', headers:{'Content-Type':'application/json', Origin:origin, ...headers},
      body:JSON.stringify(data),
    });
    const login = await post({action:'login'}, {Authorization:'Bearer ' + secret});
    assert.equal(login.status, 200);
    const Cookie = login.headers.get('set-cookie').split(';')[0];
    const {epoch} = await (await post({action:'catalog'}, {Cookie})).json();
    const base = {epoch, action:'broadcast-notice', color:'#36A6F2', message:'仅本地测试\n第二行'};
    assert.equal((await post(base)).status, 401);
    assert.equal((await post(base, {Cookie, Origin:''})).status, 401);
    assert.equal((await post(base, {Cookie, Origin:'https://elsewhere.invalid'})).status, 404);
    assert.equal((await post({...base, epoch:'stale'}, {Cookie})).status, 409);
    for (const invalid of [
      {message:''}, {message:' \n '}, {message:'bad\u0000text'}, {message:'bad\u007ftext'},
      {message:'坏'.repeat(171)}, {color:'#0Z0000'}, {color:'#123'}, {color:42},
    ]) assert.equal((await post({...base, ...invalid}, {Cookie})).status, 400);
    const sent = await post(base, {Cookie});
    assert.equal(sent.status, 200);
    assert.deepEqual(await sent.json(), {recipients:0}, 'offline notice is not retained');
    assert.equal((await post(base, {Cookie})).status, 429, 'cooldown applies across requests');
    assert.notEqual((await fetch(new URL('/api', host.url), {method:'POST',
      headers:{'Content-Type':'application/json'}, body:JSON.stringify(base)})).status, 200);
  } finally {
    await host?.close();
    await rm(temp, {recursive:true, force:true});
  }
});
