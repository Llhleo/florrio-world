import assert from 'node:assert/strict';
import http from 'node:http';
import { randomBytes } from 'node:crypto';
import { once } from 'node:events';
import test from 'node:test';

const origin='https://beta.example.org', host=new URL(origin).host;
const code=randomBytes(24).toString('base64url');
const wsPath='/world/socket/world-map-0';
function request(port,{ method='GET', path='/', headers={}, body='' }={}) {
  return new Promise((resolve,reject)=>{
    const req=http.request({host:'127.0.0.1',port,method,path,headers:{Host:host,...headers}},res=>{
      let result='';
      res.on('data',d=> { result+=d; });
      res.on('end',()=>resolve({status:res.statusCode, headers:res.headers, body:result}));
    });
    req.on('upgrade',(res,socket)=>{socket.destroy();resolve({status:res.statusCode});});
    req.on('error',reject);
    req.setTimeout(3000,()=>req.destroy(new Error('beta request timed out')));
    req.end(body);
  });
}
test('private edge requires session for JS/WASM and WS and excludes administration even for authorized users',async t=>{
  const { createPrivateBetaEdge } = await import('../../tools/candidate/private-beta.mjs');
  const seen=[];
  const backend=http.createServer((req,res)=>{
    seen.push(req.headers);
    res.writeHead(200,{'Content-Security-Policy':`connect-src 'self' ws://localhost:${backend.address().port}`}).end('client');
  });
  backend.once('upgrade',(req,socket)=>{
    seen.push(req.headers);
    socket.end('HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n');
  });
  backend.listen(0,'127.0.0.1');
  await once(backend,'listening');
  const gateway='http://localhost:'+backend.address().port;
  const edge=await createPrivateBetaEdge({origin,code,gateway});
  t.after(async()=>{ await edge.close(); backend.close(); });
  const get=opts=>request(edge.port,opts);
  const upgrade={
    Connection:'Upgrade', Upgrade:'websocket', Origin:origin,
    'Sec-WebSocket-Key':'dGhlIHNhbXBsZSBub25jZQ==','Sec-WebSocket-Version':'13',
  };
  assert.match((await get()).body,/试玩访问码/);
  for (const path of ['/bootstrap.js','/client.js','/client.wasm'])
    assert.equal((await get({path})).status,401);
  assert.equal((await get({path:wsPath,headers:upgrade})).status,403);
  const login={method:'POST',path:'/beta/login',headers:{Origin:origin,'Content-Type':'application/x-www-form-urlencoded'}};
  assert.equal((await get({...login,headers:{...login.headers,Origin:'https://example.org'},body:'code='+code})).status,403);
  assert.equal((await get({...login,body:'code='+randomBytes(24).toString('base64url')})).status,403);
  const auth=await get({...login,body:'code='+code});
  assert.equal(auth.status,303);
  const [cookie]=auth.headers['set-cookie'];
  assert.match(cookie,/^__Host-florr-beta=.{32}; Path=\/; Secure; HttpOnly; SameSite=Strict;/);
  const headers={Cookie:cookie.split(';')[0],Authorization:'do not forward'};
  assert.equal((await get({headers:{...headers,Host:'example.org'}})).status,403);
  assert.equal((await get({path:'/internal/admin/admissions',headers})).status,404);
  assert.equal((await get({path:'/client.wasm?anything',headers})).status,404);
  const asset=await get({path:'/client.wasm',headers});
  assert.equal(asset.status,200);
  assert.match(asset.headers['content-security-policy'],/wss:\/\/beta\.example\.org/);
  assert.equal(seen[0].cookie,undefined);
  assert.equal(seen[0].authorization,undefined);
  assert.equal(seen[0].host,new URL(gateway).host);
  assert.equal((await get({path:wsPath,headers:{...upgrade,...headers,Origin:'https://example.org'}})).status,403);
  assert.equal((await get({path:wsPath,headers:{...upgrade,...headers}})).status,101);
  assert.equal(seen[1].origin,gateway);
});

