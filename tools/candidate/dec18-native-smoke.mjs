// A fresh, in-memory browser origin. No real network, saved profiles, client
// rewrites, or CF-version transformations. The optional negative control
// can deliver exactly one repository-generated synthetic old-build frame.
import { readFileSync, statSync } from 'node:fs';
import { createHash } from 'node:crypto';
import path from 'node:path';
import { chromium } from 'playwright-core';
import { candidateIdentity, verifyCandidateAssets } from './native-preview.mjs';
import { discoveryResponse } from '../client/discovery.mjs';
import { readNativeCatalogRows } from './catalog-balance.mjs';
import { modernClient, verifyModernClient } from './modern35-identity.mjs';
import { observeStockTitle, inspectConnectingMenu } from './modern35-title-observation.mjs';
export { modernClient, verifyModernClient };
const digest=bytes=>createHash('sha256').update(bytes).digest('hex');
const ORIGIN='http://localhost:17898';
// Hash of the single, stock --bootstrap identity response. Never accept a
// captured frame or test any real account, profile, or resume identity.
const syntheticCfIdentitySha='bdf52d762736bf4db8d0875c36a151e122cfdf598730c37454dd4ba58dcef688';
const shell=`<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<style>*{margin:0}#canvas{position:fixed;inset:0;width:100vw;height:100vh}</style>
<div id="preroll"></div><div id="xsolla-container" hidden><div id="xsolla-container2"><div id="xsolla-close"></div></div></div>
<div id="status-container"><span id="loading">Loading</span><span id="unsupported" hidden>Unsupported</span><span id="errorDialog" hidden>Failed</span></div>
<canvas id="canvas"></canvas><div id="textInputContainer"></div><script src="/bootstrap.js"></script><script src="/client.js"></script>`;
const bootstrap=identity=>`window.cp6={};window.baseHref='/';window.versionHash='${identity.build}';
window.sawConnecting=false;
window.Module={canvas:document.getElementById('canvas'),locateFile:name=>'/'+name,onRuntimeInitialized(){window.booted=true},onAbort(){window.aborted=true}};
const fill=CanvasRenderingContext2D.prototype.fillText;
CanvasRenderingContext2D.prototype.fillText=function(text,x,y,...extra){const result=fill.call(this,text,x,y,...extra);
if(text==='Connecting...')window.sawConnecting=true;
if(text==='Play as guest'){const p=new DOMPoint(x,y).matrixTransform(this.getTransform());window.guest={x:p.x,y:p.y};}return result;};`;
export async function inspectModernClient({directory,executablePath,portrait=false,baseline=false,syntheticCfIdentity,titleAudio=false}) {
  if(titleAudio && (baseline || portrait || syntheticCfIdentity!==undefined)) throw Error('Title audio probe requires the desktop modern client without any identity reply');
  if(syntheticCfIdentity!==undefined &&
      (!Buffer.isBuffer(syntheticCfIdentity)||syntheticCfIdentity.length!==19||
       digest(syntheticCfIdentity)!==syntheticCfIdentitySha))
    throw Error('Only the locally generated CF synthetic identity is accepted');
  const fixture=syntheticCfIdentity!==undefined?Buffer.from(syntheticCfIdentity):null;
  const readBounded=(name,max)=>{
    const file=path.join(directory,name),stats=statSync(file);
    if(!stats.isFile()||stats.size<1||stats.size>max) throw Error('Invalid '+name+' size');
    const b=readFileSync(file); if(b.length!==stats.size) throw Error(name+' size changed'); return b;
  };
  const js=readBounded('client.js',2*1024*1024),wasm=readBounded('client.wasm',16*1024*1024);
  const identity=baseline?candidateIdentity:modernClient;
  if(baseline)verifyCandidateAssets(js,wasm);
  else verifyModernClient(js,wasm);
  const browser=await chromium.launch({executablePath,args:['--no-proxy-server','--disable-quic','--disable-background-networking','--host-resolver-rules=MAP * ~NOTFOUND']});
  try {
    const context=await browser.newContext({serviceWorkers:'block',locale:'en-US',viewport:portrait?{width:428,height:744}:{width:1280,height:900},hasTouch:portrait,isMobile:portrait,deviceScaleFactor:1});
    const routes=new Map([['/',['text/html',shell]],['/bootstrap.js',['text/javascript',bootstrap(identity)]],['/client.js',['text/javascript',js]],['/client.wasm',['application/wasm',wasm]]]);
    const csp="default-src 'none';script-src 'self' 'wasm-unsafe-eval';style-src 'unsafe-inline';img-src 'self' data: blob:;font-src 'self';connect-src 'self' ws://127.0.0.1:443 ws://world-map-0.s.m28n.net wss://world-map-0.s.m28n.net ws://world-latency.s.m28n.net wss://world-latency.s.m28n.net https://api.n.m28.io;form-action 'none';frame-src 'none';object-src 'none';base-uri 'none'";
    const seen=new Set();
    await context.route('**/*',async route=>{
      const u=new URL(route.request().url()),match=routes.get(u.pathname);
      if(u.origin==='https://api.n.m28.io' && !u.search && !u.username && !u.password && !u.hash && route.request().method()==='GET') {
        const discovery=discoveryResponse('/world/discovery'+u.pathname);
        if(discovery){seen.add('local discovery fixture');return route.fulfill({status:discovery.status,contentType:'application/json',body:JSON.stringify(discovery.body),headers:{'Access-Control-Allow-Origin':ORIGIN}});}
      }
      if(u.origin!==ORIGIN||u.search||u.username||u.password||u.hash||route.request().method()!=='GET'||!match) return route.abort();
      return route.fulfill({contentType:match[0],body:match[1],headers:{'content-security-policy':csp}});
    });
    // The only optional reply is a fixed synthetic identity, issued solely
    // after matching the exact fresh anonymous hello for the input build.
    let greeting, syntheticReply=null;
    await context.routeWebSocket('**/*',socket=>{
      if (['ws://world-latency.s.m28n.net/','wss://world-latency.s.m28n.net/'].includes(socket.url())) {
        seen.add('local latency fixture');
        socket.onMessage(msg=>{if(Buffer.isBuffer(msg)&&msg.length===1&&msg[0]===0)socket.send(Buffer.from([0]));});
        return;
      }
      if(!['ws://127.0.0.1:443/','ws://world-map-0.s.m28n.net/','wss://world-map-0.s.m28n.net/'].includes(socket.url())) return socket.close();
      seen.add('local socket fixture');
      socket.onMessage(msg=>{
        if(greeting!==undefined) {
          if(syntheticReply && syntheticReply.subsequentBinaryMessages<255 && Buffer.isBuffer(msg))
            ++syntheticReply.subsequentBinaryMessages;
          return;
        }
        if(!Buffer.isBuffer(msg)) {greeting={matchesCurrentAnonymousBuild:false};return;}
        const expected=Buffer.from((baseline?'1-dbd70a553b6bda0a9a40426b3809296750122561':'1-d17d3240106b46a2fd738e7aede632c5f74ea624')+'\0\0'+identity.build+'\0','ascii');
        greeting={length:msg.length,matchesCurrentAnonymousBuild:msg[0]===48 && msg.length===expected.length+1 && msg.subarray(1).equals(expected),type:msg[0]};
        if(greeting.matchesCurrentAnonymousBuild && fixture) {
          syntheticReply={sent:true,subsequentBinaryMessages:0};
          socket.send(fixture);
        }
      });
    });
    if(titleAudio) await context.addInitScript(observeStockTitle);
    const page=await context.newPage(),errors=[];
    page.on('pageerror',e=>errors.push(String(e.message).slice(0,120)));
    await page.goto(ORIGIN);
    const begin=Date.now();
    let guest;
    while(Date.now()-begin<18000&&!errors.length) {
      guest=await page.evaluate(()=>window.booted && window.guest);
      if(guest)break;
      await page.waitForTimeout(60);
    }
    if(!guest||errors.length) throw Error('Native guest entry did not initialize: '+JSON.stringify(errors));
    await page.waitForTimeout(1000);
    guest=await page.evaluate(()=>window.guest);
    const catalog=await page.evaluate('('+readNativeCatalogRows.toString()+')(window.Module)');
    catalog.talents=await page.evaluate(()=>{
      const ptr=Module._Util_GetTalents(),bytes=Module.HEAPU8;
      if(!Number.isInteger(ptr)||ptr<=0||ptr>=bytes.length) throw Error('Invalid talent catalog pointer');
      const field=bytes.subarray(ptr,Math.min(bytes.length,ptr+1024*1024)),end=field.indexOf(0);
      if(end<=0)throw Error('Incomplete talent catalog');
      return new TextDecoder('utf-8',{fatal:true}).decode(field.subarray(0,end)).trim().split('\n').map(line=>JSON.parse(line));
    });
    if(portrait)await page.touchscreen.tap(guest.x,guest.y); else await page.mouse.click(guest.x,guest.y);
    for(let i=0;i<100&&!greeting&&!errors.length;i++) await page.waitForTimeout(50);
    if(syntheticReply) {
      for(let i=0;i<100&&!errors.length;i++) {
        const state=await page.evaluate(()=>({
          matched:localStorage.getItem('cp6_player_id')==='cf-test-guest',
          connectingPainted:window.sawConnecting===true,
        }));
        // Send activity and Canvas paint are independent. Read both in the
        // expected rejection path; three outbound frames alone can precede
        // the first painted status under CPU or renderer load.
        if(state.matched || (!baseline && state.connectingPainted &&
            syntheticReply.subsequentBinaryMessages>=3)) break;
        await page.waitForTimeout(50);
      }
      syntheticReply.identityState=await page.evaluate(()=>{
        const id=localStorage.getItem('cp6_player_id');
        return id==='cf-test-guest'?'synthetic':!id?'absent':'unexpected';
      });
      syntheticReply.sawConnecting=await page.evaluate(()=>window.sawConnecting);
    }
    const connectingMenu=titleAudio?await inspectConnectingMenu(page):null;
    if(errors.length) throw Error('Native runtime errors: '+JSON.stringify(errors));
    return {build:identity.build,portrait,syntheticRoutes:[...seen].sort(),guestTitle:true,greeting:greeting??null,catalog,
      ...(titleAudio?{connectingMenu}:{}), ...(fixture?{syntheticReply}:{} )};
  } finally {await browser.close();}
}
