// Two independent original canvases, using only synthetic accounts in a loopback DEV world.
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

const temporary = await mkdtemp(path.join(tmpdir(), 'world-peer-petals-'));
const database = path.join(temporary, 'guests.sqlite');
let host, browser, db;
async function until(page, read, message) {
  const end = Date.now() + 14000;
  for (;;) {
    const value = await read();
    if (value) return value;
    assert.ok(Date.now() < end, message);
    await page.waitForTimeout(100);
  }
}
const label = (page, name) => until(page, async () =>
  (await readNativeUi(page)).find(x => x.text === name), 'Missing native label: ' + name);
async function click(page, x, y) {
  await page.mouse.move(x, y);
  await page.waitForTimeout(125);
  await page.mouse.click(x, y, { delay: 65 });
  await page.waitForTimeout(380);
}
async function start(token) {
  const o = await observedPage(browser, host.url, { storageState: { cookies: [], origins: [
    { origin: host.url, localStorage: [{ name: 'cp6_player_id', value: token }] },
  ] } });
  const ready = await label(o.page, 'Ready');
  await click(o.page, ready.x, ready.y);
  await o.page.mouse.move(640, 450);
  await until(o.page, async () => (await readCombatScene(o.page)).entities.some(e => e.player),
    'Ready did not enter the native world');
  return o;
}
async function assertScene(page, peerCount, ownType, peerType, ownCount, message) {
  await until(page, async () => {
    const { entities } = await readCombatScene(page);
    const players = entities.filter(e => e.player);
    const own = players.find(e => e.equipment[0].type === ownType);
    const peer = players.find(e => e.equipment[0].type === peerType);
    return own && peer && players.length === 2 &&
      entities.filter(e => e.petal?.owner === own.handle).length === ownCount &&
      entities.filter(e => e.petal?.owner === peer.handle).length === peerCount;
  }, message);
}
function rosePixels(page) {
  return page.evaluate(() => {
    const canvas = document.querySelector('#canvas');
    // Moving the mouse to the settings gear can move the viewer briefly.
    // Sample the whole playfield, excluding the top HUD and bottom loadout/chat.
    const { data } = canvas.getContext('2d').getImageData(
      0, 140, canvas.width, canvas.height - 300);
    let total = 0;
    for (let i = 0; i < data.length; i += 4)
      if (data[i] === 255 && data[i + 1] === 148 && data[i + 2] === 201) ++total;
    return total;
  });
}
try {
  host = await startWorldHost({ database, guestEntry: true, throttleIdle: true,
    nativeBinary: process.env.WORLD_TEST_DEV_BINARY || path.resolve('build/world/native/world_host_dev') });
  db = new DatabaseSync(database);
  browser = await launchBrowser();
  const seed = (name, type, count) => {
    const token = randomBytes(32).toString('hex');
    db.prepare('INSERT INTO guests(token) VALUES(?)').run(token);
    db.prepare('INSERT INTO profiles(account,name,starter_granted) VALUES(?,?,1)').run(token, name);
    for (let slot = 0; slot < count; ++slot)
      db.prepare('INSERT INTO equipment(account,slot,type,rarity) VALUES(?,?,?,0)').run(token, slot, type);
    return token;
  };
  const viewerToken = seed('ViewerTest', 1, 2);
  const peerToken = seed('PeerTest', 5, 3);
  const viewer = await start(viewerToken);
  const peer = await start(peerToken);
  const { page } = viewer;
  const fixture = await fetch(host.url + 'world/test/fixture?name=empty', { method: 'POST' });
  assert.equal(fixture.status, 200);
  const assertViewer = count => assertScene(page, count, 1, 5, 2, 'Viewer: expected ' + count + ' peer petals and two own');
  const assertPeer = () => assertScene(peer.page, 2, 5, 1, 3, 'Peer: own or other petals unexpectedly changed');
  await assertViewer(3);
  await assertPeer();
  await until(page, async () => (await rosePixels(page)) > 25, 'No peer Rose pixels before enabling');
  const set = async enabled => {
    await click(page, 27, 27);
    const row = await label(page, 'Hide other petals');
    await page.waitForTimeout(300);
    await click(page, 53, row.y);
    await until(page, () => db.prepare('SELECT enabled FROM player_options WHERE account=? AND tag=11')
      .get(viewerToken)?.enabled === Number(enabled), 'Native checkbox did not save preference');
    await click(page, 27, 27);
    await page.mouse.move(640, 450);
    await until(page, async () => !(await readNativeUi(page, 250)).some(x =>
      x.text === 'Hide other petals'), 'Native settings panel did not close');
  };
  await set(true);
  await assertViewer(0);
  await assertPeer();
  await until(page, async () => (await rosePixels(page)) === 0, 'Rose pixels remained after enabling');
  await set(false);
  await assertViewer(3);
  await until(page, async () => (await rosePixels(page)) > 25, 'Rose pixels did not return after disabling');
  await set(true);
  await viewer.context.close();
  const fresh = await start(viewerToken);
  await assertScene(fresh.page, 0, 1, 5, 2, 'Fresh Ready projection leaked hidden petals');
  for (const o of [viewer, peer, fresh]) {
    assert.deepEqual(o.errors, []); assert.deepEqual(o.external, []);
  }
  console.log('Native settings checkbox: Rose pixels show → hide → show; own petals and peer unchanged; fresh load honors preference.');
} finally {
  await browser?.close();
  db?.close();
  await host?.close();
  await rm(temporary, { recursive: true, force: true });
}
