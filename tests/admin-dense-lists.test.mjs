// Serve the real panel against a private deterministic catalogue and 1,202 monsters.
// No game servers or player records are touched.
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import http from 'node:http';
import test from 'node:test';
import { launchBrowser } from '../tools/client/browser.mjs';

async function fixture(t) {
  const html=await readFile(new URL('../web/admin.html',import.meta.url));
  const rarities=['common','unusual','rare','epic','legendary','mythic','ultra','super'];
  const mob=(slot,rarity)=>({world:'w',slot,generation:1,type:1,sid:'ant',name:'Ant',
    rarity,x:1,y:2,birth:{source:'natural',area:'garden',x:1,y:2}});
  const rows=[mob(1,7),mob(2,5),...Array.from({length:1200},(_,i)=>mob(i+3,i?0:4))];
  const players=Array.from({length:48},(_,i)=>({id:String(i+1),name:i?('玩家'+i):'这是一个较长的玩家名字'}));
  const writes=[];
  const server=http.createServer(async(req,res)=>{
    if(req.url==='/admin/')return res.writeHead(200,{'Content-Type':'text/html; charset=utf-8'}).end(html);
    if(req.method!=='POST'||req.url!=='/admin/api')return res.writeHead(404).end();
    let body='';for await(const part of req)body+=part;
    const q=JSON.parse(body), send=x=>res.writeHead(200,{'Content-Type':'application/json'}).end(JSON.stringify(x));
    switch(q.action){
      case 'catalog':return send({epoch:'e',maps:['garden','desert'],rarities,petals:[],mobs:[],talentLimit:399,baseDropMultiplier:1});
      case 'performance':return send({tick:{},playersInGame:0,windowSeconds:60});
      case 'players':return send(players);
      case 'list-mobs':return send(q.map==='garden'?rows:[]);
      case 'remove-mobs':writes.push(q);return send({removed:q.mobs.length});
      default:return send({});
    }
  });
  await new Promise(r=>server.listen(0,'127.0.0.1',r));
  let browser;
  t.after(async()=>{try{await browser?.close();}finally{server.closeAllConnections();await new Promise(r=>server.close(r));}});
  browser=await launchBrowser();const page=await browser.newPage({viewport:{width:390,height:844}});
  const url='http://127.0.0.1:'+server.address().port+'/admin/';
  await page.goto(url);
  const ready=()=>page.locator('#status').filter({hasText:'已恢复管理登录'}).waitFor();await ready();
  return {page,ready,writes};
}

test('low mobs fold by configurable inclusive rarity, persist locally, and stay bounded when expanded or searched', {timeout:30000},async t=>{
  const {page,ready,writes}=await fixture(t);
  const list=page.locator('#live-mobs button'), fold=page.locator('#mob-fold-toggle'), threshold=page.locator('#mob-fold-tier');
  assert.equal(await list.count(),2,'only Mythic and Super are initially materialized');
  assert.equal(await threshold.inputValue(),'legendary');
  assert.match(await fold.innerText(),/1200/);
  await fold.click();
  const firstBatch=await list.count();assert.ok(firstBatch>2&&firstBatch<=100);
  assert.equal(await fold.getAttribute('aria-expanded'),'true');
  await page.locator('#mob-more').click();assert.ok(await list.count()>firstBatch);
  await fold.click();assert.equal(await list.count(),2);
  await page.locator('#mob-filter').fill('legendary Ant');assert.equal(await list.count(),1);
  await list.first().click();await page.locator('#mob-filter').fill('');
  assert.equal(await list.count(),2);assert.match(await page.locator('#mob-selected-count').textContent(),/隐藏的 1 只/);
  let question;page.once('dialog',async d=>{question=d.message();await d.dismiss();});
  await page.locator('#remove-mob').click();assert.match(question,/隐藏的 1 只/);assert.equal(writes.length,0);
  await threshold.selectOption('mythic');assert.equal(await list.count(),1);
  await page.reload();await ready();assert.equal(await threshold.inputValue(),'mythic');
  assert.equal(await list.count(),1);assert.equal(await page.locator('#remove-mob').isDisabled(),true);
  await threshold.selectOption('off');assert.ok(await list.count()<=100);assert.equal(await fold.isVisible(),false);
  await page.locator('#mob-filter').fill('common Ant');assert.ok(await list.count()>0&&await list.count()<=100);
  await page.locator('#mob-filter').fill('nothingmatching');assert.equal(await list.count(),0);
  assert.equal(await page.locator('#live-mobs-empty').isVisible(),true);
});

test('compact player tiles fit multiple players per row while keeping ID, name and a full touch target', {timeout:30000},async t=>{
  const {page}=await fixture(t);
  await page.locator('#player-settings summary').filter({hasText:'批量全解锁'}).click();
  for(const width of [320,390,1280]){
    await page.setViewportSize({width,height:810});
    const state=await page.locator('#bulk-players').evaluate(el=>{
      const rows=[...el.querySelectorAll('label')].slice(0,2),box=rows.map(r=>r.getBoundingClientRect());
      return {tops:box.map(r=>r.top),height:box.map(r=>r.height),name:rows[0].innerText,
        cols:getComputedStyle(el).gridTemplateColumns.split(' ').length, fits:el.scrollWidth<=el.clientWidth+1};
    });
    assert.equal(state.tops[0],state.tops[1],'multiple players fit a row at '+width);
    assert.ok(state.cols>=2&&state.height.every(h=>h>=44)&&state.fits,'touch targets fit '+width);
    assert.match(state.name,/#1/);assert.match(state.name,/较长的玩家名字/);
  }
  await page.locator('#bulk-players label').first().click();
  assert.equal(await page.locator('#bulk-players input').first().isChecked(),true);
});
