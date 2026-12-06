import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { DatabaseSync } from 'node:sqlite';
import { test } from 'node:test';
import { startWorldHost } from '../tools/client/serve.mjs';

test('private admin edits offline player equipment and authoritative mobs', { timeout: 30000 }, async () => {
  const directory = await mkdtemp(path.join(tmpdir(), 'world-admin-'));
  const database = path.join(directory, 'guest.sqlite');
  const secret = randomBytes(32).toString('hex');
  process.env.WORLD_ADMIN_PORT = '0';
  process.env.WORLD_ADMIN_TOKEN = secret;
  let host;
  try {
    host = await startWorldHost({ database });
    const selected = /"event":"admin-listening","port":(\d+)/.exec(host.nativeLog)?.[1];
    assert.ok(selected, 'Admin listener must bind before the game reports readiness');
    const admin = `http://127.0.0.1:${selected}`;
    const identity = randomBytes(32).toString('hex');
    const db = new DatabaseSync(database);
    db.prepare('INSERT INTO guests(token) VALUES(?)').run(identity);
    db.prepare('INSERT INTO profiles(account) VALUES(?)').run(identity);
    db.close();
    const post = (data, headers = {}) => fetch(`${admin}/api`, {
      method: 'POST',
      headers: { 'Content-Type':'application/json', Authorization:`Bearer ${secret}`, ...headers },
      body: JSON.stringify(data),
    });
    assert.equal((await post({ action:'catalog' }, { Authorization:'Bearer invalid' })).status, 401);
    assert.equal((await post({ action:'catalog' }, { Origin:'https://cross-origin.example' })).status, 404);
    assert.equal((await fetch(new URL('/api', host.url))).status, 404);
    assert.match(await (await fetch(admin)).text(), /Florr 私服管理/);
    const metadata = await (await post({ action:'catalog' })).json();
    assert.ok(metadata.maps.includes('garden'));
    assert.ok(metadata.petals.length > 100);
    const { epoch } = metadata;
    const list = await (await post({ action:'players', after:'0' })).text();
    assert.ok(!list.includes(identity), 'Guest tokens must not appear in the panel player list');
    const player = JSON.parse(list)[0].id;
    const apply = (action, fields = {}) => post({ action, epoch, ...fields });
    const item = { player, type:5, rarity:0, count:3, slot:0, requestId:'equip-rose' };
    assert.equal((await apply('set-item', item)).status, 200);
    assert.equal((await apply('set-item', item)).status, 200);
    let profile = await (await apply('player', { player })).json();
    assert.deepEqual(profile.equipment.find((entry) => entry.slot === 0), { slot:0,type:5,rarity:0 });
    assert.equal(profile.inventory.find((entry) => entry.type === 5).count, 3);
    assert.equal((await apply('set-item', { ...item, count:0, slot:undefined, requestId:'revoke-rose' })).status, 200);
    profile = await (await apply('player', { player })).json();
    assert.ok(!profile.inventory.some((entry) => entry.type === 5));
    assert.ok(!profile.equipment.some((entry) => entry.type === 5));
    assert.equal((await apply('clear-slot', { player, slot:1, requestId:'clear-basic' })).status, 200);
    const unlockDb = new DatabaseSync(database);
    const selectedIdentity = randomBytes(32).toString('hex');
    const otherIdentity = randomBytes(32).toString('hex');
    for (const token of [selectedIdentity, otherIdentity]) {
      unlockDb.prepare('INSERT INTO guests(token) VALUES(?)').run(token);
      unlockDb.prepare('INSERT INTO profiles(account) VALUES(?)').run(token);
    }
    const second = String(unlockDb.prepare('SELECT rowid id FROM guests WHERE token=?')
      .get(selectedIdentity).id);
    unlockDb.prepare('INSERT INTO inventory(account,type,rarity,count) VALUES(?,1,0,41)')
      .run(selectedIdentity);
    unlockDb.close();
    assert.equal((await apply('unlock-players', { players:[player, '99999'] })).status, 404);
    assert.equal((await (await apply('player', { player })).json()).slots, 10);
    const batch = await apply('unlock-players', { players:[player, second, player] });
    assert.equal(batch.status, 200);
    assert.deepEqual(await batch.json(), { players:2, variants:1030, adjustedTalents:0 });
    assert.equal((await apply('unlock-players', { players:[player, second] })).status, 200);
    for (const id of [player, second]) {
      const unlocked = await (await apply('player', { player:id })).json();
      assert.equal(unlocked.slots, 20);
      assert.equal(unlocked.inventory.filter(item => item.count >= 20).length, 1030);
    }
    const saved = new DatabaseSync(database);
    assert.equal(saved.prepare('SELECT experience FROM profiles WHERE account=?')
      .get(selectedIdentity).experience, 43191237795805);
    assert.equal(saved.prepare('SELECT count FROM inventory WHERE account=? AND type=1 AND rarity=0')
      .get(selectedIdentity).count, 41);
    assert.equal(saved.prepare('SELECT count(*) AS n FROM inventory WHERE account=?')
      .get(otherIdentity).n, 0);
    saved.close();
    const rock = metadata.mobs.find((definition) => definition.name === 'Rock');
    assert.ok(rock);
    const spawned = await apply('spawn-mob', { map:'garden', type:rock.id, rarity:rock.rarities[0] });
    assert.equal(spawned.status, 201);
    const mob = await spawned.json();
    const chosen = { map:'garden', slot:mob.slot, generation:mob.generation };
    const before = await (await apply('list-mobs', { map:'garden' })).json();
    assert.ok(before.some((entry) => entry.slot === mob.slot && entry.generation === mob.generation));
    assert.equal((await apply('remove-mob', { ...chosen, epoch:'old-instance' })).status, 409);
    assert.equal((await apply('remove-mob', chosen)).status, 200);
    assert.equal((await apply('remove-mob', chosen)).status, 404);
  } finally {
    delete process.env.WORLD_ADMIN_PORT;
    delete process.env.WORLD_ADMIN_TOKEN;
    await host?.close();
    await rm(directory, { recursive: true, force: true });
  }
});
