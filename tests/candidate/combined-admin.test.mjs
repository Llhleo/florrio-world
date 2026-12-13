import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { once } from 'node:events';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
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
async function fixtures(t, multiplayer=false) {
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
    if (req.url === '/healthz') return response(res,bypassBuild ? {...health,build:'legacy'} : {...health,singleGuest:!multiplayer});
    if (req.headers.authorization !== 'Bearer ' + token) return response(res,{},401);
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
  skip:!Object.values(real).every(Boolean), timeout:45000,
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
  const gateway=await startCandidateLocalGateway({assets:real.assets,binary:real.gateway,adminToken:token});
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
    await page.goto(official+'/admin/');
    await page.getByText('请输入管理令牌',{exact:true}).waitFor();
    assert.equal(await page.getByLabel('管理服务器版本').isVisible(),false);
    await page.getByLabel('管理令牌').fill(oldKey);
    await page.getByRole('button',{name:'连接管理服务'}).click();
    await page.getByText('登录成功',{exact:true}).waitFor();
    assert.equal(await page.getByRole('heading',{name:'服务器设置',exact:true}).isVisible(),true);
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
    await page.getByRole('button',{name:'退出管理',exact:true}).click();
    await page.getByText('已退出管理',{exact:true}).waitFor();
    assert.equal(await page.getByLabel('管理服务器版本').isVisible(),false);
    assert.equal(await page.evaluate(()=>fetch('preview/status').then(r=>r.status)),401);
    await context.close();
  }
  assert.ok(oldActions.includes('login') && oldActions.includes('logout'));
  assert.ok(oldActions.every(action=>['login','logout','catalog','players','list-mobs','performance'].includes(action)));
});
