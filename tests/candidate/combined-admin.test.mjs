import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { once } from 'node:events';
import { mkdir, mkdtemp, readFile, rm } from 'node:fs/promises';
import http from 'node:http';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { startCombinedAdmin } from '../../tools/candidate/combined-admin.mjs';

const origin = 'https://admin.example.test';
const separateURL = 'https://preview.example.test/';
const here = '/admin/preview/';
const token = randomBytes(32).toString('hex');
const sample = entropy => 'florr_admin_session=2147480000.' + entropy.repeat(32) + '.' + entropy.repeat(64);
const good = sample('a');
const other = sample('b');
const forged = sample('c');
const health = { ok:true, build:'cf6185d2', scope:'loopback', singleGuest:true, productionReady:false };
const oldHtml = await readFile(new URL('../../web/admin.html',import.meta.url),'utf8');

async function listener(t, handler) {
  const server = http.createServer(handler);
  server.listen(0,'127.0.0.1');
  await once(server,'listening');
  t.after(() => new Promise(resolve=>{server.close(resolve);server.closeAllConnections();}));
  return server.address().port;
}

function raw(port, target, {method = 'GET', headers = {}, body} = {}) {
  return new Promise((resolve,reject) => {
    const r = http.request({host:'127.0.0.1',port,path:target,method,headers:{host:new URL(origin).host,...headers}},
      res => {
        const parts = [];
        res.on('data', chunk=>parts.push(chunk));
        res.once('end',()=>resolve({code:res.statusCode,body:Buffer.concat(parts).toString('utf8'),headers:res.headers}));
      });
    r.once('error',reject);
    r.end(body);
  });
}
function response(res,data, code = 200) {
  res.writeHead(code,{'content-type':'application/json'});
  res.end(JSON.stringify(data));
}
async function fixtures(t, multiplayer=false, controls) {
  const legacy = [], preview = [];
  let open = true, bypassBuild = false;
  const legacyPort = await listener(t,(req,res) => {
    const pieces = [];
    req.on('data',chunk=>pieces.push(chunk));
    req.on('end',()=>{
      const payload=Buffer.concat(pieces).toString();
      legacy.push({ path:req.url,method:req.method,body:payload,cookie:req.headers.cookie,origin:req.headers.origin });
      if (req.url === '/' && req.method === 'GET') {
        res.writeHead(200,{'content-type':'text/html; charset=utf-8'});
        return res.end(oldHtml);
      }
      if (req.url === '/api' && req.method === 'POST' && payload === '{"action":"catalog"}' &&
          new Set([good,other]).has(req.headers.cookie)) {
        return response(res,{epoch:'a'.repeat(64),maps:[],petals:[],mobs:[],rarities:[]});
      }
      response(res,{},401);
    });
  });
  const candidatePort = await listener(t,(req,res)=>{
    preview.push({path:req.url,method:req.method,headers:req.headers});
    if (req.url === '/healthz') return response(res,bypassBuild ? {...health,build:'legacy'} : {...health,singleGuest:!multiplayer, publicMultiplayer: multiplayer==='public'});
    if (req.headers.authorization !== 'Bearer ' + token) return response(res,{},401);
    if (controls && req.url==='/internal/admin/control') {
      assert.equal(req.method,'POST');
      assert.equal(req.headers.cookie,undefined);
      assert.equal(req.headers.origin,undefined);
      return response(res,controls(JSON.parse(req.headers['x-florr-control'])));
    }
    if (req.url==='/internal/admin/players' && req.headers['x-florr-roster-after'])
      return response(res,{players:[{id:'preview-'+'b'.repeat(24),name:'Beta',level:21,online:true,state:'unlocked'}],next:null});
    const key='preview-'+ 'a'.repeat(24);
    if (req.url === '/internal/admin/players' && req.method==='GET')
      return response(res,{players:[{id:key,name:'Alpha',level:28,online:false,state:'ready'}]});
    if (req.url === '/internal/admin/players/unlock' && req.method==='POST')
      return response(res,{results:[{id:key,state:'queued'}]});
    if (req.url === '/internal/admin/admissions' && req.method === 'GET') return response(res,{ok:true,admissionsOpen:open});
    if (req.method !== 'POST' || !/^\/internal\/admin\/admissions\/(?:open|close)$/.test(req.url))
      return response(res,{},404);
    open=req.url.endsWith('/open');
    return response(res,{ok:true,admissionsOpen:open});
  });
  return { legacy, preview, legacyPort, candidatePort, wrongBuild(){bypassBuild=true;} };
}
async function companion(t, fixture, overrides = {}) {
  const p = await startCombinedAdmin({origin, legacyPort:fixture.legacyPort, candidatePort:fixture.candidatePort,
    adminToken:token,candidateUrl:separateURL,...overrides});
  t.after(p.close);
  return p.loopbackPort;
}

