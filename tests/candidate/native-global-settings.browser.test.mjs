import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium, devices } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { installNativeUiObserver, readNativeUi } from '../../tools/client/native-ui.mjs';

const assets=process.env.WORLD_CANDIDATE_ASSETS, binary=process.env.WORLD_CANDIDATE_GATEWAY_BINARY;
const executablePath=process.env.WORLD_BROWSER;

test('native portrait Settings toggle, drain and persist across a gateway restart', {
  skip:!assets || !binary || !executablePath, timeout:90000,
}, async t=>{
  const width=428,height=744;
  const saveDirectory=await mkdtemp(path.join(tmpdir(),'world-settings-portrait-'));
  let browser,gateway;
  t.after(async()=>{
    await browser?.close();
    await gateway?.close();
    await rm(saveDirectory,{recursive:true,force:true});
  });
  gateway=await startCandidateLocalGateway({assets,binary,saveDirectory});
  const {url}=gateway;
  browser=await chromium.launch({executablePath,args:[
    '--no-proxy-server','--disable-quic',
    '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  ]});
  const context=await browser.newContext({...devices['iPhone 13 Pro Max'],
    viewport:{width,height},locale:'en-US',serviceWorkers:'block'});
  await context.route('**/*',r=>new URL(r.request().url()).origin===url?r.continue():r.abort());
  const socketOrigin=url.replace(/^http/,'ws');
  await context.routeWebSocket('**/*',r=>new URL(r.url()).origin===socketOrigin?r.connectToServer():r.close());
  await context.addInitScript(installNativeUiObserver);
  await context.addInitScript(()=>{
    if(location.protocol==='http:')localStorage.setItem('florrio_tutorial','complete');
  });
  const page=await context.newPage();
  const touch=await context.newCDPSession(page);
  const errors=[];page.on('pageerror',e=>errors.push(e.message));
  const readPreferences=()=>JSON.parse(execFileSync('python3',['-c',`import json,sqlite3,sys
with sqlite3.connect("file:"+sys.argv[1]+"?mode=ro",uri=True) as d:
    print(json.dumps(d.execute("select present,enabled from cf_preview_settings where slot=1").fetchone()))
`,path.join(saveDirectory,'cf6185d2-preview.sqlite3')],{encoding:'utf8'}));
  const wait=ms=>page.waitForTimeout(ms);
  const shown=async(...names)=>(await readNativeUi(page)).map(p=>({
    ...p,x:width-p.y*width/height,y:p.x*height/width,
  })).find(p=>names.includes(p.text.trim())&&p.x>=0&&p.x<width&&p.y>=0&&p.y<height);
  const until=async(fn,note)=>{
    const end=Date.now()+10000;
    for(;;){
      assert.deepEqual(errors,[]);
      const value=await fn();
      if(value)return value;
      if(Date.now()>end)throw Error(note+': '+(await readNativeUi(page)).map(r=>r.text).slice(-22));
      await wait(75);
    }
  };
  const painted=(...names)=>until(()=>shown(...names),'Missing native label '+names.join('/'));
  const tap=async({x,y})=>{
    await touch.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[{x:Math.round(x),y:Math.round(y)}]});
    await wait(105);
    await touch.send('Input.dispatchTouchEvent',{type:'touchEnd',touchPoints:[]});
    await wait(400);
  };
  const click=async(...names)=>{
    await painted(...names);
    await wait(325);
    await tap(await painted(...names));
  };
  const pendingSettings=()=>page.evaluate(()=>{
    const h=window.Module.HEAPU8,d=new DataView(h.buffer),p=x=>x>0&&x+4<=h.length?d.getUint32(x,true):0;
    const count=p(4574888+1416),base=p(4574888+1424);
    for(let i=0;base&&i<count;++i){const record=p(base+i*16+8),at=p(record+24);if(at&&h[at]===17)return true;}
    return false;
  });
  const login=async()=>{
    await page.goto(url);
    await page.locator('#canvas[data-fake-landscape="true"]').waitFor();
    if((await painted('Play as guest','OK','Ready')).text==='Play as guest')await click('Play as guest');
    if((await painted('OK','Ready')).text==='OK'){
      await page.locator('input.textInput[maxlength="13"]').fill('SettingsTest');
      await click('OK');
    }
    await painted('Ready');
  };
  const gear=async()=>{await tap({x:width-19,y:19});await painted('Settings');await wait(650);};
  const section=async name=>{await click(name);await wait(550);};
  const checkbox=async name=>({x:(await painted(name)).x,y:263});
  const dim=async position=>page.evaluate(({x,y,width,height})=>{
    const c=document.querySelector('#canvas'), g=c.getContext('2d');
    const rx=Math.round(y/height*c.width), ry=Math.round((width-x)/width*c.height);
    return g.getImageData(rx,ry,1,1).data[0]<150;
  },{...position,width,height});
  const checkOptions=async function({shakeOff,hideOn}){
    await section('Graphics');
    const shake=await checkbox('Screen shake');
    assert.equal(await dim(shake),shakeOff,'Wrong authoritative Screen shake state');
    await section('Game');
    const hide=await checkbox('Hide other petals');
    assert.equal(await dim(hide),!hideOn,'Wrong authoritative Hide other petals state');
  };

  await login();
  await gear();
  await checkOptions({shakeOff:false,hideOn:false});
  const hide=await checkbox('Hide other petals');
  await tap(hide);
  assert.equal(await dim(hide),false,'The stock Hide other petals checkbox does not respond');
  await section('Graphics');
  assert.equal(await dim(await checkbox('Show damage numbers')),false,'Stock default damage numbers must remain on');
  const shake=await checkbox('Screen shake');
  await tap(shake);
  assert.equal(await dim(shake),true,'The stock Screen shake checkbox does not respond');
  await until(async()=>!await pendingSettings(),'Settings must not block the subsequent queue');

  const quality=await painted('Quality');
  await tap({x:quality.x,y:398});
  await click('Low');
  assert.ok(await page.evaluate(()=>localStorage.getItem('florrio_settings')),'Native quality must still save locally');
  await section('Game');
  const language=await painted('Language');
  await tap({x:language.x,y:398});
  await click('English (US)');
  assert.equal(await page.evaluate(()=>localStorage.getItem('florrio_lang')),'en_US');

  // A new connection is not enough: restart the backend on the same origin so
  // only its authenticated disposable store can retain the remote choices.
  await page.goto('about:blank');
  await gateway.close();
  const saved=readPreferences();
  assert.deepEqual(saved,[(1<<11)|(1<<13),1<<11]);
  gateway=await startCandidateLocalGateway({assets,binary,saveDirectory,port:Number(new URL(url).port)});
  await login();
  await gear();
  await checkOptions({shakeOff:true,hideOn:true});
  await tap({x:width-20,y:height-24});
  await click('Ready');
  await painted('Basic');
  await until(async()=>!await pendingSettings(),'Settings must not strand the Ready command');
  await gear();
  await section('Graphics');
  const damage=await checkbox('Show damage numbers');
  assert.equal(await dim(damage),false,'Ready did not preserve default damage numbers');
  await tap(damage);
  assert.equal(await dim(damage),true,'In-game Settings did not disable native damage numbers');
  await until(async()=>!await pendingSettings(),'An in-game settings edit blocked the active queue');
  const again=await page.evaluate(()=>visualViewport.scale);
  await page.goto('about:blank');
  await gateway.close();
  const savedInGame=readPreferences();
  assert.deepEqual(savedInGame,[saved[0]|(1<<7),saved[1]],
    'The in-game edit did not save exactly the native damage-number field');
  t.diagnostic(JSON.stringify({saved,savedInGame,device:'iPhone 13 Pro Max Chromium emulator',browserZoom:again}));
  assert.deepEqual(errors,[]);
});
