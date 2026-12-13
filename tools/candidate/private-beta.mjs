import { createHash, randomBytes, timingSafeEqual } from 'node:crypto';
import { once } from 'node:events';
import { lstat, readFile } from 'node:fs/promises';
import http from 'node:http';
import https from 'node:https';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { startCandidateLocalGateway } from './local-gateway.mjs';

const secretPattern=/^[A-Za-z0-9_-]{32}$/;
const cookieName='__Host-florr-beta';
const sockets=new Set(['/world/socket/world-map-0','/world/socket/world-latency']);
const assets=new Set(['/', '/bootstrap.js','/client.js','/client.wasm','/world/discovery/server/world-map-0',
  '/world/discovery/endpoint/latency/findEach/',
  ...Array.from({length:10},(_,i)=>'/world/discovery/endpoint/florrio-map-'+i+'-green/findEach/')]);
const loginPage=`<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Florr 新版试玩</title>
<style>body{font:16px system-ui;background:#22252a;color:#fff;max-width:24rem;margin:12vh auto;padding:1.25rem}
label,input,button{display:block}input,button{font:inherit;box-sizing:border-box;width:100%;margin-top:.7rem;padding:.7rem;border-radius:.5rem}</style>
<h1>Florr 新版试玩</h1><p>仅供受邀玩家测试。进度不与旧服共用。</p>
<form method="post" action="/beta/login"><label>试玩访问码
<input name="code" type="password" required maxlength="32" autocomplete="off" spellcheck="false" autocapitalize="none"></label>
<button>进入新版</button></form></html>`;
const noCache={'Cache-Control':'private, no-store','Referrer-Policy':'no-referrer','X-Content-Type-Options':'nosniff'};
const equal=(a,b)=> typeof a==='string' && secretPattern.test(a) && timingSafeEqual(Buffer.from(a),Buffer.from(b));

// Refuse to open a public edge over a stale worker that might hand the
// first anonymous browser the owner's save. Health is loopback-only.
async function verifyPublicWorker(upstream) {
  const response=await new Promise((resolve,reject)=>{
    const req=http.get({host:'127.0.0.1',port:upstream.port,path:'/healthz',agent:false,
      headers:{Host:upstream.host},signal:AbortSignal.timeout(5000)},resolve);
    req.once('error',reject);
  });
  let data='';
  for await (const chunk of response.setEncoding('utf8')) {
    data+=chunk;
    if (data.length>1024) throw new Error('Invalid candidate worker health');
  }
  const state=JSON.parse(data);
  if (response.statusCode!==200 || state?.ok!==true || state.scope!=='loopback' ||
      state.build!=='cf6185d2' || state.singleGuest!==false || state.publicMultiplayer!==true)
    throw new Error('Public multiplayer requires an updated candidate worker with isolated guest saves');
}

