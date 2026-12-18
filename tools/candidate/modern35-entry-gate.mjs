// Black-box gate for an authorized, normal local guest path. No packet
// capture, auth rewriting, credential storage access, or test replies.
import { createHash } from 'node:crypto';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { chromium } from 'playwright-core';
import { modernClient } from './modern35-identity.mjs';

const pinMarker = 'Probe35';
const visibleGuard = 'Garden';
const limits = new Map([['client.js',[2*1024*1024,modernClient.js]],['client.wasm',[16*1024*1024,modernClient.wasm]]]);
export function canonicalNativeLoopback(value) {
  const url = new URL(value);
  if(value!==url.origin || !['localhost','127.0.0.1'].includes(url.hostname) || !url.port ||
      !['http:','https:'].includes(url.protocol)) throw Error('Expected canonical explicit loopback origin only');
  return url;
}
export function isLocalGuestSocket(origin,value) {
  try {
    const url=new URL(value);
    return url.host===origin.host && url.protocol===(origin.protocol==='https:'?'wss:':'ws:') &&
      !url.username&&!url.password&&!url.search&&!url.hash&&
      /^\/world\/socket\/world-(?:map-[0-9]|latency)$/.test(url.pathname);
  } catch { return false; }
}

// Keep release policy fixed: even a real native first scene is not yet full
// gameplay/reconnect/mobile verification, and this command never deploys.
export function nativeGateOutcome(signals) {
  const result = signals.failed ? signals.failed :
    !signals.assetPairVerified ? 'asset-pair-not-verified' :
    !signals.guestClicked ? 'native-guest-unavailable' :
    signals.manualAuthPrompt ? 'native-account-link-required' :
    !signals.readyClicked ? 'native-ready-unavailable' :
    !signals.localGameplaySocket ? 'local-gameplay-socket-unverified' :
    !signals.actorOnGarden ? 'native-first-scene-unverified' : 'native-first-scene-observed';
  return {...signals,result, firstSceneVerified:result==='native-first-scene-observed',canDeploy:false};
}

function watchNativePaint({actor,mapName}) {
  const marks=new WeakMap(), drawn=new Map();
  const record=(canvas,text,point)=>{
    if(!canvas||point.x<0||point.y<0||point.x>=canvas.width||point.y>=canvas.height)return;
    if(canvas.id==='canvas'){
      const box=canvas.getBoundingClientRect();
      if(box.width<=0||box.height<=0)return;
      drawn.set(text,{x:box.x+point.x*box.width/canvas.width,
        y:box.y+point.y*box.height/canvas.height,at:performance.now()});
    } else {
      let labels=marks.get(canvas);
      if(!labels){labels=new Map();marks.set(canvas,labels);}
      labels.set(text,point);
    }
  };
  const want=new Set(['Play as guest','Ready','Connecting...',actor,mapName,'Lvl 1','Link your account to keep playing']);
  const paint=CanvasRenderingContext2D.prototype.fillText;
  CanvasRenderingContext2D.prototype.fillText=function(text,x,y,...rest){
    const output=paint.call(this,text,x,y,...rest);
    if(want.has(text)&&this.globalAlpha>.05){
      const span=this.measureText(text);
      record(this.canvas,text,new DOMPoint(x+(span.actualBoundingBoxRight-span.actualBoundingBoxLeft)/2,
        y+(span.actualBoundingBoxDescent-span.actualBoundingBoxAscent)/2).matrixTransform(this.getTransform()));
    }
    return output;
  };
  const blit=CanvasRenderingContext2D.prototype.drawImage;
  CanvasRenderingContext2D.prototype.drawImage=function(source,...args){
    const output=blit.call(this,source,...args),labels=marks.get(source);
    if(!labels||source===this.canvas||this.globalAlpha<=.05)return output;
    const [sx,sy,sw,sh,dx,dy,dw,dh]=args.length===8?args:
      [0,0,source.width,source.height,args[0],args[1],args[2]??source.width,args[3]??source.height];
    if(sw>0&&sh>0&&dw>0&&dh>0) for(const [text,p] of labels){
      if(p.x<sx||p.y<sy||p.x>=sx+sw||p.y>=sy+sh)continue;
      record(this.canvas,text,new DOMPoint(dx+(p.x-sx)*dw/sw,dy+(p.y-sy)*dh/sh).matrixTransform(this.getTransform()));
    }
    return output;
  };
  // The observer only returns public fixed labels, never player names other
  // than the synthetic fixture constant or anything from storage.
  window.__m28Modern35Paint=()=>Object.fromEntries([...drawn].filter(([,p])=>performance.now()-p.at<500));
}

