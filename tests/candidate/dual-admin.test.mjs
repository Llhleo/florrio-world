import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { once } from 'node:events';
import http from 'node:http';
import { test } from 'node:test';
import { startDualAdmin } from '../../tools/candidate/dual-admin.mjs';

const expected = { ok:true, build:'cf6185d2', scope:'loopback', singleGuest:true, productionReady:false };
const secret = randomBytes(32).toString('hex');

async function listener(t, route) {
  const requests = [];
  const server = http.createServer((req, res) => {
    const request = { method:req.method, path:req.url, headers:req.headers };
    requests.push(request);
    route?.(request, res);
    if (!res.headersSent && !route) { res.writeHead(404); res.end(); }
  });
  server.listen(0,'127.0.0.1');
  await once(server,'listening');
  t.after(() => new Promise(resolve => { server.close(resolve); server.closeAllConnections(); }));
  const port = server.address().port;
  return { origin:'http://localhost:' + port, port, requests };
}

function json(res, payload) {
  res.writeHead(200,{'content-type':'application/json'});
  res.end(JSON.stringify(payload));
}

function candidate(t) {
  let admissionsOpen = true;
  return listener(t, (req,res) => {
    if (req.method === 'GET' && req.path === '/healthz' && !req.headers.authorization) return json(res,expected);
    if (req.headers.authorization !== 'Bearer ' + secret || req.headers.origin) {
      res.writeHead(401); return res.end();
    }
    const route = '/internal/admin/admissions';
    if (req.method === 'GET' && req.path === route) return json(res,{ok:true,admissionsOpen});
    if (req.method === 'POST' && ['/open','/close'].some(suffix => req.path === route + suffix) &&
        req.headers['content-length'] === '0') {
      admissionsOpen = req.path.endsWith('/open');
      return json(res,{ok:true,admissionsOpen});
    }
    res.writeHead(404); res.end();
  });
}

async function panel(t, options) {
  const service = await startDualAdmin(options);
  t.after(service.close);
  return service.url;
}

function request(url, endpoint, options) {
  return fetch(new URL(endpoint,url),options);
}

function raw(url, endpoint, headers) {
  return new Promise((resolve, reject) => {
    const req = http.request(new URL(endpoint,url), { headers }, res => {
      res.resume();
      resolve(res.statusCode);
    });
    req.on('error', reject);
    req.end();
  });
}

test('standalone dual panel is loopback and fails closed without any configured targets', async t => {
  const url = await panel(t);
  const home = await request(url,'/');
  assert.equal(home.status,200);
  assert.match(home.headers.get('content-security-policy'),/frame-ancestors 'none'/);
  assert.equal(home.headers.get('cache-control'),'no-store');
  assert.equal(home.headers.has('access-control-allow-origin'),false);
  assert.equal(home.headers.has('set-cookie'),false);
  const page = await home.text();
  assert.match(page,/<h2 id="legacy-title">旧版<\/h2>/);
  assert.match(page,/<h2 id="preview-title">新版<\/h2>/);
  assert.equal((await request(url,'/panel.js')).status,200);
  assert.equal((await request(url,'/panel.css')).status,200);
  const status = await (await request(url,'/panel/status')).json();
  assert.deepEqual(await (await request(url,'/panel/entry')).json(),{ adminUrl:null });
  assert.equal(status.preview.state,'unconfigured');
  assert.equal(status.preview.url,null);
  assert.deepEqual(status.preview.admission,{state:'unconfigured'});
  assert.equal((await request(url,'/panel/status?candidate=http://elsewhere')).status,404);
  assert.equal((await request(url,'/api')).status,404);
  assert.equal(await raw(url,'/',{Host:'wrong.invalid'}),403);
  assert.equal(await raw(url,'/panel/status',{Origin:'https://wrong.invalid'}),403);
  assert.equal(await raw(url,'/panel/status',{'Sec-Fetch-Site':'cross-site'}),403);
});

