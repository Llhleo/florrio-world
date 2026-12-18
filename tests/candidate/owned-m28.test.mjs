import assert from 'node:assert/strict';
import test from 'node:test';
import {execFile} from 'node:child_process';
import {promisify} from 'node:util';
import { chromium } from 'playwright-core';
import { projectOwnedZone, startOwnedM28 } from '../../tools/owned-m28/serve.mjs';

const binary=process.env.WORLD_OWNED_M28_BINARY, exe=process.env.WORLD_BROWSER;

// Playwright's waitForFunction internally evaluates a string inside the page.
async function until(page, predicate, argument) {
  const deadline=Date.now()+12000;
  do {
    if(await page.evaluate(predicate,argument))return;
    await page.waitForTimeout(80);
  } while(Date.now()<deadline);
  throw Error('Owned native UI state did not advance');
}
test('zone projection contains only the map assigned by authority',()=>{
  const snapshot={tick:7,zones:[
    {map:'garden',players:[{id:1},{id:2}],entities:[{key:'1-2-1'}],walls:[[0,0,8,0,4,10]],portals:[{to:'desert'}]},
    {map:'desert',players:[{id:3}],entities:[{key:'2-8-2'}],walls:[],portals:[{to:'garden'}]},
  ]};
  assert.deepEqual(projectOwnedZone(snapshot,1),{v:1,tick:7,self:1,...snapshot.zones[0]});
  assert.deepEqual(projectOwnedZone(snapshot,3),{v:1,tick:7,self:3,...snapshot.zones[1]});
  assert.deepEqual(projectOwnedZone(snapshot,4),{v:1,tick:7,self:4,map:null,players:[],entities:[],walls:[],portals:[]});
});

test('authored map replay uses live collisions and charges with an unchanged second guest',{
  skip:!binary,timeout:90000,
},async()=>{
  const exec=promisify(execFile);
  const {stdout}=await exec(binary,['data/maps/garden.compiled.json','data/catalog/catalog.json',
    'data/maps/index.json','--verify-authored-routes'],{timeout:80000,maxBuffer:16*1024});
  const observed=stdout.trim().split('\n');
  assert.deepEqual(observed.slice(0,-1).map(line=>line.split(' | ')[0]),[
    'garden -> desert','desert -> garden','garden -> ocean','ocean -> jungle','jungle -> garden',
    'garden -> sewers','sewers -> garden','garden -> ant_hell','ant_hell -> garden','garden -> factory','factory -> garden',
  ]);
  assert.match(observed.at(-1),/^Garden wall slice \| stopped on correct side$/);
});

test('owned endpoint requires loopback host, same-origin posts and a fresh room cookie',{
  skip:!binary,timeout:30000,
},async t=>{
  const server=await startOwnedM28({binary});t.after(server.close);
  assert.deepEqual(await (await fetch(server.url+'/api/health')).json(),
    {protocol:'m28-owned-v1',ready:true,save:'ephemeral'});
  assert.equal((await fetch(server.url+'/api/state')).status,401);
  assert.equal((await fetch(server.url+'/api/join',{method:'POST',headers:{
    origin:'http://127.0.0.1:1','content-type':'application/json'},body:'{}'})).status,403);
  const post=(route,body,cookie)=>fetch(server.url+route,{method:'POST',headers:{
    origin:server.url,'content-type':'application/json',...cookie?{cookie}:{}},body:JSON.stringify(body)});
  const join=await post('/api/join',{});
  assert.equal(join.status,200);
  const cookie=join.headers.get('set-cookie');
  assert.match(cookie,/^m28_owned=[0-9a-f]{48}; Path=\/api; HttpOnly; SameSite=Strict$/);
  assert.equal((await post('/api/input',{angle:0,distance:250,flags:0})).status,401);
  assert.equal((await post('/api/input',{id:2,angle:0,distance:250,flags:0},cookie.split(';')[0])).status,400);
  assert.equal((await post('/api/input',{angle:0,distance:1000,flags:0},cookie.split(';')[0])).status,400);
  assert.equal((await post('/api/input',{angle:0,distance:250,flags:0},cookie.split(';')[0])).status,200);
  assert.equal((await post('/api/respawn',{},cookie.split(';')[0])).status,409);
  assert.equal((await post('/api/map',{map:'desert'},cookie.split(';')[0])).status,404);
  for(const route of ['/api/admin','/api/inspect','/client.wasm','/world/socket/world-map-0']) {
    assert.equal((await fetch(server.url+route)).status,404);
  }
});

