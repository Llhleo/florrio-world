import assert from 'node:assert/strict';
import { mkdtemp,rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { pathToFileURL } from 'node:url';
import test from 'node:test';
import { chromium,devices,webkit as pinnedWebKit } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { installNativeUiObserver,readNativeUi } from '../../tools/client/native-ui.mjs';

const assets=process.env.WORLD_CANDIDATE_ASSETS, binary=process.env.WORLD_CANDIDATE_GATEWAY_BINARY;
const chromiumPath=process.env.WORLD_BROWSER, webkitPath=process.env.WORLD_WEBKIT_BROWSER;
const driver=process.env.WORLD_WEBKIT_PLAYWRIGHT;
const webkit=webkitPath&&driver?(await import(pathToFileURL(driver).href)).webkit:pinnedWebKit;
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const portrait={width:428,height:744},landscape={width:744,height:428};

async function spin(fn,description,timeout=15000) {
  const end=Date.now()+timeout;
  do {
    const result=await fn();
    if(result) return result;
    await delay(45);
  } while(Date.now()<end);
  assert.fail(description);
}
async function fixture(t,type,executablePath) {
  const saveDirectory=await mkdtemp(join(tmpdir(),'cf-mobile-controls-'));
  let gateway,browser;
  t.after(async()=>{await browser?.close();await gateway?.close();await rm(saveDirectory,{recursive:true,force:true});});
  gateway=await startCandidateLocalGateway({assets,binary,saveDirectory,startupTimeoutMs:30000});
  const {url}=gateway;
  browser=await type.launch({executablePath,headless:true,...type===chromium?{args:['--no-proxy-server','--disable-quic',
     '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1']}:{}});
  const context=await browser.newContext({...devices['iPhone 13 Pro Max'],viewport:portrait,
    locale:'en-US',serviceWorkers:'block'});
  await context.route('**/*',r=>new URL(r.request().url()).origin===url?r.continue():r.abort());
  await context.routeWebSocket('**/*',w=>new URL(w.url()).origin===url.replace(/^http/,'ws')?w.connectToServer():w.close());
  await context.addInitScript(installNativeUiObserver);
  await context.addInitScript(()=>{
    if(location.protocol!=='http:')return;
    localStorage.setItem('florrio_tutorial','complete');
    window.nativeTouches=[];
    for(const name of ['touchstart','touchmove','touchend','touchcancel'])
      addEventListener(name,event=>{
        if(event.target.id==='canvas')nativeTouches.push({name,trusted:event.isTrusted,time:performance.now()});
      },{capture:true,passive:true});
  });
  const page=await context.newPage(),errors=[];
  const touch=type===chromium?await context.newCDPSession(page):null;
  page.on('pageerror',e=>errors.push(e.message));
  let sockets=0;
  page.on('websocket',ws=>{if(new URL(ws.url()).pathname==='/world/socket/world-map-0')++sockets;});
  const state=()=>page.evaluate(()=>{
    const h=Module?.HEAPU8;
    if(!h || h[4574880]!==1) return null;
    const v=new DataView(h.buffer),p=i=>i>0&&i+4<=h.length?v.getUint32(i,true):0;
    const region=p(4575472)&&p(p(4575480)),view=p(4575800)&&p(p(4575808));
    const body=view&&p(view+96),pos=body&&p(body+68),hp=body&&p(body+84),load=body&&p(body+76);
    return {map:region?v.getUint16(region+28,true):null,body:body&&p(body+28),
      health:hp?h[hp+12]:0,x:pos?v.getFloat32(pos+40,true):null,y:pos?v.getFloat32(pos+36,true):null,
      row:load?Array.from(h.slice(load+24,load+44)):[]};
  });
  const seen=async names=>(await readNativeUi(page,450)).find(d=>d.alpha>.5&&names.includes(d.text));
  const painted=(...names)=>spin(()=>seen(names),'missing native '+names.join('/'));
  const point=async p=>{
    const {width,height}=page.viewportSize(),rotated=await page.locator('#canvas').getAttribute('data-fake-landscape')==='true';
    return rotated?{x:width-p.y*width/height,y:p.x*height/width}:p;
  };
  const tap=async(x,y)=>{
    if(touch) {
      await touch.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[{x:Math.round(x),y:Math.round(y)}]});
      await delay(100);
      await touch.send('Input.dispatchTouchEvent',{type:'touchEnd',touchPoints:[]});
    } else await page.touchscreen.tap(x,y);
    await delay(325);
  };
  const click=async label=>{
    await painted(label); await delay(325);
    const p=await point(await painted(label)); await tap(p.x,p.y);
  };
  const ready=async kind=>{
    const playing=s=>s?.map===kind&&s.health>0&&s.body;
    for(let i=0;i<3&&!playing(await state());++i) {
      if(await seen(['Ready'])) await click('Ready');
      await delay(560);
    }
    const arrived=await spin(async()=>{const s=await state();return playing(s)?s:null;},'native Ready did not enter playable map '+kind);
    return arrived;
  };
  await page.goto(url);
  const first=await painted('Play as guest','OK','Ready');
  if(first.text==='Play as guest')await click(first.text);
  if((await painted('OK','Ready')).text==='OK') {
    await page.locator('input.textInput[maxlength="13"]').fill('MobileCheck');
    await click('OK');
  }
  return {browser,context,page,errors,state,point,tap,click,ready,painted,connections:()=>sockets};
}