test('composes the original panel at its old URL, leaves its API and other routes alone', async t => {
  const pair = await fixtures(t);
  const port = await companion(t,pair);
  const page = await raw(port,'/admin/');
  assert.equal(page.code,200);
  assert.match(page.body,/旧版服务器/);
  assert.match(page.body,/新版服务器/);
  assert.ok(page.body.includes("fetch('api',"),'legacy relative API remains intact');
  assert.ok(page.body.includes(oldHtml.slice(oldHtml.indexOf('<main>'))),'existing panel DOM and admin script unchanged');
  assert.match(page.headers['content-security-policy'],/frame-ancestors 'none'/);
  assert.equal((await raw(port,'/admin/',{method:'HEAD',headers:{'sec-fetch-site':'cross-site'}})).code,200);
  assert.equal((await raw(port,'/admin/server-switch.js')).code,200);
  assert.equal((await raw(port,'/admin/server-switch.css')).code,200);
  assert.equal((await raw(port,'/admin/api',{method:'POST',body:'{}'})).code,404);
  assert.equal((await raw(port,'/healthz')).code,404);
  assert.equal((await raw(port,here+'status?port=1234',{headers:{cookie:good}})).code,404);
  assert.deepEqual(pair.preview,[]);
  assert.equal(pair.legacy.length,2);
  for (const req of pair.legacy) assert.deepEqual(req,{path:'/',method:'GET',body:'',cookie:undefined,origin:undefined});
});

test('accepts only a verified legacy session and isolates writes behind section-specific CSRF', async t => {
  const pair=await fixtures(t);
  const port=await companion(t,pair);
  const status = (cookie, headers={}) => raw(port,here+'status',{headers:{cookie,...headers}});
  assert.equal((await raw(port,here+'status')).code,401);
  assert.equal((await status(good+'; '+other)).code,401);
  assert.equal((await status(good,{origin:'https://wrong.test'})).code,403);
  assert.equal((await status(good,{'sec-fetch-site':'same-site'})).code,403);
  assert.equal((await status(good,{host:'wrong.test'})).code,403);
  assert.equal((await status(forged)).code,401);
  assert.deepEqual(pair.preview,[]);
  const rawState=await status('tracking=x; '+good+'; unnecessary=y');
  const data=JSON.parse(rawState.body);
  assert.equal(data.state,'verified');
  assert.equal(data.url,separateURL);
  assert.equal(data.limit,1);
  assert.ok(!rawState.body.includes(token) && !rawState.body.includes(good));
  const headers={cookie:good,origin,'sec-fetch-site':'same-origin','x-florr-instance-csrf':data.admission.csrf};
  const mutate = (operation, overrides={}, body) => raw(port,here+'admissions/'+operation,
    {method:'POST',headers:{...headers,...overrides},body});
  assert.equal((await mutate('close',{origin:''})).code,403);
  assert.equal((await mutate('close',{cookie:other})).code,403);
  assert.equal((await mutate('close',{'x-florr-instance-csrf':token})).code,403);
  assert.equal((await mutate('close',{},'{}')).code,400);
  assert.equal((await mutate('reset')).code,404);
  assert.deepEqual(JSON.parse((await mutate('close')).body),{state:'available',open:false});
  assert.deepEqual(JSON.parse((await mutate('open')).body),{state:'available',open:true});
  assert.equal(pair.preview.filter(r=>r.method==='POST').length,2);
  for (const r of pair.legacy) {
    assert.equal(r.method,'POST');
    assert.equal(r.path,'/api');
    assert.equal(r.body,'{"action":"catalog"}');
    assert.ok(r.cookie === good || r.cookie === forged);
    assert.equal(r.origin,'http://localhost:' + pair.legacyPort);
  }
  for (const r of pair.preview) {
    assert.equal(r.headers.host,'localhost:' + pair.candidatePort);
    assert.equal(r.headers.cookie,undefined);
    assert.equal(r.headers.origin,undefined);
    assert.equal(r.headers.authorization, r.path === '/healthz' ? undefined : 'Bearer ' + token);
  }
  pair.wrongBuild();
  const unavailable=JSON.parse((await status(good)).body);
  assert.equal(unavailable.state,'mismatch');
  assert.equal(unavailable.url,null);
  assert.equal((await mutate('close')).code,503);
  assert.equal(pair.preview.filter(r=>r.method==='POST').length,2);
});

