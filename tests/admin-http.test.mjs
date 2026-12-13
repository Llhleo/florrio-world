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
    host = await startWorldHost({ database, nativeBinary: process.env.WORLD_TEST_NATIVE_BINARY });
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
    const login = await post({ action:'login' }, { Origin:admin });
    assert.equal(login.status, 200);
    const cookie = login.headers.get('set-cookie');
    assert.match(cookie, /Max-Age=2592000; Secure; HttpOnly; SameSite=Strict/);
    assert.ok(!cookie.includes(secret));
    const session = cookie.split(';')[0];
    const fromBrowser = (action, fields = {}) => fetch(`${admin}/api`, {
      method:'POST', body:JSON.stringify({action}), headers:{
        'Content-Type':'application/json', Origin:admin, Cookie:session, ...fields,
      },
    });
    assert.equal((await fromBrowser('catalog')).status, 200);
    assert.equal((await fromBrowser('catalog', { Origin:'' })).status, 401);
    assert.equal((await fromBrowser('catalog', { Cookie:session + '0' })).status, 401);
    // Exercise the same cookie-authenticated action used by the dashboard.
    assert.equal((await fromBrowser('performance', { Cookie:'' })).status, 401);
    assert.equal((await fromBrowser('performance', { Origin:'' })).status, 401);
    assert.equal((await fromBrowser('performance', { Origin:'https://other.invalid' })).status, 404);
    const first = await fromBrowser('performance');
    assert.equal(first.status, 200);
    assert.equal(first.headers.get('cache-control'), 'no-store');
    const initial = await first.json();
    assert.equal(initial.hostCpuPercent, null, 'first read needs a previous CPU sample');
    assert.equal(initial.cpuWindowMs, null);
    await new Promise(resolve => setTimeout(resolve, 2150));
    const metrics = await (await fromBrowser('performance')).json();
    assert.equal(metrics.windowSeconds, 60);
    assert.equal(metrics.playersInGame, 0, 'admin sessions and saved accounts are not players in a run');
    assert.ok(metrics.tick.samples > 0 && metrics.tick.samples <= 4096);
    assert.ok(metrics.tick.budgetMs > 0);
    assert.ok([metrics.tick.p50Ms, metrics.tick.p95Ms, metrics.tick.p99Ms].every(Number.isFinite));
    assert.ok(metrics.tick.p50Ms <= metrics.tick.p95Ms && metrics.tick.p95Ms <= metrics.tick.p99Ms);
    assert.ok(metrics.tick.overBudget >= 0 && metrics.tick.overBudget <= metrics.tick.samples);
    if (metrics.hostCpuPercent !== null) {
      assert.ok(metrics.hostCpuPercent >= 0 && metrics.hostCpuPercent <= 100 && metrics.cpuWindowMs >= 2000);
    }
    if (metrics.memoryTotalKiB !== null) {
      assert.ok(metrics.memoryTotalKiB > 0 && metrics.memoryAvailableKiB >= 0 &&
                metrics.memoryAvailableKiB <= metrics.memoryTotalKiB);
    }
    const health = await fetch(new URL('/world/health', host.url));
    assert.equal(health.status, 200);
    assert.doesNotMatch(await health.text(), /hostCpuPercent|cpuWindowMs|memoryTotalKiB|playersInGame|p95Ms/);
    assert.equal((await fetch(new URL('/admin/api', host.url), {method:'POST',
      headers:{'Content-Type':'application/json'}, body:'{"action":"performance"}'})).status, 405);
    const logout = await fromBrowser('logout');
    assert.equal(logout.status, 200);
    assert.match(logout.headers.get('set-cookie'), /florr_admin_session=; Max-Age=0/);
    assert.equal((await fetch(new URL('/api', host.url))).status, 404);
    const panel = await fetch(admin);
    assert.equal(panel.headers.get('cache-control'), 'no-store');
    const html = await panel.text();
    assert.match(html, /Florr 私服管理/);
    const settings = html.match(/<section id="server-settings"[^>]*>([\s\S]*?)<\/section>/)?.[1];
    assert.ok(settings, 'Admin must serve a top-level server settings section');
    assert.doesNotMatch(settings, /<details\b|\shidden(?:\s|=|>)/);
    assert.match(settings, /<form id="talent-limit-form"[^>]*>[\s\S]*?保存 TP 上限/);
    const shortcuts = html.match(/<nav id="workspace-nav"[^>]*>([\s\S]*?)<\/nav>/)?.[1];
    assert.ok(shortcuts, 'The admin panel has authenticated section shortcuts');
    for (const id of ['server-settings', 'performance-settings', 'player-settings', 'mob-settings']) {
      assert.ok(shortcuts.includes(`href="#${id}"`) && html.includes(`<section id="${id}"`));
    }
    assert.match(html, /id="connection-label"/);
    assert.match(html, /id="mob-result-count"/);
    const metadata = await (await post({ action:'catalog' })).json();
    assert.ok(metadata.maps.includes('garden'));
    assert.ok(metadata.petals.length > 100);
    const { epoch } = metadata;
    assert.match(settings, /<form id="drop-multiplier-form"[\s\S]*?保存掉落倍率/);
    assert.equal(metadata.baseDropMultiplier, 1);
    assert.match(settings, /<form id="high-zone-density-form"[\s\S]*?保存刷怪密度/);
    assert.equal(metadata.highZoneDensityPercent,250);
    const density={action:'set-high-zone-density',epoch,expected:250,value:50};
    for(const value of [49,401,-1,50.5,'100',null])
      assert.equal((await post({...density,value})).status,400);
    assert.equal((await post({...density,expected:401})).status,400);
    assert.equal((await post({...density,target:'preview'})).status,400);
    assert.equal((await post({...density,epoch:'stale'})).status,409);
    assert.equal((await post(density,{Authorization:'Bearer invalid'})).status,401);
    assert.deepEqual(await (await post(density)).json(),{highZoneDensityPercent:50});
    assert.equal((await post(density)).status,409);
    assert.deepEqual(await (await post({...density,expected:50,value:400})).json(),{highZoneDensityPercent:400});
    assert.equal((await (await post({action:'catalog'})).json()).highZoneDensityPercent,400);
    const setRate = (expected, value, overrides = {}) => post({
      action:'set-drop-multiplier', epoch, expected, value, ...overrides
    });
    for (const value of [0, 1.5, -1, 4294967296, '2']) assert.equal((await setRate(1,value)).status,400);
    assert.equal((await setRate(1,2,{epoch:'old-process'})).status,409);
    assert.equal((await post({action:'set-drop-multiplier', epoch, expected:1, value:2},
      {Authorization:'Bearer invalid'})).status,401);
    assert.deepEqual(await (await setRate(1,4294967295)).json(),{baseDropMultiplier:4294967295});
    assert.equal((await setRate(1,3)).status,409);
    assert.deepEqual(await (await setRate(4294967295,3)).json(),{baseDropMultiplier:3});
    const persisted = new DatabaseSync(database);
    assert.equal(persisted.prepare('SELECT base_multiplier FROM drop_settings WHERE id=1').get().base_multiplier,3);
    assert.equal(persisted.prepare('SELECT high_zone_percent FROM spawn_density_settings WHERE id=1').get().high_zone_percent,400);
    assert.equal(persisted.prepare('PRAGMA user_version').get().user_version,12);
    persisted.close();
    const configUrl = new URL('/world/client-config', host.url);
    const publicConfig = await fetch(configUrl);
    assert.equal(publicConfig.status, 200);
    assert.equal(publicConfig.headers.get('cache-control'), 'no-store');
    assert.deepEqual(await publicConfig.json(), { talentLimit:399 });
    assert.equal((await post({ action:'set-talent-limit', epoch, limit:650 })).status, 200);
    assert.deepEqual(await (await fetch(configUrl)).json(), { talentLimit:650 });
    assert.equal((await post({ action:'set-talent-limit', epoch, limit:44 })).status, 400);
    assert.equal((await post({ action:'set-talent-limit', epoch, limit:399 })).status, 200);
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
    const clientLimit = async (token) => {
      const response = await fetch(configUrl, token ? { headers: { Authorization: `Bearer ${token}` } } : {});
      assert.equal(response.headers.get('vary'), 'Authorization');
      return (await response.json()).talentLimit;
    };
    assert.equal(await clientLimit(identity), 993);
    assert.equal(await clientLimit(selectedIdentity), 993);
    assert.equal(await clientLimit(otherIdentity), 399);
    assert.equal(await clientLimit(), 399);
    for (const id of [player, second]) {
      const unlocked = await (await apply('player', { player:id })).json();
      assert.equal(unlocked.slots, 20);
      assert.equal(unlocked.talentLimit, 993);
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
    assert.deepEqual(mob.birth, {source:'admin', x:mob.x, y:mob.y});
    const chosen = { map:'garden', slot:mob.slot, generation:mob.generation };
    const eternal = metadata.rarities.indexOf('eternal');
    assert.ok(rock.rarities.includes(eternal));
    // Exact coordinate is inside a flower-only Garden shortcut. The admin
    // action should place the mob on nearby safe ground instead of rejecting it.
    const shortcut = { x:39640, y:18468 };
    const high = await apply('spawn-mob', { map:'garden', type:rock.id, rarity:eternal, ...shortcut });
    assert.equal(high.status, 201);
    const elite = await high.json();
    assert.equal(elite.rarity, eternal);
    assert.ok(elite.x !== shortcut.x || elite.y !== shortcut.y);
    const worm = metadata.mobs.find(definition => definition.name === 'Worm');
    const segmented = await apply('spawn-mob', { map:'garden', type:worm.id, rarity:eternal });
    assert.equal(segmented.status, 201);
    const head = await segmented.json();
    const before = await (await apply('list-mobs', { map:'garden' })).json();
    assert.ok(before.every(entry => ['admin', 'natural', 'other'].includes(entry.birth?.source)));
    const natural = before.filter(entry => entry.birth.source === 'natural');
    for (const entry of natural) {
      assert.match(entry.birth.area, /^garden\//);
      assert.ok(Number.isFinite(entry.birth.x) && Number.isFinite(entry.birth.y));
    }
    assert.ok(before.every((entry, index) => index === 0 || before[index - 1].rarity >= entry.rarity));
    assert.ok(before.some(entry => entry.slot === elite.slot && entry.generation === elite.generation));
    assert.ok(before.some(entry => entry.slot === head.slot && entry.generation === head.generation));
    assert.equal((await apply('remove-mob', {map:'garden', slot:head.slot, generation:head.generation})).status, 200);
    assert.ok(before.some((entry) => entry.slot === mob.slot && entry.generation === mob.generation));
    assert.equal((await apply('remove-mob', { ...chosen, epoch:'old-instance' })).status, 409);
    assert.equal((await apply('remove-mob', chosen)).status, 200);
    assert.equal((await apply('remove-mob', chosen)).status, 404);

    const spawnRock = async (map) => {
      const response = await apply('spawn-mob', {map, type:rock.id, rarity:rock.rarities[0]});
      assert.equal(response.status, 201);
      return response.json();
    };
    const secondMob = await spawnRock('garden');
    const spared = await spawnRock('garden');
    const elsewhere = await spawnRock('desert');
    const handle = ({slot,generation}) => ({slot,generation});
    const handles = [handle(elite), handle(secondMob)];
    const removeBatch = (mobs, fields = {}) => apply('remove-mobs',
      {map:'garden', world:elite.world, mobs, ...fields});
    assert.match(elite.world, /^[1-9][0-9]*$/);
    assert.equal(secondMob.world, elite.world);
    assert.notEqual(elsewhere.world, elite.world);
    assert.equal((await removeBatch([])).status, 400);
    assert.equal((await removeBatch(Array.from({length:101}, (_, i) => ({slot:i+1, generation:1})))).status, 400);
    assert.equal((await removeBatch([handles[0], handles[0]])).status, 400);
    assert.equal((await removeBatch([{slot:0, generation:1}])).status, 400);
    assert.equal((await removeBatch([{slot:2.5, generation:1}])).status, 400);
    assert.equal((await removeBatch(handles, {epoch:'old-instance'})).status, 409);
    const wrongMap = await removeBatch(handles, {map:'desert'});
    assert.equal(wrongMap.status, 409);
    assert.deepEqual(await wrongMap.json(), {error:'stale-mob-world'});
    const stale = await removeBatch([handles[0], {...handles[1], generation:handles[1].generation+1}]);
    assert.equal(stale.status, 409);
    assert.deepEqual(await stale.json(), {error:'stale-mob-selection'});
    const listMobs = async (map) => (await (await apply('list-mobs', {map})).json())
      .map(({slot,generation}) => `${slot}:${generation}`);
    const key = ({slot,generation}) => `${slot}:${generation}`;
    let garden = await listMobs('garden');
    assert.ok(handles.every((entity) => garden.includes(key(entity))), 'stale batch makes no changes');
    const deleted = await removeBatch(handles);
    assert.equal(deleted.status, 200);
    assert.deepEqual(await deleted.json(), { removed:2 });
    garden = await listMobs('garden');
    assert.ok(handles.every((entity) => !garden.includes(key(entity))));
    assert.ok(garden.includes(key(spared)), 'unselected same-map mob is unchanged');
    assert.ok((await listMobs('desert')).includes(key(elsewhere)), 'other maps are unchanged');
    assert.equal((await removeBatch(handles)).status, 409, 'repeat cannot delete a reused handle generation');
  } finally {
    delete process.env.WORLD_ADMIN_PORT;
    delete process.env.WORLD_ADMIN_TOKEN;
    await host?.close();
    await rm(directory, { recursive: true, force: true });
  }
});
