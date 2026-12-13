import assert from 'node:assert/strict';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { installNativeUiObserver, readNativeUi } from '../../tools/client/native-ui.mjs';

const inputs={assets:process.env.WORLD_CANDIDATE_ASSETS,binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY};

// Native client on a disposable, saved owner. No injected packets, game
// memory writes, old-service connection or consumer credentials.
for (const [label,kind] of [['Desert',2],['Hel',16]]) {
test('native Abandon game from '+label+' finishes the lobby and starts a fresh Garden run', {
  skip:!(inputs.assets && inputs.binary && process.env.WORLD_BROWSER),timeout:65000,
},async t=>{
  const saveDirectory=await mkdtemp(path.join(tmpdir(),'cf-voluntary-quit-'));
  let gateway,browser;
  t.after(async()=>{
    await browser?.close();
    await gateway?.close();
    await rm(saveDirectory,{recursive:true,force:true});
  });
  gateway=await startCandidateLocalGateway({...inputs,saveDirectory});
  const {url}=gateway;
  browser=await chromium.launch({executablePath:process.env.WORLD_BROWSER,args:[
    '--no-proxy-server','--disable-quic','--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  ]});
  const context=await browser.newContext({serviceWorkers:'block',locale:'en-US',viewport:{width:1280,height:720}});
  await context.route('**/*',route=>new URL(route.request().url()).origin===url?route.continue():route.abort());
  const socketOrigin=url.replace(/^http/,'ws');
  await context.routeWebSocket('**/*',route=>{
    if (new URL(route.url()).origin===socketOrigin) route.connectToServer(); else route.close();
  });
  await context.addInitScript(installNativeUiObserver);
  await context.addInitScript(()=>localStorage.setItem('florrio_tutorial','complete'));
  const page=await context.newPage();
  const errors=[];let connections=0;
  page.on('pageerror',error=>errors.push(error.message));
  page.on('websocket',socket=>{if (new URL(socket.url()).pathname==='/world/socket/world-map-0') ++connections;});
  const wait=ms=>page.waitForTimeout(ms);
  const state=()=>page.evaluate(()=>{
    const h=window.Module?.HEAPU8;
    if (!h || h[4574880]!==1) return null;
    const d=new DataView(h.buffer), ptr=p=>d.getUint32(p,true);
    const view=ptr(4575800)&&ptr(ptr(4575808));
    const region=ptr(4575472)&&ptr(ptr(4575480));
    const e=view&&ptr(view+96),hp=e&&ptr(e+84),pos=e&&ptr(e+68);
    return {map:region?d.getUint16(region+28,true):0,
      handle:e?ptr(e+28):0,health:hp?h[hp+12]:0,
      x:pos?d.getFloat32(pos+40,true):0,y:pos?d.getFloat32(pos+36,true):0};
  });
  const until=async(fn,note,timeout=11000)=>{
    const end=Date.now()+timeout;
    do {
      assert.deepEqual(errors,[]);
      const value=await fn();
      if (value) return value;
      await wait(65);
    } while (Date.now()<end);
    throw Error(note+'; state='+JSON.stringify(await state()));
  };
  const find=async text=>(await readNativeUi(page)).find(p=>p.text===text && p.alpha>.6 &&
      p.x>=0 && p.y>=0 && p.x<1280 && p.y<720);
  const painted=text=>until(()=>find(text),'Missing canvas label '+text);
  const click=async text=>{
    await painted(text);
    await wait(325);
    const p=await painted(text);
    await page.mouse.move(p.x,p.y);
    await wait(65);
    await page.mouse.click(p.x,p.y,{delay:65});
    return wait(340);
  };
  const enter=async map=>{
    for(let tries=0;tries<3 && !(await state())?.handle;++tries) {
      if (await find('Ready')) await click('Ready');
      await wait(600);
    }
    return until(async()=>{
      const s=await state();
      return s?.handle&&s.health&&s.map===map?s:null;
    },'Native flower did not enter map '+map);
  };
  await page.goto(url);
  await click('Play as guest');
  await painted('OK');
  await page.locator('input.textInput[maxlength="13"]').fill('QuitPicker');
  await click('OK');
  for(let tries=0;tries<3&&(await state())?.map!==kind;++tries) await click(label);
  await until(async()=>(await state())?.map===kind,label+' was not selected');
  const source=await enter(kind);
  assert.ok(source.handle);
  await page.mouse.move(177,23);
  await painted('Abandon game');
  await page.mouse.click(177,23,{delay:65});
  await until(async()=>{
    const s=await state();
    return s&&!s.handle&&s.map===1&&await find('Ready');
  },'Abandon game stuck at Loading instead of clearing '+label+' and returning to Garden picker');
  const garden=await enter(1);
  assert.notEqual(garden.handle,source.handle);
  assert.equal(garden.health,255);
  await painted('QuitPicker');
  assert.equal(connections,1,'Returning to the picker should not reopen the network session');
  t.diagnostic(JSON.stringify({map:label,source:source.handle,garden:garden.handle,spawn:[garden.x,garden.y]}));
  assert.deepEqual(errors,[]);
});
}
