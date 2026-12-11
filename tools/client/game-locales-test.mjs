// Exercise the frozen canvas picker and its real login chat, not a mock menu.
// WORLD_BROWSER=/path/to/chrome node tools/client/game-locales-test.mjs
import assert from 'node:assert/strict';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { launchBrowser, observedPage } from './browser.mjs';
import { readNativeUi } from './native-ui.mjs';
import { startWorldHost } from './serve.mjs';

const cases = [
  ['en_US', 'Online: 1 | Your ID: #', 'Graphics settings'],
  ['zh_CN', '当前在线：1 人｜你的 ID：#', '图形设置'],
  ['zh_TW', '目前在線：1 人｜你的 ID：#', '圖形設定'],
  ['vi_VN', 'Đang trực tuyến: 1 | ID của bạn: #', 'Cài đặt đồ họa'],
  ['pt_BR', 'Online: 1 | Seu ID: #', 'Configurações gráficas'],
  ['ja_JP', 'オンライン：1人｜あなたの ID：#', 'グラフィック設定'],
  ['ru_RU', 'Онлайн: 1 | Ваш ID: #', 'Настройки графики'],
];
async function wait(page, predicate, arg) {
  const until = Date.now() + 14000;
  while (!(await page.evaluate(predicate, arg))) {
    if (Date.now() > until) throw Error('Timed out observing: ' + arg);
    await page.waitForTimeout(75);
  }
}
async function label(page, text) {
  const until = Date.now() + 14000;
  for (;;) {
    const labels = await readNativeUi(page);
    const found = labels.find(l => l.text === text);
    if (found) return found;
    if (Date.now() > until) throw Error('Missing native label: ' + text + '; saw ' + labels.map(l=>l.text).slice(-20));
    await page.waitForTimeout(60);
  }
}
async function click(page, x, y) {
  await page.mouse.move(x, y);
  await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
  await page.mouse.click(x, y, { delay: 60 });
}
async function clickLabel(page, text) {
  const l = await label(page, text);
  await click(page, l.x, l.y);
}
const temp = await mkdtemp(path.join(tmpdir(), 'florr-locale-test-'));
const host = await startWorldHost({ database: path.join(temp, 'synthetic.sqlite'),
  nativeBinary: process.env.WORLD_LOCALE_TEST_HOST || path.resolve('build/world/native/world_host_dev') });
const browser = await launchBrowser();
try {
  const menus = new Map();
  for (const [code] of cases) {
    const source = await readFile(new URL('../../reference/2026-12-04/embedded/i18n/' + code + '/ui.txt', import.meta.url), 'utf8');
    menus.set(code, Object.fromEntries(source.split(/\r?\n/).map(line => {
      const split = line.indexOf('='); return [line.slice(0, split), line.slice(split + 1)];
    })));
  }
  // Real localStorage state from the frozen menu. Each guest is synthetic and
  // the OS remains English for every explicit language (including both Chinese variants).
  for (const [i, [code, welcome, graphics]] of cases.entries()) {
    const o = await observedPage(browser, host.url);
    try {
      const p = o.page;
      await clickLabel(p, 'Play as guest');
      await label(p, 'Ready');
      await click(p, 26, 26); // Native gear icon at the fixed test viewport.
      await label(p, 'Language');
      await p.waitForTimeout(650); // Wait for the native panel's slide-in hitboxes.
      const row = await label(p, 'Language');
      await click(p, 350, row.y);
      await p.waitForTimeout(300);
      for (const dictionary of menus.values()) await label(p, dictionary['UI/Language/Name']);
      await label(p, 'Automatic');
      const target = menus.get(code)['UI/Language/Name'];
      let option = await label(p, target);
      if (option.y > row.y + 80) {
        // The original canvas submits clipped labels too; scroll its actual
        // dropdown viewport before clicking instead of hitting a row behind it.
        await p.mouse.move(280, row.y + 56);
        await p.mouse.wheel(0, 300);
        await p.waitForTimeout(400);
        option = await label(p, target);
        assert.ok(option.y < row.y + 84, target + ' is still below the menu viewport');
      }
      await click(p, 300, option.y); // Use clear space on the same native option row.
      await wait(p, v => localStorage.getItem('florrio_lang') === v, code);
      await p.reload();
      const dict = menus.get(code);
      await wait(p, lang=>document.documentElement.lang===lang, code.replace('_','-'));
      // A reload may return to the guest entry screen before the title.
      const ready = dict['UI/Title/Ready'], guest = dict['UI/Login/PlayAsGuest'];
      await wait(p, v=>window.__worldProbe?.labels.some(l=>v.includes(l)), [ready,guest]);
      if ((await readNativeUi(p)).some(l=>l.text===guest)) await clickLabel(p, guest);
      await clickLabel(p, ready);
      const welcomeWithId = welcome + (i+1);
      await wait(p, s=>window.__worldProbe.labels.some(l=>l.includes(s)), welcomeWithId);
      assert.deepEqual(o.errors, []); assert.deepEqual(o.external, []);
      await p.goto(new URL('graphics',host.url).href);
      assert.equal(await p.locator('html').getAttribute('lang'), code.replace('_','-'));
      assert.equal(await p.locator('h1').textContent(), graphics);
      await p.locator('#particles').check();
      assert.equal(await p.evaluate(()=>localStorage.getItem('world_hide_rare_petal_particles')), '1');
      assert.ok((await p.locator('#status').textContent()).length);
      console.log(code + ': native picker → restart → real native welcome and localized graphics OK');
    } finally { await o.context.close(); }
  }
} finally { await browser.close(); await host.close(); await rm(temp, { recursive:true, force:true }); }