test('preview health is pinned to local scope and never fetches the configured legacy admin', async t => {
  const old = await listener(t);
  const good = await candidate(t);
  const url = await panel(t,{ legacyAdmin:old.origin + '/unchanged-entry', candidatePort:good.port });
  const result = await (await request(url,'/panel/status')).json();
  assert.equal((await (await request(url,'/panel/entry')).json()).adminUrl,old.origin + '/unchanged-entry');
  assert.equal(result.preview.state,'verified');
  assert.equal(result.preview.url,good.origin + '/');
  assert.equal(result.preview.productionReady,false);
  assert.deepEqual(result.preview.admission,{state:'unconfigured'});
  assert.deepEqual(old.requests,[]);
  assert.deepEqual(good.requests.map(r => [r.method,r.path,r.headers.host,r.headers.authorization]),[
    ['GET','/healthz','localhost:' + good.port,undefined],
  ]);

  const redirect = await listener(t, (_req,res) => {
    res.writeHead(302,{location:old.origin + '/healthz'}); res.end();
  });
  const large = await listener(t, (_req,res) => json(res,{ ...expected, payload:'0'.repeat(2100) }));
  const wrong = await listener(t, (_req,res) => json(res,{ ...expected, productionReady:true }));
  for (const found of [redirect,large,wrong]) {
    const bad = await panel(t,{ legacyAdmin:old.origin + '/unchanged-entry', candidatePort:found.port, adminToken:secret });
    const res = await (await request(bad,'/panel/status')).json();
    assert.equal(res.preview.state,'mismatch');
    assert.equal(res.preview.url,null);
    assert.deepEqual(res.preview.admission,{state:'unavailable'});
    assert.deepEqual(found.requests.map(r => [r.method,r.path,r.headers.authorization]),[['GET','/healthz',undefined]]);
  }
  assert.deepEqual(old.requests,[]);
});

test('actual writes require matching Origin, fetch metadata and a panel token; only the fixed candidate is reached', async t => {
  const old = await listener(t);
  const preview = await candidate(t);
  const url = await panel(t,{ legacyAdmin:old.origin, candidatePort:preview.port, adminToken:secret });
  const statusResponse = await request(url,'/panel/status');
  const statusText = await statusResponse.text();
  const admission = JSON.parse(statusText).preview.admission;
  assert.ok(!statusText.includes(secret), 'never leak the candidate bearer in the panel');
  assert.equal(admission.open,true);
  assert.match(admission.csrf,/^[a-f0-9]{64}$/);
  assert.notEqual(admission.csrf,secret);
  const post = (action, headers, body) => request(url,'/panel/admissions/' + action,{method:'POST',headers,body});
  const own = {'Origin':url,'Sec-Fetch-Site':'same-origin','x-florr-panel-csrf':admission.csrf };
  for (const headers of [
    {...own,'Origin':'https://other.invalid'}, {...own,'Origin':undefined},
    {...own,'Sec-Fetch-Site':'same-site'}, {...own,'x-florr-panel-csrf':secret},
  ]) assert.equal((await post('close',headers)).status,403);
  assert.equal((await post('close',own,'not-empty')).status,400);
  assert.equal((await post('close?redirect=' + old.origin,own)).status,405);
  assert.equal((await post('reset',own)).status,405);
  assert.equal(preview.requests.length,2);
  assert.deepEqual(await (await post('close',own)).json(),{state:'available',open:false});
  assert.deepEqual(await (await post('open',own)).json(),{state:'available',open:true});
  assert.deepEqual(preview.requests.map(({method,path,headers})=>[method,path,Boolean(headers.authorization)]),[
    ['GET','/healthz',false],['GET','/internal/admin/admissions',true],
    ['GET','/healthz',false],['POST','/internal/admin/admissions/close',true],
    ['GET','/healthz',false],['POST','/internal/admin/admissions/open',true],
  ]);
  assert.deepEqual(old.requests,[]);
});

test('rejects unsafe configured links and does not report a stale preview as online', async t => {
  for (const legacyAdmin of ['javascript:alert(1)','http://public.invalid','https://u:p@example.test/admin',
    'https://example.test/admin?token=abc','https://example.test/admin#some-state','http://localhost:17011/']) {
    await assert.rejects(startDualAdmin({legacyAdmin,candidatePort:17011}));
  }
  await assert.rejects(startDualAdmin({candidatePort:80}));
  await assert.rejects(startDualAdmin({candidatePort:17011,port:17011}));
  await assert.rejects(startDualAdmin({adminToken:'BAD'}));
  const temporary = http.createServer();
  temporary.listen(0,'127.0.0.1');
  await once(temporary,'listening');
  const candidatePort = temporary.address().port;
  await new Promise(resolve => temporary.close(resolve));
  const url = await panel(t,{ candidatePort });
  const status = await (await request(url,'/panel/status')).json();
  assert.equal(status.preview.state,'unavailable');
  assert.equal(status.preview.url,null);
});