// Stream only the two public assets from the *same authorized loopback
// origin*. Browser CDP may discard a streamed Wasm response body. Verify
// anonymous bytes first, forward them byte-for-byte, never proxy cookies,
// and leave HTML plus all normal login/gameplay requests untouched.
async function pinnedAsset(url,name,spec,timeout){
  const response=await fetch(url,{redirect:'manual',signal:AbortSignal.timeout(timeout)});
  if(response.status!==200||!response.body)throw Error('http-error');
  const mime=response.headers.get('content-type')??'';
  const length=Number(response.headers.get('content-length'));
  const format=name==='client.wasm'?mime.startsWith('application/wasm'):/^(?:text|application)\/javascript\b/.test(mime);
  if(!format){await response.body.cancel();throw Error('mime');}
  if(!Number.isSafeInteger(length)||length<=0||length>spec[0]){await response.body.cancel();throw Error('declared-length');}
  const expectedLength=length, chunks=[];
  let read=0;
  const reader=response.body.getReader();
  for(;;){
    const {done,value}=await reader.read();
    if(done)break;
    read+=value.byteLength;
    if(read>expectedLength){await reader.cancel();throw Error('hash-or-length');}
    chunks.push(value);
  }
  const body=Buffer.concat(chunks,read);
  if(read!==expectedLength||createHash('sha256').update(body).digest('hex')!==spec[1])throw Error('hash-or-length');
  return {body,contentType:mime};
}

export async function observeLocalGameSockets(context,origin,signals) {
  await context.routeWebSocket('**/*',socket=>{
    if(!isLocalGuestSocket(origin,socket.url())) {++signals.blockedNonLocal;return socket.close();}
    socket.connectToServer();
  });
  return page=>page.on('websocket',socket=>{
    if(!isLocalGuestSocket(origin,socket.url()))return;
    const url=new URL(socket.url());
    if(/^\/world\/socket\/world-map-[0-9]$/.test(url.pathname))
      // Observe whether the local server replied, not the message payload.
      socket.once('framereceived',()=>{signals.localGameplaySocket=true;});
  });
}