test('new controls stay locked if this installation has no separate credential', async t => {
  const pair=await fixtures(t);
  const port=await companion(t,pair,{adminToken:undefined});
  const result=JSON.parse((await raw(port,here+'status',{headers:{cookie:good}})).body);
  assert.equal(result.state,'verified');
  assert.deepEqual(result.admission,{state:'unconfigured'});
  assert.deepEqual(pair.preview.map(r=>r.path),['/healthz']);
  await assert.rejects(()=>companion(t,pair,{candidatePort:pair.legacyPort}),/separate ports/);
  await assert.rejects(()=>companion(t,pair,{candidateUrl:origin}),/separate HTTPS origin/);
  const byPort=await companion(t,pair,{candidateUrl:'https://admin.example.test:19447/'});
  assert.equal(JSON.parse((await raw(byPort,here+'status',{headers:{cookie:good}})).body).url,
    'https://admin.example.test:19447/');
  await assert.rejects(()=>companion(t,pair,{origin:'http://public.example.test'}),/public HTTPS admin origin/);
});

test('verified multiplayer health exposes its independent capacity without touching old operations', async t=>{
  const pair=await fixtures(t,true);
  const port=await companion(t,pair);
  const status=JSON.parse((await raw(port,here+'status',{headers:{cookie:good}})).body);
  assert.equal(status.state,'verified');
  assert.equal(status.limit,8);
  assert.equal(status.admission.state,'available');
  assert.equal(pair.legacy.length,1);
  assert.equal(pair.legacy[0].body,'{"action":"catalog"}');
});

test('bulk unlock requires old admin session and CSRF, then addresses only the new worker', async t=>{
  const pair=await fixtures(t,true);
  const port=await companion(t,pair);
  const key='preview-'+ 'a'.repeat(24);
  const headers={cookie:good,origin,'sec-fetch-site':'same-origin'};
  const roster=await raw(port,here+'players',{headers});
  assert.equal(roster.code,200);
  const listing=JSON.parse(roster.body);
  assert.deepEqual(listing.players,[{id:key,name:'Alpha',level:28,online:false,state:'ready'}]);
  const request=(ids,csrf=listing.csrf)=>{const body=JSON.stringify({ids,fillTalents:false});return raw(port,here+'players/unlock',{
    method:'POST',headers:{...headers,'content-type':'application/json','content-length':Buffer.byteLength(body),
      'x-florr-instance-csrf':csrf},body});};
  assert.equal((await request([key],'not-a-token')).code,403);
  assert.equal((await request([key,key])).code,400);
  assert.deepEqual(JSON.parse((await request([key])).body),{results:[{id:key,state:'queued'}]});
  assert.deepEqual(pair.preview.filter(p=>p.path.endsWith('/unlock')).map(p=>p.headers['x-florr-player-ids']),[key]);
  assert.ok(pair.legacy.every(p=>p.path==='/api' && p.body==='{"action":"catalog"}'));
});

