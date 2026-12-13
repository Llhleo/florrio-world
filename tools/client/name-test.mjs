import assert from 'node:assert/strict';
import path from 'node:path';
import { DatabaseSync } from 'node:sqlite';
import { mkdir, mkdtemp, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { startWorldHost } from './serve.mjs';
import { launchBrowser, observedPage } from './browser.mjs';
import { readNativeUi } from './native-ui.mjs';
import { readWorld } from './world-observation.mjs';

// Exercise the actual first-entry dialog at starting XP, then reopen the same
// browser identity and verify the server rejects a duplicate on a second one.
const output = path.resolve(process.env.WORLD_NAME_OUTPUT || 'reports/local/name');
await mkdir(output, { recursive: true });
const temporary = await mkdtemp(path.join(tmpdir(), 'world-name-'));
const database = path.join(temporary, 'guests.sqlite');
let host, browser;
const reports = [];
const until = async (read, predicate, description) => {
  const deadline = Date.now() + 12000;
  let value;
  do {
    value = await read();
    if (predicate(value)) return value;
    await new Promise((resolve) => setTimeout(resolve, 40));
  } while (Date.now() < deadline);
  throw new Error(`${description}: ${JSON.stringify(value)}`);
};
const labels = async (observed) => (await readNativeUi(observed.page)).map(label => label.text);
const drawnLabels = (observed) => observed.page.evaluate(() => window.__worldProbe.labels);
// Observe the permanent in-game bar, not cached/off-screen text or a
// still-fading title: its own name is horizontally aligned with Lvl.
async function assertHudName(observed, nickname, number) {
  const visible = await readNativeUi(observed.page, 220);
  const level = visible.find(label => /^Lvl \d+$/.test(label.text));
  assert.ok(level, 'original in-game level bar visible');
  const inBar = visible.filter(label => label.y < level.y &&
    level.y - label.y < 50 && Math.abs(label.x - level.x) < 4);
  assert.ok(inBar.some(label => label.text === nickname) &&
    !inBar.some(label => label.text.includes('#' + number)),
    'left HUD must show the permanent nickname without the public number: ' +
      JSON.stringify(inBar.map(label => label.text)));
}
const assertClean = (observed) => {
  assert.deepEqual(observed.errors, [], 'original runtime errors');
  assert.deepEqual(observed.external, [], 'unexpected external requests');
};
function withDatabase(action) {
  const db = new DatabaseSync(database);
  try {
    db.exec('PRAGMA busy_timeout=2500');
    return action(db);
  } finally {
    db.close();
  }
}
const storedName = (token) => withDatabase((db) =>
  db.prepare('SELECT name FROM profiles WHERE account=?').get(token)?.name ?? '');
async function createAccount() {
  const observed = await observedPage(browser, host.url);
  await until(() => labels(observed), (value) =>
    value.includes('This pretty little flower is called...'), 'first-visit ID dialog');
  const exposed = await drawnLabels(observed);
  assert.ok(!exposed.includes('Sign in with Apple') && !exposed.includes('Sign in with Discord'));
  const token = await observed.page.evaluate(() => localStorage.getItem('cp6_player_id'));
  assert.match(token, /^[0-9a-f]{64}$/, 'guest token');
  const storageState = await observed.context.storageState();
  return { token, storageState, observed };
}
async function openTitle(account) {
  return observedPage(browser, host.url, { storageState: account.storageState });
}
async function submitName(observed, nickname) {
  await until(() => labels(observed), (value) =>
    value.includes('This pretty little flower is called...'), 'original nickname dialog');
  await observed.page.keyboard.type(nickname);
  await observed.page.waitForTimeout(200);
  const submit = (await readNativeUi(observed.page)).find(label => label.text === 'OK');
  assert.ok(submit, 'original ID confirmation button');
  await observed.page.mouse.move(submit.x, submit.y);
  await observed.page.mouse.click(submit.x, submit.y, { delay: 60 });
}
try {
  host = await startWorldHost({
    guestEntry: true,
    quickStartMaps: true,
    database,
  });
  browser = await launchBrowser();

  const first = await createAccount();
  let observed = first.observed;
  await submitName(observed, 'Petal_1');
  const mainMaps = ['Garden', 'Desert', 'Ocean', 'Jungle', 'Hel'];
  await until(() => labels(observed), value => value.includes('Ready') &&
    mainMaps.every(map => value.includes(map)), 'native home map shortcuts');
  const visited = withDatabase(db => db.prepare(
    'SELECT map_id FROM visited_maps WHERE account=? ORDER BY map_id').all(first.token));
  assert.ok(visited.every(row => row.map_id === 'garden'), 'a shortcut does not mark a map visited');
  // The native profile-to-title transition animates these hit targets.
  await observed.page.waitForTimeout(500);
  const hel = (await readNativeUi(observed.page)).find(label => label.text === 'Hel');
  await observed.page.mouse.move(hel.x, hel.y);
  await observed.page.waitForTimeout(80);
  await observed.page.mouse.click(hel.x, hel.y, { delay: 60 });
  await until(() => readWorld(observed.page), world => world.mapType === 16 && world.viewFlags === 4,
    'Hel shortcut opens the native Hel region, not the discovery group or Ant Hell');
  await observed.page.waitForTimeout(500);
  const ocean = (await readNativeUi(observed.page)).find(label => label.text === 'Ocean');
  await observed.page.mouse.move(ocean.x, ocean.y);
  await observed.page.evaluate(() => new Promise(resolve =>
    requestAnimationFrame(() => requestAnimationFrame(resolve))));
  await observed.page.mouse.click(ocean.x, ocean.y, { delay: 60 });
  await until(() => readWorld(observed.page), world => world.mapType === 3 && world.viewFlags === 4,
    'Ocean shortcut sets the destination before Ready');
  await until(() => labels(observed), value => value.includes('Ready'), 'named player can continue');
  const ready = (await readNativeUi(observed.page)).find(label => label.text === 'Ready');
  if (ready) {
    await observed.page.mouse.move(ready.x, ready.y);
    await observed.page.evaluate(() => new Promise(resolve =>
      requestAnimationFrame(() => requestAnimationFrame(resolve))));
    await observed.page.mouse.click(ready.x, ready.y, { delay: 60 });
  }
  await until(() => labels(observed), (value) =>
    value.includes('Petal_1') && value.some((label) => label.startsWith('Lvl ')), 'nickname HUD');
  await observed.page.waitForTimeout(2500);
  const number = withDatabase(db =>
    db.prepare('SELECT rowid AS id FROM guests WHERE token=?').get(first.token).id);
  await assertHudName(observed, 'Petal_1', number);
  assert.ok((await drawnLabels(observed)).some(label => label.includes('ID') && label.includes('#' + number)),
    'private login feed keeps the public number');
  assert.equal(storedName(first.token), 'Petal_1');
  await observed.page.screenshot({ path: path.join(output, 'accepted-ingame.png') });
  assertClean(observed);
  reports.push({ account: 'first', nickname: 'Petal_1', stored: true });
  await observed.context.close();

  // The same profile must reopen on the title with the permanent nickname and
  // no second prompt.
  observed = await openTitle(first);
  const restored = await until(() => labels(observed), (value) =>
    value.includes('Petal_1') && value.includes('Ready'), 'restored title nickname');
  assert.ok(!restored.includes('This pretty little flower is called...'),
    'a committed nickname must not prompt again');
  await observed.page.screenshot({ path: path.join(output, 'restored-title.png') });
  assertClean(observed);
  reports.push({ account: 'first', title: 'Petal_1', prompted: false });
  await observed.context.close();

  // A second account cannot take the same permanent nickname (NOCASE). The
  // original dialog queues Ready optimistically; the host acknowledges it but
  // does not persist the duplicate, and the notice carries the reason.
  const second = await createAccount();
  observed = second.observed;
  await submitName(observed, 'petal_1');
  // Observe the rejection in the client's own cached text. The visible title
  // and database checks below prove that it did not enter the world or persist
  // the name while the original nickname dialog remains open.
  await until(() => drawnLabels(observed), (value) =>
    value.includes('Nickname already taken.'), 'duplicate nickname notice');
  await observed.page.waitForTimeout(2500);
  assert.equal(storedName(second.token), '');
  assert.ok(!(await labels(observed)).some(label => /^Lvl /.test(label)),
    'a rejected nickname must not enter the HUD: ' + JSON.stringify(await labels(observed)));
  await observed.page.screenshot({ path: path.join(output, 'duplicate-rejected.png') });
  assertClean(observed);
  reports.push({ account: 'second', nickname: 'petal_1', stored: false, reason: 'name-taken' });
  await observed.context.close();

  // A rejected name leaves the profile unset, so the next title still asks for
  // one instead of silently keeping a name the server did not commit.
  observed = await openTitle(second);
  await until(() => labels(observed), (value) =>
    value.includes('This pretty little flower is called...'), 'second nickname prompt');
  await observed.page.screenshot({ path: path.join(output, 'duplicate-retry-title.png') });
  reports.push({ account: 'second', promptedAgain: true });

  assertClean(observed);
  await writeFile(path.join(output, 'report.json'),
    JSON.stringify({ result: 'pass', reports }, null, 2) + '\n');
  console.log(JSON.stringify({ result: 'pass', output, accounts: reports.length }));
} catch (error) {
  await writeFile(path.join(output, 'failure.json'),
    JSON.stringify({ error: String(error), reports }, null, 2) + '\n');
  throw error;
} finally {
  await browser?.close();
  await host?.close();
  await rm(temporary, { recursive: true, force: true });
}