const productionInputs={
  assets:process.env.WORLD_CANDIDATE_ASSETS,
  binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY,
};
test('private beta launches its optional admin-enabled child on a separate loopback port', {
  skip:!Object.values(productionInputs).every(Boolean),timeout:20000,
},async t=>{
  const {spawn}=await import('node:child_process');
  const {mkdtemp,mkdir,writeFile,rm}=await import('node:fs/promises');
  const {tmpdir}=await import('node:os');
  const {join}=await import('node:path');
  const {createInterface}=await import('node:readline');
  async function reserve(){
    const probe=http.createServer();
    probe.listen(0,'127.0.0.1');
    await once(probe,'listening');
    return probe;
  }
  const [edgeProbe,gatewayProbe]=await Promise.all([reserve(),reserve()]);
  const edge=edgeProbe.address().port,gateway=gatewayProbe.address().port;
  await Promise.all([edgeProbe,gatewayProbe].map(s=>new Promise(resolve=>s.close(resolve))));
  const dir=await mkdtemp(join(tmpdir(),'florr-beta-admissions-'));
  const save=join(dir,'save'),codeFile=join(dir,'code');
  await mkdir(save,{mode:0o700});
  await writeFile(codeFile,code,{mode:0o600});
  const token=randomBytes(32).toString('hex');
  const child=spawn(process.execPath,['tools/candidate/private-beta.mjs','--origin',origin,
    '--assets',productionInputs.assets,'--binary',productionInputs.binary,'--access-code-file',codeFile,
    '--save-dir',save,'--port',String(edge),'--gateway-port',String(gateway),'--loopback-tls-tunnel'],
    {env:{...process.env,FLORR_CANDIDATE_ADMIN_TOKEN:token},stdio:['ignore','pipe','pipe']});
  t.after(async()=>{
    if(child.exitCode===null && child.signalCode===null) {
      child.kill();
      await once(child,'close');
    }
    await rm(dir,{recursive:true,force:true});
  });
  let stderr='';
  child.stderr.on('data',chunk=>stderr+=chunk);
  const lines=createInterface({input:child.stdout});
  const line=await Promise.race([
    once(lines,'line',{signal:AbortSignal.timeout(12000)}).then(r=>r[0]),
    once(child,'close').then(()=>{throw Error('Private beta did not start: '+stderr);}),
  ]);
  assert.match(line,/Private beta edge listening/);
  const internal='/internal/admin/admissions';
  assert.equal((await request(edge,{path:internal})).status,404,'The new owner edge must not expose admin operations');
  const target='http://localhost:'+gateway+internal;
  assert.equal((await fetch(target)).status,403);
  const headers={Authorization:'Bearer '+token};
  const state=async()=>await (await fetch(target,{headers})).json();
  assert.deepEqual(await state(),{ok:true,admissionsOpen:true});
  assert.equal((await fetch(target+'/close',{method:'POST',headers})).status,200);
  assert.deepEqual(await state(),{ok:true,admissionsOpen:false});
});

test('invited multiplayer logins do not revoke one another and are bounded',async t=>{
  const {createPrivateBetaEdge}=await import('../../tools/candidate/private-beta.mjs');
  const backend=http.createServer((_,res)=>res.end('authorized game'));
  backend.listen(0,'127.0.0.1');
  await once(backend,'listening');
  const edge=await createPrivateBetaEdge({origin,code,gateway:'http://localhost:'+backend.address().port,multiplayer:true});
  t.after(async()=>{ await edge.close(); await new Promise(resolve=>backend.close(resolve)); });
  const login=Cookie=>request(edge.port,{method:'POST',path:'/beta/login',
    headers:{Origin:origin,'Content-Type':'application/x-www-form-urlencoded',...(Cookie?{Cookie}:{})},body:'code='+code});
  const cookie=res=>res.headers['set-cookie'][0].split(';')[0];
  const play=Cookie=>request(edge.port,{path:'/client.wasm',headers:{Cookie}});
  const a=cookie(await login()), b=cookie(await login());
  assert.notEqual(a,b);
  assert.equal((await play(a)).status,200);
  assert.equal((await play(b)).status,200);
  const anew=cookie(await login(a));
  assert.notEqual(a,anew);
  assert.equal((await play(a)).status,401);
  assert.equal((await play(anew)).status,200);
  assert.equal((await play(b)).status,200);
  for (let i=2;i<16;i++) assert.equal((await login()).status,303);
  assert.equal((await login()).status,503);
  assert.equal((await play(b)).status,200);
});

