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
