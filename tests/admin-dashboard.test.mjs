// UI fixtures are local and synthetic; native contracts are covered by admin API tests.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import http from 'node:http';
import test from 'node:test';
import {launchBrowser} from '../tools/client/browser.mjs';

const stats = () => ({totalPlayers:110, unlockedPlayers:7, lockedPlayers:103, superMobs:6,
  superByMap:[{map:'garden',count:2},{map:'desert',count:4},{map:'hell',count:0}]});

async function setup(t, data=stats()) {
  const html = await readFile(new URL('../web/admin.html',import.meta.url));
  const fixture={data,calls:[], gate:undefined, lockedError:false};
  const server = http.createServer(async (req,res)=>{
    if (req.url==='/admin/' && req.method==='GET') return res.writeHead(200,{'Content-Type':'text/html;charset=utf-8'}).end(html);
    if (req.url!=='/admin/api'||req.method!=='POST') return res.writeHead(404).end();
    let body='';for await(const part of req) body+=part;
    const q=JSON.parse(body);fixture.calls.push(q);
    const send=(x,code=200)=>res.writeHead(code,{'Content-Type':'application/json'}).end(JSON.stringify(x));
    switch(q.action){
      case 'catalog':return send({epoch:'synthetic',rarities:['Common'],maps:['garden'],petals:[],mobs:[],talentLimit:399,baseDropMultiplier:1});
      case 'performance':return send({playersInGame:3,tick:{samples:10,p95Ms:2},windowSeconds:60,dashboard:fixture.data});
      case 'players':case 'list-mobs':return send([]);
      case 'player':return send({talentLimit:399,slots:0,inventory:[],equipment:[]});
      case 'logout':return send({});
      case 'locked-players': {
        if(fixture.gate) await fixture.gate;
        if(fixture.lockedError)return send({error:'fixture-error'},503);
        const after=Number(q.after);
        return send(Array.from({length:Math.min(100,Math.max(0,fixture.data.lockedPlayers-after))},(_,i)=>({
          id:String(after+i+1), name:i===0?'<b>名字</b>':'访客 '+(after+i+1)})));
      }
      default:return send({},400);
    }
  });
  let browser;
  t.after(async()=>{try{await browser?.close();}finally{server.closeAllConnections();await new Promise(r=>server.close(r));}});
  await new Promise(r=>server.listen(0,'127.0.0.1',r)); browser=await launchBrowser();
  const page=await browser.newPage({viewport:{width:428,height:926},locale:'zh-CN'});
  page.setDefaultTimeout(2400);
  await page.goto('http://127.0.0.1:'+server.address().port+'/admin/');
  await page.locator('#perf-players').filter({hasText:'3 人'}).waitFor();
  return {page,fixture};
}

test('first admin section shows real counts, map snapshot and only opt-in paginated profiles',async t=>{
  const {page,fixture}=await setup(t);
  assert.equal(await page.locator('#workspace > section').first().getAttribute('id'),'performance-settings');
  for(const [id,value] of [['dash-total','110'],['dash-super','6'],['dash-unlocked','7'],['dash-locked','103']])
    assert.match(await page.locator('#'+id).textContent(),new RegExp(value));
  assert.match(await page.locator('#dash-map-list').textContent(),/desert.*4/i);
  const list=page.locator('#dash-locked-list');
  assert.equal(fixture.calls.filter(x=>x.action==='locked-players').length,0);
  const opener=page.locator('#dash-open-locked');await opener.focus();await opener.press('Enter');
  await list.locator('[data-player-id="100"]').waitFor();
  assert.equal(await list.locator('b').count(),0,'names may not be interpreted as markup');
  assert.match(await list.textContent(),/<b>名字<\/b>/);
  await page.locator('#dash-next').click(); await list.locator('[data-player-id="103"]').waitFor();
  assert.equal(await list.locator('[data-player-id]').count(),3,'page replaces instead of growing forever');
  await page.locator('#dash-prev').click(); await list.locator('[data-player-id="1"]').waitFor();
  await list.locator('[data-player-id="1"]').click(); await page.locator('#status').filter({hasText:'已读取玩家 #1'}).waitFor();
  assert.equal(await page.locator('#player-id').inputValue(),'1');
  assert.deepEqual(fixture.calls.filter(x=>x.action==='locked-players').map(x=>x.after),['0','100','0']);
  assert.ok(!fixture.calls.some(x=>x.action.includes('unlock-')));
  await page.locator('#logout').click(); await page.locator('#workspace').waitFor({state:'hidden'});
  assert.equal(await list.locator('[data-player-id]').count(),0);
});

test('missing, empty and unavailable snapshots are distinct; read errors can be retried',async t=>{
  const {page,fixture}=await setup(t,null);
  const total=page.locator('#dash-total'),open=page.locator('#dash-open-locked');
  assert.equal(await total.innerText(),'—');assert.ok(await open.isDisabled());
  fixture.data={totalPlayers:0,unlockedPlayers:0,lockedPlayers:0,superMobs:0,superByMap:[]};
  await page.evaluate(()=>pollPerformance());
  assert.match(await total.innerText(),/^0/);assert.ok(await open.isDisabled());
  fixture.data=stats();await page.evaluate(()=>pollPerformance());
  fixture.lockedError=true; await open.click();
  await page.locator('#dash-roster-status').filter({hasText:'失败'}).waitFor();
  fixture.lockedError=false;await page.locator('#dash-refresh').click();
  await page.locator('#dash-locked-list [data-player-id="100"]').waitFor();
  const count=fixture.calls.filter(x=>x.action==='locked-players').length;
  await page.evaluate(()=>pollPerformance());
  assert.equal(fixture.calls.filter(x=>x.action==='locked-players').length,count,'tick does not poll roster');
  for(const w of [320,428,1280]){
    await page.setViewportSize({width:w,height:880});
    assert.ok(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
  }
});

test('a roster request completing after logout cannot restore private IDs',async t=>{
  const {page,fixture}=await setup(t);
  let resolve;fixture.gate=new Promise(r=>{resolve=r;});t.after(()=>resolve());
  const wait=page.waitForRequest(r=>r.method()==='POST'&&r.postDataJSON().action==='locked-players');
  await page.locator('#dash-open-locked').click();await wait;
  await page.locator('#logout').click();
  await page.locator('#workspace').waitFor({state:'hidden'});resolve();
  assert.equal(await page.locator('#dash-locked-list').textContent(),'');
  assert.equal(await page.locator('#dash-open-locked').getAttribute('aria-expanded'),'false');
});