test('public mode fails closed against owner-only, unverified or outdated workers',async t=>{
  const {createPrivateBetaEdge}=await import('../../tools/candidate/private-beta.mjs');
  const backend=http.createServer((_,res)=>res.end(JSON.stringify(
    {ok:true,scope:'loopback',build:'cf6185d2',singleGuest:false,productionReady:false})));
  backend.listen(0,'127.0.0.1');
  await once(backend,'listening');
  t.after(()=>backend.close());
  const gateway='http://localhost:'+backend.address().port;
  const options={origin,gateway,publicAccess:true};
  await assert.rejects(createPrivateBetaEdge(options),/multiplayer/i);
  await assert.rejects(createPrivateBetaEdge({...options,multiplayer:true}),/worker/i);
});

test('public game needs no invitation/session for either exact origin; no admin or credential forwarding',async t=>{
  const {createPrivateBetaEdge}=await import('../../tools/candidate/private-beta.mjs');
  const seen=[];
  const backend=http.createServer((req,res)=>{
    if(req.url==='/healthz') return res.end(JSON.stringify({
      ok:true,scope:'loopback',build:'cf6185d2',singleGuest:false,publicMultiplayer:true,productionReady:false}));
    seen.push(req.headers);
    res.writeHead(200,{'Content-Security-Policy':"connect-src 'self' ws://localhost:"+backend.address().port}).end('native');
  });
  backend.on('upgrade',(req,socket)=>{
    seen.push(req.headers);
    socket.end('HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n');
  });
  backend.listen(0,'127.0.0.1');
  await once(backend,'listening');
  t.after(()=>backend.close());
  const gateway='http://localhost:'+backend.address().port;
  // These Host/Origin headers go only to our synthetic loopback servers.
  for (const host of ['m28.xn--0iv.gay','192.0.2.1:19447']) {
    const origin='https://'+host;
    const edge=await createPrivateBetaEdge({origin,gateway,multiplayer:true,publicAccess:true});
    t.after(edge.close);
    const get=(path='/',headers={},method='GET')=>request(edge.port,{method,path,headers:{Host:host,...headers}});
    const legacy={Cookie:'__Host-florr-beta=old; session=ignored',Authorization:'Bearer not-forwarded'};
    const upgrade={Connection:'Upgrade',Upgrade:'websocket',Origin:origin,
      'Sec-WebSocket-Key':'dGhlIHNhbXBsZSBub25jZQ==','Sec-WebSocket-Version':'13'};
    for(const path of ['/','/client.js','/client.wasm','/world/discovery/server/world-map-0']) {
      const response=await get(path);
      assert.equal(response.status,200);
      assert.equal(response.body,'native');
      assert.equal(response.headers['set-cookie'],undefined);
      assert.ok(response.headers['content-security-policy'].includes('wss://'+host));
    }
    assert.equal((await get('/',legacy)).body,'native');
    assert.equal((await get('/beta/login',{Origin:origin},'POST')).status,405);
    for(const path of ['/healthz','/internal/admin/admissions','/internal/admin/players','/admin/','/client.wasm?x'])
      assert.equal((await get(path,legacy)).status,404);
    assert.equal((await get('/',{Origin:'https://wrong.example'})).status,403);
    assert.equal((await get('/',{Host:'wrong.example'})).status,403);
    assert.equal((await get(wsPath,{...upgrade,Origin:'https://wrong.example'})).status,403);
    assert.equal((await get('/internal/admin/admissions',upgrade)).status,403);
    assert.equal((await get(wsPath,upgrade)).status,101);
    assert.equal((await get('/world/socket/world-latency',{...upgrade,...legacy})).status,101);
    assert.ok(seen.every(headers=>!headers.cookie && !headers.authorization && headers.host===new URL(gateway).host));
  }
});
