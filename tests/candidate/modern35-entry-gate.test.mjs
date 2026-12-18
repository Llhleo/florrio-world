import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { createHash } from 'node:crypto';
import { chromium } from 'playwright-core';
import { createServer } from 'node:http';
import path from 'node:path';
import test from 'node:test';
import { canonicalNativeLoopback, isLocalGuestSocket, nativeGateOutcome, observeLocalGameSockets, probeNativeEntry } from '../../tools/candidate/modern35-entry-gate.mjs';

const browser=process.env.WORLD_BROWSER;
const assets=process.env.WORLD_MODERN35_ASSETS;
const proof={assetPairVerified:true,guestClicked:true,manualAuthPrompt:false,readyClicked:true,
  localGameplaySocket:true,actorOnGarden:true};
test('black-box target cannot be production, an alias, redirected path, custom socket or third-party service',()=>{
  for(const wrong of [
    'https://m28.example','http://127.1:99','http://127.0.0.1:8080/path','https://127.0.0.1:1443/',
    'http://127.0.0.1:8080?x=y','http://guest@127.0.0.1:8080','http://2130706433:8080',
    'http://localhost','file:///tmp/index.html',
  ])assert.throws(()=>canonicalNativeLoopback(wrong),/canonical/);
  const origin=canonicalNativeLoopback('http://127.0.0.1:9987');
  assert.equal(isLocalGuestSocket(origin,'ws://127.0.0.1:9987/world/socket/world-map-0'),true);
  for(const wrong of [
    'wss://127.0.0.1:9987/world/socket/world-map-0','ws://localhost:9987/world/socket/world-map-0',
    'ws://127.0.0.1:443/','wss://florr.io/','ws://127.0.0.1:9987/admin','ws://127.0.0.1:9987/world/socket/world-map-0?x=1',
  ])assert.equal(isLocalGuestSocket(origin,wrong),false,wrong);
});
test('a lobby, Wasm-less lookalike, or identity-only socket can’t satisfy native first scene, never auto-deploys',()=>{
  for(const [setting,value,why] of [
    ['assetPairVerified',false,'asset-pair-not-verified'],
    ['guestClicked',false,'native-guest-unavailable'],
    ['manualAuthPrompt',true,'native-account-link-required'],
    ['readyClicked',false,'native-ready-unavailable'],
    ['localGameplaySocket',false,'local-gameplay-socket-unverified'],
    ['actorOnGarden',false,'native-first-scene-unverified'],
  ]){
    const report=nativeGateOutcome({...proof,[setting]:value});
    assert.equal(report.result,why);assert.equal(report.firstSceneVerified,false);assert.equal(report.canDeploy,false);
  }
  assert.equal(nativeGateOutcome(proof).firstSceneVerified,true);
  assert.equal(nativeGateOutcome(proof).canDeploy,false);
});
async function serve(t,files) {
  const server=createServer((req,res)=>{
    const hit=files.get(req.url);
    if(!hit)return res.writeHead(404).end();
    const [type,body]=hit;
    res.writeHead(200,{'content-type':type,'content-length':Buffer.byteLength(body),
      'content-security-policy':"default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; connect-src 'self'; style-src 'unsafe-inline'; img-src 'self' data: blob:; font-src 'self'; base-uri 'none'"});
    res.end(body);
  });
  await new Promise((resolve,reject)=>{server.once('error',reject);server.listen(0,'127.0.0.1',resolve);});
  t.after(()=>new Promise(resolve=>{server.close(resolve);server.closeAllConnections();}));
  return 'http://127.0.0.1:'+server.address().port;
}
test('lookalike offering an incorrect executable is stopped before any browser click',{
  skip:!browser,timeout:30000,
},async t=>{
  const origin=await serve(t,new Map([
    ['/',['text/html','<!doctype html><canvas width="400" height="240" id="canvas"></canvas><script src="/client.js"></script>']],
    ['/client.js',['text/javascript',`const c=document.querySelector('canvas').getContext('2d');
      for(const [i,v] of ['Play as guest','Ready','Garden','Lvl 1','Probe35'].entries())c.fillText(v,20,24+20*i);`]],
  ]));
  const report=await probeNativeEntry({origin,executablePath:browser,phaseMs:2500});
  assert.equal(report.result,'asset-pair-not-verified');
  assert.equal(report.firstSceneVerified,false);
  assert.equal(report.guestClicked,false);
});
test('socket observation distinguishes actual same-origin game replies from requested or latency paths',{
  skip:!browser,timeout:30000,
},async t=>{
  const server=createServer((_req,res)=>res.writeHead(200,{'Content-Type':'text/html'}).end('<!doctype html><p>Local WebSocket control</p>'));
  server.on('upgrade',(req,socket)=>{
    if(!/^\/world\/socket\/world-(latency|map-0)$/.test(req.url)){socket.end();return;}
    const key=req.headers['sec-websocket-key'];
    const accept=createHash('sha1').update(key+'258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
    socket.write('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: '+accept+'\r\n\r\n');
    socket.write(Buffer.from([0x81,1,97]));
    socket.setTimeout(500,()=>socket.destroy());
  });
  await new Promise((resolve,reject)=>{server.once('error',reject);server.listen(0,'127.0.0.1',resolve);});
  t.after(()=>new Promise(resolve=>{server.close(resolve);server.closeAllConnections();}));
  const headless=await chromium.launch({executablePath:browser,args:['--no-proxy-server','--disable-quic']});t.after(()=>headless.close());
  const context=await headless.newContext(), signals={blockedNonLocal:0,localGameplaySocket:false};
  const origin=canonicalNativeLoopback('http://127.0.0.1:'+server.address().port);
  const observe=await observeLocalGameSockets(context,origin,signals), page=await context.newPage();
  observe(page);
  await page.goto(origin.origin);
  const traffic=route=>page.evaluate(socketPath=>new Promise((resolve,reject)=>{
    const channel=new WebSocket('ws://'+location.host+socketPath);
    channel.addEventListener('message',()=>{channel.close();resolve();});
    channel.addEventListener('error',()=>reject(new Error('socket failed')));
    setTimeout(()=>reject(new Error('no reply')),3000);
  }),route);
  await traffic('/world/socket/world-latency');
  assert.equal(signals.localGameplaySocket,false);
  await traffic('/world/socket/world-map-0');
  for(let i=0;i<20&&!signals.localGameplaySocket;i++)await page.waitForTimeout(40);
  assert.equal(signals.localGameplaySocket,true);
});
test('genuine stock title on an actual loopback page succeeds at pin/UI stages but lacks a playable native authority',{
  skip:!browser||!assets,timeout:45000,
},async t=>{
  const exact=name=>readFileSync(path.join(assets,name));
  const origin=await serve(t,new Map([
    ['/',['text/html',`<!doctype html><meta charset="utf-8"><style>*{margin:0}#canvas{position:fixed;inset:0;width:100vw;height:100vh}</style>
    <div id="preroll"></div><div id="xsolla-container" hidden><div id="xsolla-container2"><div id="xsolla-close"></div></div></div>
    <div id="status-container"><span id="loading">Loading</span><span id="unsupported" hidden>Unsupported</span><span id="errorDialog" hidden>Failed</span></div>
    <canvas id="canvas"></canvas><div id="textInputContainer"></div><script src="/init.js"></script><script src="/client.js"></script>`]],
    ['/init.js',['text/javascript',`window.cp6={};window.baseHref='/';window.versionHash='35adb4f26da97ae97769676c24d3f4136108e638';
      window.Module={canvas:document.getElementById('canvas'),locateFile:name=>'/'+name,
        onRuntimeInitialized(){document.querySelector('#loading').hidden=true;}};`]],
    ['/client.js',['text/javascript',exact('client.js')]],
    ['/client.wasm',['application/wasm',exact('client.wasm')]],
  ]));
  const report=await probeNativeEntry({origin:origin.replace('127.0.0.1','localhost'),executablePath:browser,phaseMs:7500});
  assert.equal(report.assetPairVerified,true,JSON.stringify(report));
  assert.equal(report.guestClicked,true,JSON.stringify(report));
  assert.equal(report.localGameplaySocket,false,JSON.stringify(report));
  assert.equal(report.readyClicked,false,JSON.stringify(report));
  assert.equal(report.firstSceneVerified,false);
  assert.equal(report.canDeploy,false);
});