// Candidate runtime, native legacy auth/old panel and public URL split are all
// exercised with temporary accounts/local state. Never target a deployed host.
const real = {
  browser:process.env.WORLD_BROWSER,
  legacy:process.env.WORLD_COMBINED_TEST_LEGACY_BINARY,
  gateway:process.env.WORLD_CANDIDATE_GATEWAY_BINARY,
  assets:process.env.WORLD_CANDIDATE_ASSETS,
};
test('existing native login and independent preview controls share the actual browser entry', {
  skip:!Object.values(real).every(Boolean), timeout:130000,
}, async t => {
  const { startWorldHost } = await import('../../tools/client/serve.mjs');
  const { startCandidateLocalGateway } = await import('../../tools/candidate/local-gateway.mjs');
  const { chromium, devices } = await import('playwright-core');
  const dir = await mkdtemp(path.join(tmpdir(),'florr-two-admin-test-'));
  t.after(()=>rm(dir,{recursive:true,force:true}));
  const oldKey=randomBytes(32).toString('hex');
  const previousPort=process.env.WORLD_ADMIN_PORT, previousKey=process.env.WORLD_ADMIN_TOKEN;
  process.env.WORLD_ADMIN_PORT='0'; process.env.WORLD_ADMIN_TOKEN=oldKey;
  let legacy;
  try {
    legacy=await startWorldHost({database:path.join(dir,'guest.sqlite'),nativeBinary:real.legacy});
  } finally {
    for (const [k,v] of [['WORLD_ADMIN_PORT',previousPort],['WORLD_ADMIN_TOKEN',previousKey]]) {
      if(v === undefined) delete process.env[k]; else process.env[k]=v;
    }
  }
  t.after(legacy.close);
  const oldPort=Number(/"event":"admin-listening","port":(\d+)/.exec(legacy.nativeLog)?.[1]);
  assert.ok(oldPort);
  const saveDirectory=path.join(dir,'preview-state');
  await mkdir(saveDirectory,{mode:0o700});
  const gateway=await startCandidateLocalGateway({assets:real.assets,binary:real.gateway,adminToken:token,saveDirectory});
  t.after(gateway.close);
  let panelPort, official;
  const oldActions=[];
  const proxyPort=await listener(t,(req,res)=>{
    const isOld=req.url==='/admin/api';
    const port=isOld ? oldPort : panelPort;
    if (!port || (isOld && req.headers.origin!==official)) {res.writeHead(403);res.end();return;}
    const headers={...req.headers};
    if (isOld) {
      headers.host='localhost:' + port;
      headers.origin='http://' + headers.host;
      req.on('data',data=>{ oldActions.push(JSON.parse(data.toString()).action); });
    }
    const tunnel=http.request({hostname:'127.0.0.1',port,method:req.method,
      path:isOld?'/api':req.url,headers},down=>{
      res.writeHead(down.statusCode,down.headers);down.pipe(res);
    });
    req.pipe(tunnel);
  });
  official='http://localhost:' + proxyPort;
  panelPort=await companion(t,{legacyPort:oldPort,candidatePort:Number(new URL(gateway.url).port)},{origin:official});
  const browser=await chromium.launch({executablePath:real.browser,args:['--no-proxy-server']});
  t.after(()=>browser.close());
  for(const width of [1120,390,320]) {
    const vp={width,height:850};
    const context=await browser.newContext(width<700?{...devices['iPhone 13'],viewport:vp}:{viewport:vp});
    const page=await context.newPage();
    const errors=[];
    page.on('pageerror',e=>errors.push(e.message));
    page.setDefaultTimeout(12000);
    await page.goto(official+'/admin/');
    await page.getByText('请输入管理令牌',{exact:true}).waitFor();
    assert.equal(await page.getByLabel('管理服务器版本').isVisible(),false);
    await page.getByLabel('管理令牌').fill(oldKey);
    await page.getByRole('button',{name:'连接管理服务'}).click();
    await page.getByText('登录成功',{exact:true}).waitFor();
    assert.equal(await page.getByRole('heading',{name:'服务器设置',exact:true}).isVisible(),true);
    const legacyDensity=page.locator('#high-zone-density');
    assert.equal(await legacyDensity.inputValue(),width===1120?'250':'125');
    if(width===1120) {
      await legacyDensity.fill('125');
      page.once('dialog',d=>d.accept());
      await page.locator('#high-zone-density-form button[type=submit]').click();
      await page.locator('#status').filter({hasText:'已保存旧服高等级区刷怪密度：125%'}).waitFor();
    }
    await page.getByRole('button',{name:'新版服务器',exact:true}).click();
    const preview=page.getByRole('region',{name:'新版服务器',exact:true});
    await preview.getByText('独立候选端已响应',{exact:true}).waitFor();
    assert.equal(await page.getByRole('heading',{name:'服务器设置',exact:true}).isVisible(),false);
    await preview.locator('#admin-preview-admission-state').getByText('允许新连接',{exact:true}).waitFor();
    page.once('dialog',d=>d.accept());
    await preview.getByRole('button',{name:'暂停新连接',exact:true}).click();
    await preview.getByText('已暂停新连接',{exact:true}).waitFor();
    await preview.getByRole('button',{name:'允许新连接',exact:true}).click();
    await preview.locator('#admin-preview-admission-state').getByText('允许新连接',{exact:true}).waitFor();
    const target=id=>preview.locator('#admin-preview-'+id);
    await page.waitForFunction(()=>!document.getElementById('admin-preview-controls').disabled,null,{timeout:10000});
    assert.equal(await target('map').inputValue(),'garden');
    assert.equal(await target('super').innerText(),'0');
    await preview.getByText('怪物管理',{exact:true}).click();
    await target('fold').selectOption('-1');
    const rank=target('rank');
    assert.ok(await rank.locator('option').count()>0);
    const monster=await target('kind').evaluate(e=>[...e.options].find(o=>o.text.includes('ladybug'))?.value);
    if(monster) await target('kind').selectOption(monster);
    page.once('dialog',d=>d.accept());
    await target('spawn').click();
    await target('result').filter({hasText:'生成'}).waitFor();
    await target('mobs-filter').fill('手动');
    const row=target('mob-list').getByRole('button').first();
    await row.click();
    page.once('dialog',d=>d.dismiss());
    await target('remove').click();
    assert.equal(await row.getAttribute('aria-pressed'),'true','Cancellation did not keep selection');
    page.once('dialog',d=>d.accept());
    await target('remove').click();
    await target('result').filter({hasText:'已删除 1 只新服怪物'}).waitFor();
    assert.equal(await target('mob-list').getByRole('button').count(),0);
    await preview.getByText('新服设置',{exact:true}).click();
    assert.equal(await target('density').inputValue(),width===1120?'250':'310');
    assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),true);
    if(width===1120){
      await target('density').fill('310');
      page.once('dialog',d=>d.accept());
      await target('density-save').click();
      await target('result').filter({hasText:'已保存新服高等级区刷怪密度：310%'}).waitFor();
      await target('tp').fill('650');
      page.once('dialog',d=>d.accept());
      await target('tp-save').click();
      await target('result').filter({hasText:'已保存新服满级 TP 上限：650'}).waitFor();
      await target('drop').fill('2');
      page.once('dialog',d=>d.accept());
      await target('drop-save').click();
      await target('result').filter({hasText:'已保存新服基础掉落倍率：2'}).waitFor();
      await preview.getByText('全服公告',{exact:true}).click();
      await target('message').fill('临时账号 · 界面测试');
      page.once('dialog',d=>d.accept());
      await target('broadcast').click();
      await target('result').filter({hasText:'已投递给 0 位新服玩家'}).waitFor();
    } else {
      assert.equal(await target('tp').inputValue(),'650','New policy did not survive switching admins');
      assert.equal(await target('drop').inputValue(),'2');
    }
    const posts=[];
    const alpha='preview-'+'a'.repeat(24), beta='preview-'+'b'.repeat(24);
    await page.route('**/admin/preview/players',r=>r.fulfill({json:{csrf:'1'.repeat(64),players:[
      {id:alpha,name:'Alpha',level:10,online:true,state:'ready'},
      {id:beta,name:'Beta',level:20,online:false,state:'unlocked'},
    ]}}));
    await page.route('**/admin/preview/players/unlock',r=>{
      posts.push(r.request().postDataJSON());
      return r.fulfill({json:{results:[{id:alpha,state:'queued'}]}});
    });
    await preview.getByText('批量解锁新服玩家',{exact:true}).click();
    await preview.getByText('Alpha',{exact:true}).waitFor();
    if(width===390) {
      const edited=[];
      await page.route('**/admin/preview/control',r=>{
        const cmd=r.request().postDataJSON();
        if(cmd.action==='inventory') return r.fulfill({json:{
          id:cmd.id,revision:'7'.repeat(64),online:cmd.id===alpha,slots:5,equipped:[[0,1,0]],items:[[1,0,5],[119,8,20]]}});
        if(cmd.action==='set-item') {edited.push(cmd);return r.fulfill({json:{ok:true}});}
        return r.continue();
      });
      await preview.getByRole('button',{name:/查看 Alpha/}).click();
      await target('item-info').filter({hasText:'在线，只读'}).waitFor();
      assert.equal(await target('store').isEnabled(),false);
      await target('owner').selectOption(beta);
      await target('item-info').filter({hasText:'离线，可编辑'}).waitFor();
      await target('slot').selectOption('10');
      await target('owned').selectOption('119:8');
      assert.equal(await target('amount').inputValue(),'20');
      await target('amount').fill('23');
      page.once('dialog',d=>d.accept());
      await target('store').click();
      await target('result').filter({hasText:'装备已保存'}).waitFor();
      assert.equal(edited.length,1);
      assert.deepEqual([edited[0].id,edited[0].slot,edited[0].type,edited[0].rarity,edited[0].count],
        [beta,10,119,8,23]);
    }
    const unlock=preview.getByRole('button',{name:'解锁所选玩家'});
    assert.equal(await unlock.isEnabled(),false,'No default mass selection');
    await preview.getByRole('button',{name:'补选未解锁'}).click();
    await preview.getByText('已选 1 / 100',{exact:true}).waitFor();
    page.once('dialog',d=>d.dismiss());
    await unlock.click();
    assert.equal(posts.length,0,'Cancellation submitted a mutation');
    await preview.getByLabel('同时点满全部天赋').check();
    page.once('dialog',d=>d.accept());
    await unlock.click();
    await preview.getByText('已登记 1 人，跳过 0 人。下次登录生效。',{exact:true}).waitFor();
    assert.deepEqual(posts,[{ids:[alpha],fillTalents:true}]);
    assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth <= innerWidth),true);
    await page.getByRole('button',{name:'旧版服务器',exact:true}).click();
    assert.equal(await page.getByRole('heading',{name:'服务器设置',exact:true}).isVisible(),true);
    assert.equal(await legacyDensity.inputValue(),'125','Candidate edit crossed into the old server');
    await page.getByRole('button',{name:'退出管理',exact:true}).click();
    await page.getByText('已退出管理',{exact:true}).waitFor();
    assert.equal(await page.getByLabel('管理服务器版本').isVisible(),false);
    assert.equal(await page.evaluate(()=>fetch('preview/status').then(r=>r.status)),401);
    assert.deepEqual(errors,[]);
    await context.close();
  }
  assert.ok(oldActions.includes('login') && oldActions.includes('logout'));
  assert.equal(oldActions.filter(action=>action==='set-high-zone-density').length,1);
  assert.ok(oldActions.every(action=>['login','logout','catalog','players','list-mobs','performance','set-high-zone-density'].includes(action)));
});