test('original owned web UI: desktop and touch enter the same authoritative room, move and extend petals',{
  skip:!binary||!exe,timeout:135000,
},async t=>{
  const server=await startOwnedM28({binary});t.after(server.close);
  const browser=await chromium.launch({executablePath:exe,args:[
    '--no-proxy-server','--disable-quic','--disable-background-networking',
    '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1',
  ]});t.after(()=>browser.close());
  const contexts=await Promise.all([
    browser.newContext({viewport:{width:1100,height:720},serviceWorkers:'block'}),
    browser.newContext({viewport:{width:428,height:744},hasTouch:true,isMobile:true,serviceWorkers:'block',deviceScaleFactor:1}),
  ]);
  const errors=[], external=[];
  for(const c of contexts)await c.route('**/*',route=>{
    if(new URL(route.request().url()).origin===server.url) return route.continue();
    external.push(new URL(route.request().url()).origin);return route.abort();
  });
  const [desktop,touch]=await Promise.all(contexts.map(c=>c.newPage()));
  for(const page of [desktop,touch]){
    page.on('pageerror',e=>errors.push(e.message));
    await page.goto(server.url);
    assert.match(await page.locator('header').innerText(),/非官方游戏客户端/);
    if(page===touch) await page.getByRole('button',{name:'访客进入'}).tap();
    else await page.getByRole('button',{name:'访客进入'}).click();
    await until(page,()=>document.querySelector('#status').dataset.phase==='alive');
  }
  await until(desktop,()=>document.querySelector('#status').textContent.endsWith('2 人'));
  await until(touch,()=>document.querySelector('#status').textContent.endsWith('2 人'));
  const read=page=>page.evaluate(async()=>fetch('/api/state').then(r=>r.json()));
  const many=await read(desktop), local=await read(touch);
  assert.notEqual(many.self,local.self);
  assert.equal(many.map,'garden');assert.equal(local.map,'garden');
  assert.deepEqual(many.portals.map(p=>p.to).sort(),['ant_hell','desert','factory','jungle','ocean','sewers']);
  assert.deepEqual(many.players.map(p=>p.id),local.players.map(p=>p.id));
  assert.ok(many.entities.some(e=>e.kind==='petal'&&e.owner===many.self));
  assert.ok(Array.isArray(many.walls)&&many.walls.every(wall=>wall.length>=6&&wall.length%2===0));
  const a=many.players.find(p=>p.id===many.self);
  await desktop.keyboard.down('d');
  await until(desktop,x=>Number(document.querySelector('#status').dataset.x)>x+30,a.x);
  await desktop.keyboard.up('d');

  const ownedBy=(view,id)=>view.players.find(p=>p.id===id);
  const remote=ownedBy(await read(touch),many.self);
  assert.ok(remote.x>a.x+20,'second browser saw the authoritative desktop movement');

  const before=ownedBy(await read(touch),local.self);
  const pad=await touch.locator('#stick').boundingBox();
  const client=await contexts[1].newCDPSession(touch);
  const x=pad.x+pad.width/2,y=pad.y+pad.height/2;
  await client.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[{x,y}]});
  await client.send('Input.dispatchTouchEvent',{type:'touchMove',touchPoints:[{x:x+35,y}]});
  await until(touch,point=>Number(document.querySelector('#status').dataset.x)>point+20,before.x);
  await client.send('Input.dispatchTouchEvent',{type:'touchEnd',touchPoints:[]});

  const ring=async()=>{
    const view=await read(desktop), p=ownedBy(view,many.self);
    return Math.max(...view.entities.filter(e=>e.kind==='petal'&&e.owner===many.self).map(e=>Math.hypot(e.x-p.x,e.y-p.y)));
  };
  await desktop.waitForTimeout(300);
  const neutral=await ring();
  await desktop.keyboard.down(' ');
  const attackDeadline=Date.now()+4500;
  let expanded=await ring();
  while(expanded<neutral+12 && Date.now()<attackDeadline){await desktop.waitForTimeout(70);expanded=await ring();}
  await desktop.keyboard.up(' ');
  assert.ok(expanded>neutral+12,'C++ authority moved the actual petals outward');
  assert.deepEqual(errors,[]);
  assert.deepEqual(external,[]);
});
