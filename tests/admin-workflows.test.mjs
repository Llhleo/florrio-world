import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { createServer } from 'node:http';
import { test } from 'node:test';
import { launchBrowser } from '../tools/client/browser.mjs';

// Exercise the shipped /admin/ page. A loopback-only fixture makes slot reuse, map
// changes, 409s and multi-page player lists deterministic without touching a save.
async function setup(t) {
  const html = await readFile(new URL('../web/admin.html', import.meta.url));
  const mob = (slot, generation, name, rarity, source='natural', world='g1') => ({
    slot, generation, world, name, rarity, type:1, sid:name.toLowerCase(), x:2, y:3,
    birth:{source, area:'west', x:8, y:9},
  });
  const f = {mob, rows:[mob(1,1,'Ant',1), mob(2,4,'Bee',1,'admin'), mob(3,3,'Ant',0)],
    players:Array.from({length:103},(_,i)=>({id:String(i+1),name:'Guest '+(i+1)})), removed:[], batches:[]};
  const server = createServer(async (req,res) => {
    if (req.url === '/admin/') {res.setHeader('Content-Type','text/html;charset=utf-8');return res.end(html);}
    if (req.url !== '/admin/api') {res.writeHead(404); return res.end();}
    const chunks=[]; for await(const part of req) chunks.push(part);
    const q = JSON.parse(Buffer.concat(chunks).toString());
    const send = (x,status=200) => {res.writeHead(status,{'Content-Type':'application/json'});res.end(JSON.stringify(x));};
    switch(q.action) {
      case 'catalog': return send({epoch:'test',rarities:['Common','Ultra'],maps:['garden','desert'],petals:[],mobs:[],talentLimit:399,baseDropMultiplier:1});
      case 'players': return send(f.players.slice(Number(q.after),Number(q.after)+100));
      case 'performance': return send({tick:{},playersInGame:0,windowSeconds:60});
      case 'list-mobs': return f.failList ? send({error:'mock-read-failure'},503) : send(f.rows);
      case 'remove-mobs':
        f.removed.push(q);
        if(f.rejectRemove) return send({error:'stale-mob-selection'},409);
        f.rows=f.rows.filter(m=>!q.mobs.some(h=>m.world===q.world && m.slot===h.slot && m.generation===h.generation));
        return send({removed:q.mobs.length});
      case 'unlock-all-talents': case 'unlock-players':
        f.batches.push(q);return send({players:q.players.length,variants:1000});
      default: return send({error:'unexpected-'+q.action},400);
    }
  });
  let browser;
  t.after(async ()=>{
    try { await browser?.close(); }
    finally {
      server.closeAllConnections();
      await new Promise(resolve=>server.close(resolve));
    }
  });
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
  browser=await launchBrowser();
  const page=await browser.newPage({viewport:{width:390,height:844}});
  page.setDefaultTimeout(2500);
  await page.goto('http://127.0.0.1:'+server.address().port+'/admin/');
  const status=page.locator('#status');
  await status.filter({hasText:'已恢复管理登录'}).waitFor();
  return {page,status,f};
}

