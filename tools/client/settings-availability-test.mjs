// Browser regression for the original canvas, not strings in the localization catalogue.
// All players, storage, and connections in this test are disposable and loopback-only.
import assert from 'node:assert/strict';
import { startWorldHost } from './serve.mjs';
import { launchBrowser, observedPage } from './browser.mjs';
import { readNativeUi } from './native-ui.mjs';

let host, browser;
try {
  host = await startWorldHost({
    guestEntry: true, quickStartMaps: true, database: ':memory:',
    nativeBinary: process.env.WORLD_TEST_NATIVE_BINARY,
  });
  browser = await launchBrowser();
  const { page, errors, external } = await observedPage(browser, host.url);
  const visible = () => readNativeUi(page, 350);
  const waitForLabel = async text => {
    const end = Date.now() + 10000;
    for (;;) {
      const label = (await visible()).find(x => x.text === text);
      if (label) return label;
      if (Date.now() > end) throw new Error('Native label not found: ' + text);
      await page.waitForTimeout(50);
    }
  };
  const click = async (x, y) => {
    await page.mouse.move(x, y);
    await page.waitForTimeout(100);
    await page.mouse.click(x, y, { delay: 65 });
    await page.waitForTimeout(600);
  };
  const clickLabel = async text => {
    const { x, y } = await waitForLabel(text);
    await click(x, y);
  };
  const flags = () => page.evaluate(() => ({
    realm: localStorage.getItem('florrio_realm'),
    autoJoin: Module.HEAPU8[5607858], invitations: Module.HEAPU8[5607862],
    hidePetals: Module.HEAPU8[5607868], equipDrops: Module.HEAPU8[5607840],
  }));
  await waitForLabel('This pretty little flower is called...');
  await page.keyboard.type('SettingTest');
  await clickLabel('OK');
  await waitForLabel('Ready');
  await click(27, 27); // settings gear in the fixed 1280×900 desktop test viewport
  await waitForLabel('Language');
  await waitForLabel('Hide other petals');
  const names = (await visible()).map(x => x.text);
  for (const absent of ['Realm', 'Auto-join squads', 'Receive squad invites', 'Equip drops'])
    assert.ok(!names.includes(absent), absent + ' must not be presented as a working option');
  const original = await flags();
  // Old control hit regions in this same viewport, captured on the unmodified build.
  // Hidden controls must not intercept input, switch realms, or send changed preferences.
  await click(122, 216); await click(53, 258); await click(53, 296); await click(53, 371);
  assert.deepEqual(await flags(), original);
  const { y } = await waitForLabel('Hide other petals');
  await click(53, y);
  assert.equal((await flags()).hidePetals, 1 - original.hidePetals);
  await clickLabel('Graphics');
  for (const s of ['Quality','Show damage numbers','Screen shake','Live icons']) await waitForLabel(s);
  await clickLabel('Controls');
  for (const s of ['Keyboard movement','Movement helper','Search petals when opening inventory',
    'Invert attack button','Invert defend button','Auto-save loadout']) await waitForLabel(s);
  await clickLabel('Credits');
  await waitForLabel('Privacy Policy'); await waitForLabel('Terms of Service');
  assert.deepEqual(errors, []); assert.deepEqual(external, []);
  console.log('Frozen settings: four unavailable rows and stale hit targets disabled; other tabs and adjacent toggle preserved.');
} finally { await browser?.close(); await host?.close(); }