export async function createPrivateBetaEdge({origin,code,gateway,port=0,tls,multiplayer=false,
  publicAccess=process.env.FLORR_PUBLIC_MULTIPLAYER==='1'}={}) {
  if (typeof publicAccess!=='boolean' || (publicAccess && multiplayer!==true))
    throw new Error('Public access requires isolated multiplayer');
  const outside=new URL(origin), upstream=new URL(gateway);
  if (outside.protocol!=='https:' || outside.origin!==origin || (!publicAccess && !secretPattern.test(code)) ||
      upstream.protocol!=='http:' || upstream.hostname!=='localhost' || upstream.origin!==gateway || !upstream.port)
    throw new Error('Expected exact HTTPS origin, a random access code and a loopback gateway');
  if (publicAccess) await verifyPublicWorker(upstream);
  const maxAge=2*60*60;
  const sameHost=req=>req.headersDistinct.host?.length===1 && req.headers.host===outside.host;
  const sameOrigin=req=>req.headersDistinct.origin?.length===1 && req.headers.origin===origin;
  const sessions=new Map(), connectionSet=new Set(), activeSockets=new Set();
  const revoke=session=>{
    sessions.delete(session.token);
    for (const socket of session.sockets) socket.destroy();
  };
  const authenticated=req=>{
    const matches=(req.headers.cookie||'').split(';').map(x=>x.trim()).filter(x=>x.startsWith(cookieName+'='));
    if (matches.length!==1) return;
    const session=sessions.get(matches[0].slice(cookieName.length+1));
    if (!session) return;
    if (Date.now()>=session.expires) { revoke(session); return; }
    return session;
  };
  const reply=(res,status,headers={},body='')=>res.writeHead(status,{...noCache,...headers}).end(body);
  const onRequest=async(req,res)=>{
    if (!sameHost(req) || (req.headersDistinct.origin && !sameOrigin(req))) return reply(res,403);
    if (!publicAccess && req.url==='/beta/login' && req.method==='POST') {
      if (!sameOrigin(req) || req.headers['content-type']!=='application/x-www-form-urlencoded') return reply(res,403);
      let payload='';
      try {
        for await (const part of req.setEncoding('utf8')) {
          payload+=part;
          if (payload.length>42) break;
        }
        if (!/^code=[A-Za-z0-9_-]{32}$/.test(payload) || !equal(payload.slice(5),code)) return reply(res,403);
      } catch { req.destroy(); return; }
      for (const existing of sessions.values()) {
        if (!multiplayer || Date.now()>=existing.expires) revoke(existing);
      }
      const prior=authenticated(req);
      if (prior) revoke(prior);
      if (sessions.size>=16) return reply(res,503);
      const session={token:randomBytes(24).toString('base64url'),expires:Date.now()+maxAge*1000,sockets:new Set()};
      sessions.set(session.token,session);
      return reply(res,303,{Location:'/', 'Set-Cookie':cookieName+'='+session.token+'; Path=/; Secure; HttpOnly; SameSite=Strict; Max-Age='+maxAge});
    }
    if (!['GET','HEAD'].includes(req.method)) return reply(res,405);
    if (!assets.has(req.url)) return reply(res,404);
    if (!publicAccess && !authenticated(req)) {
      if (req.url!=='/') return reply(res,401);
      // no-referrer makes a browser form's Origin opaque in Chromium.
      // Limit the login referrer to this exact origin instead.
      return reply(res,200,{'Referrer-Policy':'same-origin','Content-Type':'text/html; charset=utf-8','Content-Security-Policy':
        "default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'; base-uri 'none'"},
        req.method==='HEAD'?'':loginPage);
    }
    const proxy=http.request({host:'127.0.0.1',port:upstream.port,path:req.url,method:req.method,
      headers:{Host:upstream.host},agent:false},remote=>{
      if (res.destroyed) return remote.destroy();
      const headers={...noCache};
      for (const field of ['content-length','content-type','cross-origin-resource-policy'])
        if (remote.headers[field]) headers[field]=remote.headers[field];
      if (remote.headers['content-security-policy'])
        headers['Content-Security-Policy']=remote.headers['content-security-policy'].replace('ws://'+upstream.host,'wss://'+outside.host);
      res.writeHead(remote.statusCode,headers);
      remote.on('error',()=>res.destroy());
      remote.pipe(res);
    });
    res.once('close',()=>proxy.destroy());
    proxy.setTimeout(8000,()=>proxy.destroy());
    proxy.on('error',()=>{ if (!res.headersSent && !res.destroyed) reply(res,502); else res.destroy(); });
    proxy.end();
  };
  const options={maxHeaderSize:8192,requestTimeout:6000,headersTimeout:5000,keepAliveTimeout:3000};
  const listener=(req,res)=>onRequest(req,res).catch(()=>{ if (!res.headersSent) reply(res,500); else res.destroy(); });
  const server=tls ? https.createServer({...options,...tls},listener):http.createServer(options,listener);
  // Bound HTTP/TLS handshakes and probes independently from established
  // public game streams. Only a verified upstream upgrade adds headroom.
  const publicGames=new Set();
  const refreshBudget=()=>{server.maxConnections=48+publicGames.size;};
  refreshBudget();
  server.on('connection', socket=>{
    connectionSet.add(socket); socket.once('close',()=>connectionSet.delete(socket));
  });
  server.on('upgrade',(req,client,head)=>{
    const deny=(status='403 Forbidden')=>client.end('HTTP/1.1 '+status+'\r\nConnection: close\r\nContent-Length: 0\r\n\r\n');
    const key=req.headers['sec-websocket-key'], session=publicAccess ? null : authenticated(req);
    if (req.method!=='GET' || !sameOrigin(req) || !sameHost(req) || (!publicAccess && !session) ||
        !sockets.has(req.url) || req.headers.upgrade?.toLowerCase()!=='websocket' || head.length ||
        req.headersDistinct['sec-websocket-protocol'] || req.headers['sec-websocket-version']!=='13' ||
        req.headersDistinct['sec-websocket-key']?.length!==1 || !/^[A-Za-z0-9+/]{22}==$/.test(key)) return deny();
    if (activeSockets.size-publicGames.size>=(multiplayer?32:8) || session?.sockets.size>=8)
      return deny('503 Service Unavailable');
    activeSockets.add(client);
    session?.sockets.add(client);
    const expiry=session ? setTimeout(()=>client.destroy(),session.expires-Date.now()) : undefined;
    client.setTimeout(0);
    const proxy=http.request({host:'127.0.0.1',port:upstream.port,path:req.url,agent:false,headers:{
      Host:upstream.host, Origin:gateway, Connection:'Upgrade', Upgrade:'websocket',
      'Sec-WebSocket-Key':key,'Sec-WebSocket-Version':'13',
    }});
    let remoteSocket;
    client.on('error',()=>client.destroy());
    client.once('close',()=>{
      clearTimeout(expiry);
      activeSockets.delete(client);
      session?.sockets.delete(client);
      if (publicGames.delete(client)) refreshBudget();
      proxy.destroy();
      remoteSocket?.destroy();
    });
    proxy.setTimeout(5000,()=>proxy.destroy());
    proxy.on('error',()=>{if (!client.destroyed) deny('502 Bad Gateway');});
    proxy.on('response',response=>{
      response.resume();
      if (!client.destroyed) deny(response.statusCode===503?'503 Service Unavailable':'502 Bad Gateway');
    });
    proxy.on('upgrade',(res,remote,buffer)=>{
      remoteSocket=remote;
      const accept=res.headers['sec-websocket-accept'];
      const expected=createHash('sha1').update(key+'258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
      if (client.destroyed || res.statusCode!==101 || accept!==expected) {
        remote.destroy();
        if (!client.destroyed) deny('502 Bad Gateway');
        return;
      }
      if (publicAccess && req.url==='/world/socket/world-map-0') {
        publicGames.add(client);
        refreshBudget();
      }
      remote.setTimeout(0);
      remote.on('error',()=>client.destroy());
      remote.once('close',()=>client.end());
      client.write('HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n'+
        'Sec-WebSocket-Accept: '+accept+'\r\n\r\n');
      if (buffer.length) client.write(buffer);
      client.pipe(remote).pipe(client);
    });
    proxy.end();
  });
  server.listen(port,'127.0.0.1');
  await once(server,'listening');
  return {port:server.address().port,close:()=>new Promise(resolve=>{
    server.close(resolve);
    for (const socket of connectionSet) socket.destroy();
  })};
}

if (process.argv[1] && pathToFileURL(process.argv[1]).href===import.meta.url) {
  let worker,edge;
  try {
    const {values:v}=parseArgs({options:{
      origin:{type:'string'},'access-code-file':{type:'string'}, assets:{type:'string'},binary:{type:'string'},
      'save-dir':{type:'string'}, 'guest-dir':{type:'string'}, port:{type:'string'}, 'gateway-port':{type:'string'}, 'loopback-tls-tunnel':{type:'boolean'}, 'private-https-startup':{type:'boolean'},
    }});
    if (!v['loopback-tls-tunnel'] || !v['save-dir'] || !/^\d{1,5}$/.test(v.port) || +v.port<1024 || +v.port>65535)
      throw new Error('Beta requires a dedicated save directory, high port and explicit HTTPS tunnel flag');
    // The companion can reach the existing worker directly on a fixed
    // loopback port. The public edge's allowlist remains unchanged.
    const rawGateway=v['gateway-port'];
    if (rawGateway!==undefined && (!/^[1-9]\d{3,4}$/.test(rawGateway) ||
                                  +rawGateway<1024 || +rawGateway>65535 || +rawGateway===+v.port))
      throw new Error('Candidate admin worker requires a separate high loopback port');
    const gatewayPort=rawGateway===undefined ? 0 : +rawGateway;
    const publicAccess=process.env.FLORR_PUBLIC_MULTIPLAYER==='1';
    let code;
    if (!publicAccess) {
      const codeFile=await lstat(v['access-code-file']);
      if (!codeFile.isFile() || (codeFile.mode&0o077) || codeFile.size>34)
        throw new Error('Access-code file must be private and regular');
      code=(await readFile(v['access-code-file'],'utf8')).trim();
    }
    worker=await startCandidateLocalGateway({
      assets:v.assets,binary:v.binary,saveDirectory:v['save-dir'],guestDirectory:v['guest-dir'],betaOrigin:v.origin,port:gatewayPort,
      adminToken:gatewayPort ? process.env.FLORR_CANDIDATE_ADMIN_TOKEN || undefined : undefined,
      privateHttpsStartup:v['private-https-startup']===true});
    edge=await createPrivateBetaEdge({origin:v.origin,code,gateway:worker.url,port:+v.port,multiplayer:Boolean(v['guest-dir'])});
    console.log((publicAccess?'Public multiplayer':'Private beta')+' edge listening on 127.0.0.1:'+edge.port);
    const close=async()=>{ await edge.close(); await worker.close(); };
    process.once('SIGTERM',close);
    process.once('SIGINT',close);
    await worker.exited;
    await edge.close();
  } catch (error) {
    await edge?.close();
    await worker?.close();
    console.error(error.message);
    process.exitCode=1;
  }
}
