// Presentation-only fixture: serve the real /admin/ document; all data are synthetic.
// Native auth/API integration is covered separately by admin-performance-test.mjs.
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import http from 'node:http';
import { test } from 'node:test';
import { launchBrowser } from '../tools/client/browser.mjs';

test('admin sections remain reachable while working on a phone or desktop', {timeout:45000}, async () => {
  const document = await readFile(new URL('../web/admin.html', import.meta.url));
  const responses = {
    catalog: {epoch:'layout-test', talentLimit:399, baseDropMultiplier:1,
      maps:['garden'], petals:[], mobs:[], rarities:['Common']},
    players:[],
    'list-mobs':[{name:'Ladybug',sid:'ladybug',type:1,rarity:0,slot:2,generation:1,
      world:'garden',x:10,y:20,birth:{source:'natural',area:'garden',x:8,y:18}}],
    performance:{playersInGame:3, windowSeconds:60, tick:{samples:20,overBudget:0,
      p50Ms:0.2,p95Ms:1,p99Ms:2,budgetMs:50},hostCpuPercent:12,cpuWindowMs:5000,
      memoryTotalKiB:4194304,memoryAvailableKiB:2097152},
  };
  const server = http.createServer(async (req,res) => {
    if (req.method === 'GET' && req.url === '/admin/')
      return res.writeHead(200,{'Content-Type':'text/html;charset=utf-8'}).end(document);
    if (req.method !== 'POST' || req.url !== '/admin/api') return res.writeHead(404).end();
    let body = '';
    for await (const part of req) body += part;
    const {action} = JSON.parse(body);
    if (!Object.hasOwn(responses,action)) return res.writeHead(400).end();
    res.writeHead(200,{'Content-Type':'application/json'}).end(JSON.stringify(responses[action]));
  });
  let browser;
  try {
    await new Promise(r => server.listen(0,'127.0.0.1',r));
    browser = await launchBrowser();
    const page = await browser.newPage({viewport:{width:428,height:926},locale:'zh-CN'});
    await page.goto('http://127.0.0.1:'+server.address().port+'/admin/');
    await page.locator('#live-mobs .mob-row').first().waitFor({state:'attached'});
    for (const [width,height] of [[320,650],[375,812],[428,926],[1280,900]]) {
      await page.setViewportSize({width,height});
      await page.locator('a[href="#notice-settings"]').click();
      await page.evaluate(() => window.scrollTo(0,document.documentElement.scrollHeight));
      const layout = await page.evaluate(() => {
        const box = s => document.querySelector(s).getBoundingClientRect();
        const nav = box('#workspace-nav'), last = box('#notice-form button');
        return {
          pageFits:document.documentElement.scrollWidth <= innerWidth,
          navVisible:[...document.querySelectorAll('#workspace-nav a')].every(a => {
            const r = a.getBoundingClientRect();
            return r.height >= 44 && r.left >= 0 && r.right <= innerWidth+1 &&
              r.top >= 0 && r.bottom <= innerHeight+1;
          }),
          actionClear:last.top >= 0 && last.bottom <= innerHeight+1 &&
            (last.right <= nav.left || last.left >= nav.right || last.bottom <= nav.top || last.top >= nav.bottom),
          metricColumns:getComputedStyle(document.querySelector('.metrics')).gridTemplateColumns.split(' ').length,
        };
      });
      assert.ok(layout.pageFits, 'page overflows at '+width);
      assert.ok(layout.navVisible, 'section navigation disappears or shrinks below 44px at '+width);
      assert.ok(layout.actionClear, 'last action obscured by navigation at '+width);
      if (width <= 428) assert.equal(layout.metricColumns,2,'compact mobile KPI columns at '+width);
    }
    await page.setViewportSize({width:428,height:926});
    await page.locator('a[href="#mob-settings"]').click();
    const row = page.locator('#live-mobs .mob-row').first();
    const check = () => row.evaluate(el => getComputedStyle(el,'::after').content);
    const before = await check();
    await row.click();
    assert.equal(await row.getAttribute('aria-pressed'),'true');
    assert.notEqual(await check(),before,'selection needs a visible cue beyond color');
    await page.setViewportSize({width:667,height:375});
    assert.notEqual(await page.locator('#workspace-nav').evaluate(el => getComputedStyle(el).position),
      'fixed','short viewports must recover the dock space');
  } finally {
    await browser?.close();
    server.closeAllConnections();
    await new Promise(r => server.close(r));
  }
});
