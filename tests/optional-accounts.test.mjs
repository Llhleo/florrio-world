import assert from 'node:assert/strict';
import test from 'node:test';
import { randomBytes } from 'node:crypto';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { DatabaseSync } from 'node:sqlite';
import { startWorldHost } from '../tools/client/serve.mjs';

test('optional registration uses the existing account store without changing normal guest admission', { timeout: 120000 }, async () => {
  const directory = await mkdtemp(path.join(tmpdir(), 'optional-florr-accounts-'));
  const database = path.join(directory, 'guests.sqlite');
  const options = { database, guestEntry: true };
  let host;
  function read(sql, ...args) {
    const db = new DatabaseSync(database, { readOnly: true });
    try { return db.prepare(sql).get(...args); } finally { db.close(); }
  }
  const post = (route, input, options = {}) => fetch(new URL('world/accounts/' + route, host.url), {
    method: 'POST',
    headers: { 'Content-Type': 'application/json', Origin: new URL(host.url).origin, ...options },
    body: typeof input === 'string' ? input : JSON.stringify(input),
  });
  try {
    host = await startWorldHost({ ...options, passwordAccounts: false });
    assert.equal((await fetch(new URL('register', host.url))).status, 404);
    assert.equal((await post('register', {})).status, 404);
    assert.equal(read("SELECT COUNT(*) n FROM sqlite_master WHERE name='account_passwords'").n, 0);
    const schema = read('PRAGMA user_version').user_version;
    await host.close(); host = null;

    host = await startWorldHost({ ...options, passwordAccounts: true });
    for (const route of ['register', 'register/', 'register.html']) {
      const page = await fetch(new URL(route, host.url));
      assert.equal(page.status, 200);
      assert.equal(page.headers.get('referrer-policy'), 'no-referrer');
      assert.match(page.headers.get('content-security-policy'), /frame-ancestors 'none'/);
      assert.match(await page.text(), /id="account-form"/);
    }
    assert.equal((await post('register', {}, { Origin: 'https://different.invalid' })).status, 403);
    assert.equal((await post('register', {}, { Origin: '' })).status, 403);
    assert.equal((await post('register', '{}', { 'Content-Type': 'text/plain' })).status, 415);
    assert.equal((await post('register', 'x'.repeat(16384))).status, 413);
    const input = { username: 'TestPetal', password: randomBytes(24).toString('hex') };
    const res = await post('register', input);
    assert.equal(res.status, 201);
    for (const header of ['location', 'set-cookie', 'access-control-allow-origin'])
      assert.equal(res.headers.get(header), null);
    assert.equal(res.headers.get('cache-control'), 'no-store');
    const account = await res.json();
    assert.deepEqual(Object.keys(account).sort(), ['token', 'username']);
    assert.match(account.token, /^[a-f0-9]{64}$/);
    assert.equal(read("SELECT COUNT(*) n FROM profiles WHERE account=? AND name=?", account.token, input.username).n, 1);
    assert.equal((await post('register', { ...input, username: 'TESTPETAL' })).status, 409);
    const wrongPassword = await post('token', { ...input, password: 'wrong-password' });
    assert.equal(wrongPassword.status, 401);
    assert.deepEqual(await wrongPassword.json(), { error: 'invalid-credentials' });
    assert.equal((await post('token', { ...input, username: 'OtherPetal' })).status, 401);
    const hash = read('SELECT scheme,salt,digest FROM account_passwords WHERE account=?', account.token);
    assert.equal(hash.scheme, 'scrypt/1');
    assert.match(hash.salt, /^[a-f0-9]{32}$/);
    assert.match(hash.digest, /^[a-f0-9]{64}$/);
    assert.notEqual(hash.digest, input.password);
    assert.equal(read('PRAGMA user_version').user_version, schema);
    await host.close(); host = null;

    // Simulate restart with the feature turned off: the same account is still a
    // regular game identity, and the older schema-12 host does not need the table.
    host = await startWorldHost({ ...options, passwordAccounts: false,
      nativeBinary: process.env.WORLD_ACCOUNTS_ROLLBACK_HOST || undefined });
    assert.equal((await post('token', input)).status, 404);
    assert.equal((await fetch(host.url)).status, 200);
    assert.equal(read('SELECT name FROM profiles WHERE account=?', account.token).name, input.username);
    await host.close(); host = null;
    host = await startWorldHost({ ...options, passwordAccounts: true });
    assert.deepEqual(await (await post('token', { ...input, username: 'TESTPETAL' })).json(), account);
  } finally {
    await host?.close(); await rm(directory, { recursive: true, force: true });
  }
});