test('open multiplayer and paginated roster do not impose the private 8/129 limits',async t=>{
  const pair=await fixtures(t,'public');
  const port=await companion(t,pair);
  const headers={cookie:good};
  const result=JSON.parse((await raw(port,here+'status',{headers})).body);
  assert.equal(result.limit,null);
  assert.equal(result.admission.state,'available');
  const after='preview-'+'a'.repeat(24);
  const page=await raw(port,here+'players',{headers:{...headers,'x-florr-roster-after':after}});
  assert.equal(JSON.parse(page.body).players[0].name,'Beta');
  assert.equal((await raw(port,here+'players',{headers:{...headers,'x-florr-roster-after':'bad'}})).code,400);
});

test('new admin writes require verified session, CSRF, correct instance and allowlisted fields',async t=>{
  const issued=[];
  const epoch='7'.repeat(64), key='preview-'+'a'.repeat(24);
  const pair=await fixtures(t,true,cmd=>{
    issued.push(cmd);
    if(cmd.action==='set-high-zone-density') return {value:cmd.value,token:'sensitive'};
    if(cmd.action==='catalog') return {epoch,drop:1,tp:399,highZoneDensityPercent:250,maps:['garden'],mobs:[],petals:[],
      rarities:['common'],worlds:[{map:'garden',super:1,tick:2,entities:3}],secret:'never forward'};
    if(cmd.action==='broadcast-notice') return {recipients:2,token:'sensitive'};
    if(cmd.action==='remove-mobs') return {removed:2};
    if(cmd.action==='set-drop-multiplier') return {error:'stale'};
    if(cmd.action==='inventory') return {id:key,revision:epoch,online:false,slots:5,equipped:[],items:[[119,8,20]],token:'secret'};
    return {unexpected:true};
  });
  const port=await companion(t,pair);
  const csrf=JSON.parse((await raw(port,here+'status',{headers:{cookie:good}})).body).admission.csrf;
  const post=(data,extra={})=>{
    const body=JSON.stringify(data);
    return raw(port,here+'control',{method:'POST',headers:{cookie:good,origin,'sec-fetch-site':'same-origin',
      'content-type':'application/json','content-length':Buffer.byteLength(body),'x-florr-instance-csrf':csrf,...extra},body});
  };
  const catalog={action:'catalog'};
  assert.equal((await post(catalog,{cookie:forged})).code,403);
  assert.equal((await post(catalog,{cookie:other})).code,403);
  assert.equal((await post(catalog,{origin:'https://preview.example.test'})).code,403);
  assert.equal((await post(catalog,{'sec-fetch-site':'cross-site'})).code,403);
  assert.equal((await post(catalog,{'x-florr-instance-csrf':'none'})).code,403);
  const remove={action:'remove-mobs',map:'garden',epoch,world:'1',mobs:[[1,3],[2,7]]};
  const notice={action:'broadcast-notice',epoch,color:'#18aD22',message:'新服测试 🪴'};
  const density={action:'set-high-zone-density',epoch,expected:250,value:300};
  assert.equal((await post(density,{'x-florr-instance-csrf':'none'})).code,403);
  for (const invalid of [{...catalog,target:'old'}, {action:'restart'}, {...remove,epoch:''},
    {...density,value:49},{...density,value:401},{...density,value:125.5},{...density,expected:49},
    {...density,target:'old'},{...density,epoch:undefined},{...density,value:'150'},
    {...remove,mobs:[[1,3],[1,3]]},{...remove,mobs:Array.from({length:101},(_,i)=>[i,1])},
    {...notice,message:'\n'},{...notice,color:'blue'},{...notice,message:'x'.repeat(241)},
    {action:'inventory',id:'1',epoch},{action:'set-talent-limit',epoch,expected:399,value:1000},
    {action:'spawn-mob',epoch,map:'garden',type:1,rarity:0,x:12}])
    assert.equal((await post(invalid)).code,400,JSON.stringify(invalid));
  assert.deepEqual(issued,[]);
  const data=await post(catalog);
  assert.equal(data.code,200);
  assert.equal(JSON.parse(data.body).secret,undefined);
  assert.deepEqual(JSON.parse((await post(notice)).body),{recipients:2});
  assert.deepEqual(JSON.parse((await post(remove)).body),{removed:2});
  const inventory=JSON.parse((await post({action:'inventory',id:key,epoch})).body);
  assert.deepEqual(inventory.items,[[119,8,20]]);
  assert.equal(inventory.token,undefined);
  assert.equal((await post({action:'set-drop-multiplier',expected:1,value:2,epoch})).code,409);
  assert.equal(issued[1].message,notice.message);
  assert.equal(JSON.parse(data.body).highZoneDensityPercent,250);
  assert.deepEqual(JSON.parse((await post(density)).body),{value:300});
  assert.ok(pair.legacy.every(p=>p.path==='/api'&&p.body==='{"action":"catalog"}'));
  pair.wrongBuild();
  assert.equal((await post(remove)).code,503);
  assert.equal(issued.length,6);
});