test('mob filtering combines terms in any order across source, rarity, SID and handle', async t=>{
  const {page}=await setup(t);
  const filter=page.locator('#mob-filter'), rows=page.locator('#live-mobs button');
  await filter.fill(' ULTRA   自然   ant ');
  assert.equal(await rows.count(),1);
  assert.match(await rows.first().innerText(),/#1:1/);
  await rows.first().click();
  await filter.fill('管理员 #2:4');
  assert.equal(await rows.count(),1);
  assert.match(await page.locator('#mob-selected-count').innerText(),/隐藏的 1 只/);
  await filter.fill('nonexistent');
  assert.equal(await rows.count(),0);
  await filter.fill('');
  assert.equal(await rows.count(),3);
  assert.equal(await page.locator('#live-mobs [aria-pressed=true]').count(),1);
});

test('refresh retains only exact selected instances, prevents stale deletes, isolates maps',async t=>{
  const {page,status,f}=await setup(t);
  const rows=page.locator('#live-mobs button'), chosen=page.locator('#mob-selected-count'),
    refresh=page.locator('#refresh-mobs'), remove=page.locator('#remove-mob');
  await rows.nth(0).click(); await rows.nth(1).click();
  f.rows=[f.mob(1,2,'Ant',1),f.rows[1],f.rows[2]];
  await refresh.click(); await status.filter({hasText:'已加载'}).waitFor();
  assert.match(await chosen.innerText(),/已选 1 只/);
  assert.equal(await rows.nth(0).getAttribute('aria-pressed'),'false');
  assert.equal(await rows.nth(1).getAttribute('aria-pressed'),'true');
  f.failList=true;
  await refresh.click(); await status.filter({hasText:'失败'}).waitFor();
  assert.equal(await remove.isDisabled(),true);
  assert.match(await chosen.innerText(),/已选 1 只/);
  assert.equal(await rows.count(),3);
  f.failList=false;
  await refresh.click(); await status.filter({hasText:'已加载'}).waitFor();
  assert.equal(await remove.isEnabled(),true);
  f.rejectRemove=true; f.rows=f.rows.slice(0,1);
  page.once('dialog',d=>d.accept());
  await remove.click(); await status.filter({hasText:'本次未删除'}).waitFor();
  assert.equal(f.removed.length,1);
  assert.equal(await remove.isDisabled(),true);
  assert.equal(await rows.count(),1);
  await rows.first().click();
  f.rows=[f.mob(1,2,'Ant',1,'natural','d1')];
  await page.locator('#map').selectOption('desert');await status.filter({hasText:'已加载'}).waitFor();
  assert.equal(await remove.isDisabled(),true);
  assert.equal(await rows.first().getAttribute('aria-pressed'),'false');
});

test('hidden selection is explicit in confirmation and only confirmed handles get posted', async t=>{
  const {page,status,f}=await setup(t);
  const rows=page.locator('#live-mobs button'), remove=page.locator('#remove-mob');
  await rows.nth(0).click();await rows.nth(1).click();
  await page.locator('#mob-filter').fill('自然');
  let confirmation;
  page.once('dialog',async d=>{confirmation=d.message();await d.dismiss();});
  await remove.click(); await status.filter({hasText:'已取消'}).waitFor();
  assert.match(confirmation,/garden/); assert.match(confirmation,/2 只/);assert.match(confirmation,/隐藏的 1 只/);
  assert.equal(f.removed.length,0);
  page.once('dialog',d=>d.accept());
  await remove.click(); await status.filter({hasText:'已删除 2 / 2'}).waitFor();
  assert.equal(f.removed.length,1);
  assert.deepEqual(f.removed[0],{action:'remove-mobs',epoch:'test',map:'garden',world:'g1',
    mobs:[{slot:1,generation:1},{slot:2,generation:4}]});
  assert.equal(await remove.isDisabled(),true);
  assert.deepEqual(f.rows.map(m=>m.slot),[3]);
});

test('failed map switch immediately discards old rows and never re-arms an old-world handle', async t=>{
  const {page,status,f}=await setup(t), rows=page.locator('#live-mobs button'),
    remove=page.locator('#remove-mob'), refresh=page.locator('#refresh-mobs');
  await rows.first().click();f.failList=true;
  await page.locator('#map').selectOption('desert');await status.filter({hasText:'失败'}).waitFor();
  assert.equal(await rows.count(),0);
  assert.equal(await remove.isDisabled(),true);
  f.failList=false;f.rows=[f.mob(1,1,'Ant',1,'natural','d1')];
  await refresh.click();await status.filter({hasText:'已加载'}).waitFor();
  assert.equal(await rows.first().getAttribute('aria-pressed'),'false');
  await rows.first().click();
  f.rows=[f.mob(1,1,'Ant',1,'natural','d2')]; // same slot AND generation, replacement map instance
  await refresh.click();await status.filter({hasText:'已移除 1 个失效选择'}).waitFor();
  assert.equal(await remove.isDisabled(),true);
});

test('bulk player selection caps each batch and distinguishes filling talents in confirmation',async t=>{
  const {page,status,f}=await setup(t);
  await page.locator('#next-players').click();
  await status.filter({hasText:'已加载 3 名玩家'}).waitFor();
  await page.locator('#player-settings details').filter({has:page.locator('#bulk-players')}).locator('summary').click();
  const boxes=page.locator('#bulk-players input'), unlock=page.locator('#unlock-players');
  await boxes.last().check();
  await page.locator('#select-players').click();
  assert.equal(await page.locator('#bulk-players input:checked').count(),100);
  assert.equal(await boxes.last().isChecked(),true);
  assert.equal(await unlock.isEnabled(),true);
  assert.equal(await boxes.nth(99).isDisabled(),true);
  await boxes.first().uncheck();
  assert.equal(await boxes.nth(99).isEnabled(),true);
  await page.locator('#clear-selection').click();
  await boxes.last().check();await page.locator('#fill-talents').check();
  let confirmation;
  page.once('dialog',async d=>{confirmation=d.message();await d.dismiss();});
  await unlock.click(); await status.filter({hasText:'已取消'}).waitFor();
  assert.match(confirmation,/点满.*天赋/);assert.match(confirmation,/#103/);assert.equal(f.batches.length,0);
  page.once('dialog',d=>d.accept());
  await unlock.click(); await status.filter({hasText:'已解锁'}).waitFor();
  assert.deepEqual(f.batches[0].players,['103']);
  assert.equal(f.batches[0].action,'unlock-all-talents');
  assert.equal(await unlock.isDisabled(),true);
  await page.locator('#select-players').click();
  page.once('dialog',d=>d.accept());
  await unlock.click(); await status.filter({hasText:'已解锁 100'}).waitFor();
  assert.equal(f.batches[1].players.length,100);
  assert.ok(!f.batches[1].players.includes('103'));
  await page.locator('#select-players').click();
  assert.deepEqual(await page.locator('#bulk-players input:checked').evaluateAll(xs=>xs.map(x=>x.value)),['101','102']);
});
