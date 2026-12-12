// End-to-end local smoke: a synthetic player in the frozen client, a separate
// admin browser context and an ephemeral native host. No production endpoints.
import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { launchBrowser, observedPage } from './browser.mjs';
import { readNativeUi } from './native-ui.mjs';
import { startWorldHost } from './serve.mjs';

const temp = await mkdtemp(path.join(tmpdir(), 'local-notice-ui-'));
const credential = randomBytes(32).toString('hex');
process.env.WORLD_ADMIN_PORT = '0';
process.env.WORLD_ADMIN_TOKEN = credential;
let game, browser, adminBrowser;
try {
  game = await startWorldHost({database:path.join(temp, 'synthetic.sqlite'), guestEntry:false,
    nativeBinary:process.env.WORLD_TEST_NATIVE_BINARY});
  const port = /"event":"admin-listening","port":(\d+)/.exec(game.nativeLog)[1];
  browser = await launchBrowser();
  const observed = await observedPage(browser, game.url);
  const player = observed.page;
  const until = async (read, description) => {
    const deadline = Date.now() + 18000;
    while (Date.now() < deadline) {
      if (await read()) return;
      await player.waitForTimeout(75);
    }
    throw new Error('Missing in original client: ' + description);
  };
  const clickLabel = async text => {
    await until(() => player.evaluate(t => window.__worldNativeUi?.rendered.has(t), text), text);
    const label = (await readNativeUi(player, 5000)).find(l => l.text === text);
    assert.ok(label, 'Expected active game button: ' + text);
    await player.mouse.move(label.x, label.y);
    await player.waitForTimeout(120);
    await player.mouse.click(label.x, label.y, {delay:60});
  };
  await clickLabel('Play as guest');
  await clickLabel('Ready');
  await until(() => player.evaluate(() => window.__worldProbe.labels.some(t => /^Lvl /.test(t))), 'level HUD');
  const text = 'Local notice 中文';
  await player.evaluate(text => {
    window.__noticeColors = [];
    const original = CanvasRenderingContext2D.prototype.fillText;
    CanvasRenderingContext2D.prototype.fillText = function (drawn, ...rest) {
      if (String(drawn) === text) window.__noticeColors.push(this.fillStyle);
      return original.call(this, drawn, ...rest);
    };
  }, text);
  adminBrowser = await launchBrowser();
  const admin = await adminBrowser.newPage({viewport:{width:360,height:800}});
  const adminErrors = [];
  admin.on('pageerror', e => adminErrors.push(e.message));
  await admin.goto('http://127.0.0.1:' + port);
  assert.equal(await admin.locator('#notice-form').isVisible(), false);
  await admin.locator('#token').fill(credential);
  await admin.locator('#login-form button').click();
  await admin.locator('#status').filter({hasText:'登录成功'}).waitFor();
  await admin.locator('a[href="#notice-settings"]').click();
  const form = admin.locator('#notice-form'), message = form.locator('textarea');
  await message.fill('中'.repeat(171));
  assert.equal(await form.evaluate(f => f.checkValidity()), false);
  assert.deepEqual(adminErrors, []);
  assert.equal((await message.inputValue()).length, 171);
  assert.match(await admin.locator('#notice-size').textContent(), /^513 \/ 512/);
  await message.fill(text);
  await admin.locator('#notice-hex').fill('#12abef');
  assert.equal(await admin.locator('#notice-color').inputValue(), '#12abef');
  assert.equal(await admin.locator('#notice-preview').textContent(), text);
  assert.equal(await form.evaluate(f => f.checkValidity()), true);
  admin.once('dialog', d => d.dismiss());
  await form.locator('button').click();
  await admin.locator('#status').filter({hasText:'已取消操作'}).waitFor();
  assert.equal(await message.inputValue(), text);
  admin.once('dialog', d => d.accept());
  await form.locator('button').click();
  await admin.locator('#status').filter({hasText:'公告已发送给 1 名在线玩家'}).waitFor();
  assert.equal(await message.inputValue(), '');
  await until(() => player.evaluate(() => window.__noticeColors.includes('#12abef')), 'notice RGB');
  assert.deepEqual(observed.errors, []);
  console.log('Verified isolated admin login, UTF-8 budget, preview, cancel/send and original canvas RGB.');
} finally {
  await adminBrowser?.close();
  await browser?.close();
  await game?.close();
  await rm(temp, {recursive:true,force:true});
}