test('desktop and mobile browser use separate sections and candidate-only admissions controls', {
  skip:!process.env.WORLD_BROWSER, timeout:25000,
}, async t => {
  const { chromium, devices } = await import('playwright-core');
  const old = await listener(t);
  const preview = await candidate(t);
  const url = await panel(t,{ legacyAdmin:old.origin + '/unchanged-entry', candidatePort:preview.port, adminToken:secret });
  const browser = await chromium.launch({ executablePath:process.env.WORLD_BROWSER, args:['--no-proxy-server'] });
  t.after(() => browser.close());
  for (const size of [1250, 390, 320]) {
    const viewport = { width:size, height:850 };
    const context = await browser.newContext(size < 700 ? { ...devices['iPhone 13'], viewport } : { viewport });
    const page = await context.newPage();
    await page.goto(url);
    const stable = page.getByRole('region',{name:'旧版',exact:true});
    const next = page.getByRole('region',{name:'新版',exact:true});
    await next.getByText('本机候选端已响应（仅单人预览）').waitFor();
    assert.equal(await stable.getByRole('link',{name:'打开旧版管理面板'}).getAttribute('href'),old.origin + '/unchanged-entry');
    assert.equal(await next.getByRole('link',{name:'打开本机预览'}).getAttribute('href'),preview.origin + '/');
    assert.equal(await page.evaluate(()=> document.documentElement.scrollWidth <= innerWidth),true);
    await next.getByRole('button',{name:'刷新新版状态'}).click();
    await next.getByText('本机候选端已响应（仅单人预览）').waitFor();
    page.once('dialog', d => d.dismiss());
    await next.getByRole('button',{name:'暂停新连接'}).click();
    assert.equal(await next.getByRole('button',{name:'暂停新连接'}).isEnabled(),true);
    page.once('dialog', d => d.accept());
    await next.getByRole('button',{name:'暂停新连接'}).click();
    await next.getByText('已暂停新连接',{exact:true}).waitFor();
    await next.getByRole('button',{name:'允许新连接'}).click();
    await next.getByText('允许新连接',{exact:true}).first().waitFor();
    assert.equal(await next.getByRole('button',{name:'部署 / 重启'}).isDisabled(),true);
    await context.close();
  }
  assert.deepEqual(old.requests,[]);
});

test('panel recognizes the real C++ loopback gateway and changes only its admissions when enabled', {
  skip:!(process.env.WORLD_CANDIDATE_ASSETS && process.env.WORLD_CANDIDATE_GATEWAY_BINARY),
  timeout:15000,
}, async t => {
  const { startCandidateLocalGateway } = await import('../../tools/candidate/local-gateway.mjs');
  // A generated fixture credential only; never use the deployed credential.
  const injected = process.env.WORLD_DUAL_PANEL_TEST_WRITES === '1';
  const gateway = await startCandidateLocalGateway({
    assets:process.env.WORLD_CANDIDATE_ASSETS,
    binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY,
    ...(injected ? { adminToken:secret } : {}),
  });
  t.after(gateway.close);
  const old = await listener(t);
  const url = await panel(t,{ legacyAdmin:old.origin+'/unchanged-entry', candidatePort:Number(new URL(gateway.url).port),
    ...(injected ? { adminToken:secret } : {}) });
  const state = await (await request(url,'/panel/status')).json();
  assert.equal(state.preview.state,'verified');
  assert.equal(state.preview.url,gateway.url + '/');
  if (!injected) {
    assert.equal(state.preview.admission.state,'unconfigured');
    return;
  }
  assert.equal(state.preview.admission.state,'available');
  const headers = { Origin:url, 'Sec-Fetch-Site':'same-origin',
    'x-florr-panel-csrf':state.preview.admission.csrf };
  for (const [action, open] of [['close',false],['open',true]]) {
    const response = await request(url,'/panel/admissions/' + action,{method:'POST',headers});
    assert.equal(response.status,200);
    assert.deepEqual(await response.json(),{state:'available',open});
    assert.equal((await (await request(url,'/panel/status')).json()).preview.admission.open,open);
  }
  if (process.env.WORLD_BROWSER) {
    const { chromium, devices } = await import('playwright-core');
    const browser = await chromium.launch({ executablePath:process.env.WORLD_BROWSER,
      args:['--no-proxy-server'] });
    try {
      const context = await browser.newContext({ ...devices['iPhone 13'], viewport:{ width:390,height:844 } });
      const page = await context.newPage();
      await page.goto(url);
      const next = page.getByRole('region',{name:'新版',exact:true});
      await next.getByText('本机候选端已响应（仅单人预览）').waitFor();
      page.once('dialog', d => d.accept());
      await next.getByRole('button',{name:'暂停新连接'}).click();
      await next.getByText('已暂停新连接',{exact:true}).waitFor();
      assert.equal((await (await request(url,'/panel/status')).json()).preview.admission.open,false);
      await next.getByRole('button',{name:'允许新连接'}).click();
      await next.getByText('允许新连接',{exact:true}).first().waitFor();
      assert.equal((await (await request(url,'/panel/status')).json()).preview.admission.open,true);
    } finally {
      await browser.close();
    }
  }
  assert.deepEqual(old.requests,[],'candidate controls contacted the old service');
});
