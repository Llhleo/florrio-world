// Regression/evidence for disabling Equip drops on this version of the server.
// Use the DEV host only. This is a synthetic local pickup, not an examination of live players.
import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { DatabaseSync } from 'node:sqlite';
import { launchBrowser, observedPage } from './browser.mjs';
import { readNativeUi } from './native-ui.mjs';
import { startWorldHost } from './serve.mjs';
import { readCombatScene } from './w2-observation.mjs';

const temporary = await mkdtemp(path.join(tmpdir(), 'world-equip-drops-'));
let browser;
try {
  browser = await launchBrowser();
  for (const enabled of [1, 0]) {
    const database = path.join(temporary, enabled + '.sqlite');
    const host = await startWorldHost({ database, guestEntry: true, throttleIdle: true,
      nativeBinary: process.env.WORLD_TEST_DEV_BINARY || path.resolve('build/world/native/world_host_dev') });
    const db = new DatabaseSync(database);
    let context;
    try {
      const token = randomBytes(32).toString('hex');
      db.prepare('INSERT INTO guests(token) VALUES(?)').run(token);
      // The account has five unlocked primary slots, but never fills those slots with starter Basics.
      db.prepare('INSERT INTO profiles(account,name,starter_granted) VALUES(?,?,1)').run(token, 'EquipTest');
      db.prepare('INSERT INTO player_options(account,tag,enabled) VALUES(?,3,?)').run(token, enabled);
      const observed = await observedPage(browser, host.url, { storageState: { cookies: [], origins: [
        { origin: host.url, localStorage: [{ name: 'cp6_player_id', value: token }] },
      ] } });
      const { page } = observed;
      context = observed.context;
      for (let i = 0; i < 100; ++i) {
        const ready = (await readNativeUi(page)).find(x => x.text === 'Ready');
        if (ready) {
          await page.waitForTimeout(500);
          await page.mouse.move(ready.x, ready.y); await page.waitForTimeout(100);
          await page.mouse.click(ready.x, ready.y, { delay: 60 }); break;
        }
        await page.waitForTimeout(125);
      }
      await page.waitForTimeout(1400);
      assert.equal(await page.evaluate(() => Module.HEAPU8[5607840]), enabled, 'native setting loaded');
      assert.equal((await fetch(host.url + 'world/test/fixture?name=drop', { method: 'POST' })).status, 200);
      await page.mouse.move(640, 450); await page.waitForTimeout(500);
      const hasEmptySlots = async () => {
        const player = (await readCombatScene(page)).entities.find(e => e.player);
        assert.ok(player, 'native flower entered');
        assert.ok(player.equipment.slice(0, 5).every(s => s.type === 0), 'native primary slots are empty');
      };
      await hasEmptySlots();
      const pickups = () => db.prepare('SELECT count(*) n FROM pickup_operations WHERE account=?').get(token).n;
      for (let i = 0; i < 12 && !pickups(); ++i) {
        await page.mouse.move(1150, 450); await page.waitForTimeout(300);
        await page.mouse.move(640, 450); await page.waitForTimeout(120);
      }
      await page.waitForTimeout(1200);
      assert.equal(pickups(), 1, 'one real pickup transaction');
      assert.equal(db.prepare('SELECT count FROM inventory WHERE account=? AND type=1 AND rarity=1')
        .get(token)?.count, 1, 'Unusual Basic in inventory');
      assert.equal(db.prepare('SELECT count(*) n FROM equipment WHERE account=?').get(token).n, 0);
      await hasEmptySlots();
      assert.deepEqual(observed.errors, []); assert.deepEqual(observed.external, []);
    } finally {
      await context?.close(); db.close(); await host.close();
    }
  }
  console.log('Native client and durable equipment stay empty after actual pickup with either saved Equip drops value.');
} finally { await browser?.close(); await rm(temporary, { recursive: true, force: true }); }
