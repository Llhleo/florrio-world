import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { test } from 'node:test';
import { launchBrowser } from '../tools/client/browser.mjs';
import { startWorldHost } from '../tools/client/serve.mjs';

test('admin can change and review the live loot rate on a narrow screen', { timeout:60000 }, async () => {
  const directory = await mkdtemp(path.join(tmpdir(), 'florr-admin-drop-ui-'));
  const secret = randomBytes(32).toString('hex');
  process.env.WORLD_ADMIN_PORT = '0';
  process.env.WORLD_ADMIN_TOKEN = secret;
  let host, browser;
  try {
    host = await startWorldHost({database:path.join(directory,'guest.sqlite'),
      nativeBinary:process.env.WORLD_TEST_NATIVE_BINARY});
    const port = /"event":"admin-listening","port":(\d+)/.exec(host.nativeLog)?.[1];
    assert.ok(port);
    browser = await launchBrowser();
    const page = await browser.newPage({viewport:{width:375,height:812}});
    await page.goto(`http://127.0.0.1:${port}/`);
    await page.locator('#token').fill(secret);
    await page.locator('#login-form button').click();
    const rate = page.locator('#drop-multiplier');
    await rate.waitFor({state:'visible'});
    assert.equal(await rate.inputValue(),'1');
    assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
    await rate.fill('7');
    await page.locator('#drop-multiplier-form button').click();
    await page.locator('#status').filter({hasText:'已保存基础掉落倍率 7 倍'}).waitFor();
    await page.reload();
    await rate.waitFor({state:'visible'});
    assert.equal(await rate.inputValue(),'7');
    assert.equal(await page.locator('#talent-limit').inputValue(),'399');
  } finally {
    await browser?.close();
    await host?.close();
    await rm(directory,{recursive:true,force:true});
  }
});