export async function probeNativeEntry({origin:target,executablePath,portrait=false,phaseMs=10000}) {
  const origin=canonicalNativeLoopback(target);
  if(!Number.isInteger(phaseMs)||phaseMs<1000||phaseMs>30000)throw Error('Invalid phase timeout');
  const browser=await chromium.launch({executablePath,args:['--no-proxy-server','--disable-quic',
    '--disable-background-networking','--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1']});
  const s={assetPairVerified:false,guestClicked:false,readyClicked:false,manualAuthPrompt:false,
    localGameplaySocket:false,actorOnGarden:false,blockedNonLocal:0,clientRuntimeErrors:0,portrait};
  const seen=new Map();
  s.publicAssetChecks={};
  let badAsset=false;
  try {
    const context=await browser.newContext({locale:'en-US',serviceWorkers:'block',
      viewport:portrait?{width:428,height:744}:{width:1280,height:900},hasTouch:portrait,isMobile:portrait,deviceScaleFactor:1});
    await context.addInitScript(watchNativePaint,{actor:pinMarker,mapName:visibleGuard});
    await context.route('**/*',async route=>{
      const req=route.request(),url=new URL(req.url());
      if(url.origin!==origin.origin||url.username||url.password){++s.blockedNonLocal;return route.abort();}
      const name=url.pathname.split('/').at(-1), spec=limits.get(name);
      if(!spec)return route.continue();
      if(url.search||req.method()!=='GET'||seen.has(name)){
        s.publicAssetChecks[name]=seen.has(name)?'duplicate':'unsupported-request';badAsset=true;return route.abort();
      }
      seen.set(name,false);
      try {
        const asset=await pinnedAsset(url,name,spec,phaseMs);
        seen.set(name,true);
        s.publicAssetChecks[name]='exact';
        return route.fulfill({...asset,headers:{'cache-control':'no-store'}});
      }catch(e){
        s.publicAssetChecks[name]=['http-error','mime','declared-length','hash-or-length'].includes(e.message)?e.message:'read-failed';
        badAsset=true;return route.abort();
      }
    });
    const observe=await observeLocalGameSockets(context,origin,s);
    const page=await context.newPage();
    page.on('pageerror',()=>{++s.clientRuntimeErrors;});
    observe(page);
    try {await page.goto(origin.origin+'/',{waitUntil:'domcontentloaded',timeout:phaseMs});}
    catch {return nativeGateOutcome({...s,failed:'loopback-entry-unavailable'});}
    const until=async predicate=>{
      const started=Date.now();
      do {
        if(badAsset||s.clientRuntimeErrors)return false;
        const value=await predicate();
        if(value)return value;
        await page.waitForTimeout(60);
      }while(Date.now()-started<phaseMs);
      return false;
    };
    const paint=()=>page.evaluate(()=>window.__m28Modern35Paint?.()??{});
    const click=point=>portrait?page.touchscreen.tap(point.x,point.y):page.mouse.click(point.x,point.y);
    s.assetPairVerified=Boolean(await until(()=>[...limits.keys()].every(k=>seen.get(k)===true)));
    if(s.assetPairVerified){
      let button=await until(async()=> (await paint())['Play as guest']);
      if(button){
        await page.waitForTimeout(650);
        button=await until(async()=> (await paint())['Play as guest']);
      }
      if(button){
        await click(button);s.guestClicked=true;
        const ready=await until(async()=>{
          const drawn=await paint();
          if(drawn['Link your account to keep playing']){s.manualAuthPrompt=true;return {manual:true};}
          return drawn.Ready;
        });
        if(ready&&!ready.manual){
          await page.waitForTimeout(400);
          const current=await until(async()=>(await paint()).Ready);
          if(current) {await click(current);s.readyClicked=true;}
          s.actorOnGarden=s.readyClicked&&Boolean(await until(async()=>{
            const drawn=await paint();
            return Boolean(drawn[pinMarker]&&drawn[visibleGuard]&&drawn['Lvl 1']&&!drawn.Ready);
          }));
        }
      }
    }
    if(badAsset)s.assetPairVerified=false;
    if(s.clientRuntimeErrors)s.failed='native-runtime-error';
    return nativeGateOutcome(s);
  } finally {await browser.close();}
}

if(process.argv[1]&&pathToFileURL(path.resolve(process.argv[1])).href===import.meta.url){
  try {
    const [origin,executablePath,mode,...extra]=process.argv.slice(2);
    if(!origin||!executablePath||extra.length||(mode&&mode!=='--portrait'))
      throw Error('Usage: node tools/candidate/modern35-entry-gate.mjs LOOPBACK_ORIGIN CHROMIUM [--portrait]');
    const result=await probeNativeEntry({origin,executablePath,portrait:mode==='--portrait'});
    console.log(JSON.stringify(result,null,2));
    if(!result.firstSceneVerified)process.exitCode=2;
  }catch(error){console.error(error.message);process.exitCode=1;}
}