// Exercise the real candidate world and fresh SQLite settings without needing
// the game client, the production service, or any player's actual credentials.
test('candidate-native catalog, settings, map mutations, stale handles and loopback authentication',{
  skip:!real.gateway,timeout:90000,
},async t=>{
  const {spawn:startProcess}=await import('node:child_process');
  const {fileURLToPath}=await import('node:url');
  const {mkdir,writeFile}=await import('node:fs/promises');
  const {buildCandidateCatalog}=await import('../../tools/candidate/runtime-catalog.mjs');
  const repo=fileURLToPath(new URL('../../',import.meta.url));
  const temp=await mkdtemp(path.join(tmpdir(),'admin-preview-fixture-'));
  t.after(()=>rm(temp,{recursive:true,force:true}));
  const stage=path.join(temp,'stage'),storage=path.join(temp,'owner'),guests=path.join(temp,'guests');
  for (const dir of [stage,storage,guests]) await mkdir(dir,{mode:0o700});
  const generated=buildCandidateCatalog(await readFile(path.join(repo,'data/catalog/catalog.json')),
    await readFile(path.join(repo,'data/candidates/cf6185d2-display-deltas.json')));
  await writeFile(path.join(stage,'candidate-catalog.json'),generated);
  for(const file of ['preview.html','bootstrap.js','client.js','client.wasm','latency.json','server-map-0.json',
    ...Array.from({length:10},(_,i)=>'map-'+i+'.json')]) await writeFile(path.join(stage,file),'{}');
  const launch=async()=>{
    const child=startProcess(real.gateway,[repo,stage,'0',storage,guests],{
      env:{...process.env,FLORR_CANDIDATE_ADMIN_TOKEN:token},stdio:['ignore','pipe','pipe']});
    let error='';
    child.stderr.on('data',b=>{error+=b;});
    const stop=async()=>{if(child.exitCode===null&&child.signalCode===null){
      const exited=once(child,'exit');child.kill();await exited;
    }};
    t.after(stop);
    const url=await Promise.race([once(child.stdout,'data').then(([b])=>b.toString().trim()),
      once(child,'exit').then(()=>{throw Error('Candidate fixture stopped: '+error);})]);
    const port=Number(new URL(url).port);
    const direct=(payload,extra={})=>raw(port,'/internal/admin/control',{method:'POST',headers:{
      host:'localhost:'+port,'content-length':'0','x-florr-control':JSON.stringify(payload),
      authorization:'Bearer '+token,...extra,
    }});
    const fixture=await fixtures(t,true);
    const panel=await companion(t,{...fixture,candidatePort:port});
    const status=JSON.parse((await raw(panel,here+'status',{headers:{cookie:good}})).body);
    const post=async (data,code=200)=>{
      const body=JSON.stringify(data);
      const r=await raw(panel,here+'control',{method:'POST',body,headers:{cookie:good,origin,
        'sec-fetch-site':'same-origin','content-type':'application/json','content-length':Buffer.byteLength(body),
        'x-florr-instance-csrf':status.admission.csrf}});
      assert.equal(r.code,code,data.action+' '+r.body.slice(0,80));
      return JSON.parse(r.body);
    };
    return {stop,direct,post,fixture};
  };
  const worker=await launch();
  const catalog={action:'catalog'};
  assert.equal((await worker.direct(catalog,{authorization:'Bearer '+'b'.repeat(64)})).code,403);
  assert.equal((await worker.direct(catalog,{origin:'https://external.invalid'})).code,403);
  const base=await worker.post(catalog);
  assert.equal(base.drop,1);
  assert.equal(base.tp,399);
  assert.ok(base.maps.includes('garden') && base.maps.includes('jungle'));
  assert.ok(base.petals.find(p=>p.id===119)?.rarities.includes(8),'Reads new catalog including Fossil, not legacy catalog');
  const {epoch}=base;
  const mob=base.mobs.find(m=>m.sid==='ladybug'&&m.rarities.includes(0)) || base.mobs.find(m=>m.rarities.includes(0));
  assert.ok(mob);
  const spawn={action:'spawn-mob',epoch,type:mob.id,rarity:0,map:'garden'};
  const a=(await worker.post(spawn)).mob,b=(await worker.post(spawn)).mob;
  assert.equal(a.source,'admin');
  assert.equal(b.type,mob.id);
  const list=()=>worker.post({action:'list-mobs',epoch,map:spawn.map});
  const {world,mobs}=await list();
  const id=e=>[e.slot,e.generation];
  const contains=(all,item)=>all.some(e=>e.slot===item.slot&&e.generation===item.generation);
  assert.ok(contains(mobs,a)&&contains(mobs,b));
  const remove={action:'remove-mobs',epoch,map:spawn.map,world,mobs:[id(a),id(b)]};
  assert.equal((await worker.post({...remove,world:'5555555'},409)).error,'stale');
  assert.equal((await worker.post({...remove,mobs:[id(a),[b.slot,b.generation+1]]},409)).error,'stale');
  assert.ok(contains((await list()).mobs,a),'Stale second handle must not mutate first');
  assert.deepEqual(await worker.post(remove),{removed:2});
  assert.equal((await worker.post(remove,409)).error,'stale');
  assert.equal(contains((await list()).mobs,a),false);
  assert.equal(base.highZoneDensityPercent,250);
  const density={action:'set-high-zone-density',epoch,expected:250,value:50};
  for(const bad of [{...density,value:49},{...density,value:401},{...density,value:50.5},
    {...density,expected:401},{...density,target:'legacy'}]) {
    assert.equal(JSON.parse((await worker.direct(bad)).body).error,'invalid');
  }
  assert.deepEqual(await worker.post(density),{value:50});
  assert.equal((await worker.post(density,409)).error,'stale');
  assert.deepEqual(await worker.post({...density,expected:50,value:400}),{value:400});
  const rate={action:'set-drop-multiplier',epoch,expected:1,value:3};
  assert.equal((await worker.post(rate)).value,3);
  assert.equal((await worker.post(rate,409)).error,'stale');
  assert.equal((await worker.post({action:'set-talent-limit',epoch,expected:399,value:600})).value,600);
  const notice={action:'broadcast-notice',epoch,message:'新服模拟公告 🪴',color:'#d498bd'};
  assert.deepEqual(await worker.post(notice),{recipients:0});
  assert.equal((await worker.post(notice,429)).error,'cooldown');
  assert.ok(worker.fixture.legacy.every(p=>p.path==='/api'&&p.body==='{"action":"catalog"}'));
  await worker.stop();
  const fresh=await launch();
  const readback=await fresh.post(catalog);
  assert.notEqual(readback.epoch,epoch);
  assert.deepEqual([readback.drop,readback.tp,readback.highZoneDensityPercent],[3,600,400]);
  assert.equal((await fresh.post({...density,expected:400},409)).error,'stale');
  assert.equal((await fresh.post(spawn,409)).error,'stale');
  await fresh.stop();
});
