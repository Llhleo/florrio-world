// Smoke the public /admin/ layout through a loopback-only proxy, against the real
// native login and performance action. Never connect to a production save store.
import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { mkdtemp, rm } from 'node:fs/promises';
import http from 'node:http';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { launchBrowser } from './browser.mjs';
import { startWorldHost } from './serve.mjs';

const temp = await mkdtemp(path.join(tmpdir(), 'world-private-panel-'));
const credential = randomBytes(32).toString('hex');
process.env.WORLD_ADMIN_PORT = '0';
process.env.WORLD_ADMIN_TOKEN = credential;
let game, proxy, browser;
try {
  game = await startWorldHost({ database:path.join(temp, 'smoke.sqlite'),
    nativeBinary:process.env.WORLD_TEST_NATIVE_BINARY });
  const adminPort = /"event":"admin-listening","port":(\d+)/.exec(game.nativeLog)?.[1];
  assert.ok(adminPort);
  let origin;
  proxy = http.createServer((request, response) => {
    const {url, method, headers} = request;
    if (url !== '/admin/' && url !== '/admin/api') return response.writeHead(404).end();
    if (method === 'POST' && headers.origin !== origin) return response.writeHead(403).end();
    const host = '127.0.0.1:' + adminPort;
    const forwarded = {...headers, host};
    if (headers.origin) forwarded.origin = 'http://' + host;
    const upstream = http.request({hostname:'127.0.0.1', port:adminPort, method,
      path:url.slice('/admin'.length), headers:forwarded}, result => {
      response.writeHead(result.statusCode, result.headers);
      result.pipe(response);
    });
    upstream.on('error', () => response.writeHead(502).end());
    request.pipe(upstream);
  });
  await new Promise(resolve => proxy.listen(0, '127.0.0.1', resolve));
  origin = 'http://127.0.0.1:' + proxy.address().port;
  browser = await launchBrowser();
  const page = await browser.newPage({viewport:{width:428,height:926}});
  const errors = [], actions = [];
  page.on('pageerror', error => errors.push(error.message));
  page.on('request', request => {
    if (request.method() === 'POST' && request.url() === origin + '/admin/api')
      actions.push(request.postDataJSON().action);
  });
  await page.goto(origin + '/admin/');
  await page.locator('#status').filter({hasText:'请输入管理令牌'}).waitFor();
  assert.equal(await page.locator('#performance-settings').isVisible(), false);
  assert.ok(!actions.includes('performance'));
  await page.locator('#token').fill(credential);
  await page.locator('#login-form button').click();
  await page.locator('#perf-tick').filter({hasText:'ms'}).waitFor();
  await page.locator('#status').filter({hasText:'登录成功'}).waitFor();
  assert.equal(await page.locator('#perf-players').textContent(), '0 人');
  for (const width of [320, 428, 1280]) {
    await page.setViewportSize({width,height:900});
    assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth),
      'no horizontal clipping/overflow at width ' + width);
    await page.locator('a[href="#performance-settings"]').click();
    assert.ok(await page.locator('#performance-heading').isVisible());
  }
  // Observe a second real poll; unsupported platforms may legitimately have no CPU value.
  await page.waitForRequest(r => r.url() === origin + '/admin/api' &&
    r.postDataJSON().action === 'performance', {timeout:12000});
  await page.locator('#logout').click();
  await page.locator('#workspace').waitFor({state:'hidden'});
  const reads = actions.filter(a => a === 'performance').length;
  await new Promise(resolve => setTimeout(resolve, 5300));
  assert.equal(actions.filter(a => a === 'performance').length, reads, 'logout stops polling');
  assert.ok(reads >= 2 && reads <= 4);
  assert.deepEqual(errors, []);
  console.log('Private /admin/ dashboard: native login, bounded refresh, logout; widths 320/428/1280 passed.');
} finally {
  await browser?.close();
  if (proxy) { proxy.closeAllConnections(); await new Promise(resolve => proxy.close(resolve)); }
  await game?.close();
  await rm(temp, {recursive:true,force:true});
}