test('iPhone-sized Chromium: quick trusted swipes move and release in both orientations, then Desert touch Abandon', {
  skip:!assets||!binary||!chromiumPath,timeout:150000,
},async t=>{
  const f=await fixture(t,chromium,chromiumPath);
  const {page,context}=f;
  await f.click('Desert');
  await spin(async()=>(await f.state())?.map===2,'Desert touch picker did not take');
  await f.ready(2);
  const cdp=await context.newCDPSession(page);
  const movements=[];
  for(const [orientation,size] of [['portrait',portrait],['landscape',landscape]]) {
    await page.setViewportSize(size);
    const rotate=orientation==='portrait';
    await spin(async()=>await page.locator('#canvas').getAttribute('data-fake-landscape')===String(rotate),
      'wrong canvas orientation: '+orientation);
    const local=(x,y)=>rotate?{x:428-y,y:x}:{x,y};
    for(const dir of [1,-1]) {
      const before=await f.state();
      const records=await page.evaluate(()=>nativeTouches.length);
      await cdp.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[local(185,210)]});
      const began=Date.now();
      await Promise.all(Array.from({length:10},(_,i)=>
        cdp.send('Input.dispatchTouchEvent',{type:'touchMove',touchPoints:[local(185+dir*(i+1)*10,210)]})));
      const sweepMs=Date.now()-began;
      const moving=await spin(async()=>{
        const s=await f.state();
        return s?.map===2&&s.health>0&&dir*(s.x-before.x)>12?s:null;
      },orientation+' directional touch lagged or mis-steered '+dir,650);
      await cdp.send('Input.dispatchTouchEvent',{type:'touchEnd',touchPoints:[]});
      await delay(450);
      const stopped=await f.state();
      await delay(250);
      const later=await f.state();
      assert.ok(Math.hypot(later.x-stopped.x,later.y-stopped.y)<9,'movement stuck after touch release');
      const touch=await page.evaluate(start=>nativeTouches.slice(start),records);
      assert.equal(touch[0]?.name,'touchstart');
      assert.equal(touch.at(-1)?.name,'touchend');
      assert.ok(touch.every(e=>e.trusted)&&touch.some(e=>e.name==='touchmove'));
      assert.equal(await page.evaluate(()=>visualViewport.scale),1);
      assert.ok(sweepMs<650,'Input automation could not deliver a fast swipe: '+sweepMs+' ms');
      movements.push({orientation,dir,sweepMs,move:Math.round(moving.x-before.x),trusted:touch.length});

    }
  }
  await cdp.detach();
  // The actual Lv1 red X at CSS (150,19) on the 744x428 mobile landscape;
  // the desktop and Lv200 toolbars have additional buttons.
  await delay(900);
  await f.tap(150,19);
  await spin(async()=>{const s=await f.state();return s?.map===1&&!s.body;},'Touch Abandon stayed in Desert or at Loading');
  await f.ready(1);
  assert.equal(f.connections(),1);
  assert.deepEqual(f.errors,[]);
  t.diagnostic(JSON.stringify({movements,fromMap:2,toMap:1,sockets:f.connections()}));
});

test('real Linux WebKit engine: native touch lobby, Desert Ready, orientation and touch Abandon', {
  skip:!assets||!binary||!webkitPath,timeout:120000,
},async t=>{
  const f=await fixture(t,webkit,webkitPath);
  const {page}=f;
  await f.click('Desert');
  await f.ready(2);
  assert.equal(await page.locator('#canvas').getAttribute('data-fake-landscape'),'true');
  assert.equal(await page.evaluate(()=>visualViewport.scale),1);
  await page.setViewportSize(landscape);
  await spin(async()=>await page.locator('#canvas').getAttribute('data-fake-landscape')==='false','WebKit did not repaint landscape');
  await delay(900);
  await f.tap(150,19);
  await spin(async()=>{const s=await f.state();return s?.map===1&&!s.body;},'WebKit touch Abandon stayed at Loading');
  await f.ready(1);
  const events=await page.evaluate(()=>nativeTouches);
  assert.ok(events.filter(e=>e.name==='touchstart'&&e.trusted).length>=4);
  assert.equal(f.connections(),1);
  assert.deepEqual(f.errors,[]);
  t.diagnostic(JSON.stringify({engine:f.browser.version(),type:f.browser.browserType().name(),
    trustedTaps:events.filter(e=>e.name==='touchstart'&&e.trusted).length,fromMap:2,toMap:1,sockets:f.connections()}));
});
