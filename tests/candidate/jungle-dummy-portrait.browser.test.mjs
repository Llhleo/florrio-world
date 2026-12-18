import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium, devices } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { installNativeUiObserver, readNativeUi } from '../../tools/client/native-ui.mjs';

const inputs = {assets:process.env.WORLD_CANDIDATE_ASSETS, binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY};
const distance = (a,b) => Math.hypot(a.x-b.x,a.y-b.y);
const viewWidth = 428, viewHeight = 744;
// Observe native server-projected view and map only. Never write to WASM or
// inject a server command: the UI must generate the dummy options naturally.
function nativeState() {
  const heap=window.Module?.HEAPU8;
  if (!heap || heap[4574880]!==1) return null;
  const d=new DataView(heap.buffer), ptr=p=>p>0 && p+4<=heap.length ? d.getUint32(p,true) : 0;
  const view=ptr(4575800) ? ptr(ptr(4575808)) : 0;
  const region=ptr(4575472) ? ptr(ptr(4575480)) : 0;
  const map=region ? d.getUint16(region+28,true) : null;
  if (!view || map===null) return null;
  const actor=ptr(view+96), transform=actor && ptr(actor+68), hp=actor && ptr(actor+84);
  const nativePoint=t=>t && {x:d.getFloat32(t+40,true),y:d.getFloat32(t+36,true)};
  const pending=[];
  const world=4574888, count=ptr(world+1416), queue=ptr(world+1424);
  for (let i=Math.max(0,count-16);queue && i<count;i++){
    const cmd=ptr(queue+i*16+8), n=ptr(cmd+16), at=ptr(cmd+24);
    if(n>0 && n<=32 && at) pending.push([...heap.slice(at,at+n)]);
  }
  const flower=ptr(actor+76);
  return {map, worn:flower && heap[flower+24], pending, live:!!(actor && transform && hp && heap[hp+12]>0 && !(heap[view+12]&4)),
    pos:nativePoint(transform), options:[heap[view+41],heap[view+92],heap[view+40],heap[view+60]],
    native:{selector:ptr(5720148), activeMenu:ptr(4561860)}};
}

test('rotated iPhone can adjust Jungle Target Dummy after native standalone unequip', {
  skip:!(inputs.assets && inputs.binary && process.env.WORLD_BROWSER), timeout:140000,
}, async t => {
  const map=JSON.parse(await readFile(new URL('../../data/maps/world/jungle.compiled.json',import.meta.url),'utf8'));
  const saveDirectory=await mkdtemp(path.join(tmpdir(),'world-jungle-dummy-'));
  let gateway, browser;
  t.after(async()=> {
    await browser?.close();
    await gateway?.close();
    await rm(saveDirectory,{recursive:true,force:true});
  });
  gateway=await startCandidateLocalGateway({...inputs,saveDirectory,startupTimeoutMs:45000});
  const {url}=gateway;
  browser=await chromium.launch({executablePath:process.env.WORLD_BROWSER,args:[
    '--no-proxy-server', '--disable-quic','--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  ]});
  const context=await browser.newContext({...devices['iPhone 13 Pro Max'], serviceWorkers:'block', locale:'en-US',viewport:{width:viewWidth,height:viewHeight}});
  await context.route('**/*', route=>new URL(route.request().url()).origin===url ? route.continue() : route.abort());
  const sameSocketOrigin=url.replace(/^http/,'ws');
  await context.routeWebSocket('**/*',route=>{
    if (new URL(route.url()).origin===sameSocketOrigin) route.connectToServer();
    else route.close();
  });
  await context.addInitScript(installNativeUiObserver);
  await context.addInitScript(()=>{if(location.protocol==='http:')localStorage.setItem('florrio_tutorial','complete');});
  const page=await context.newPage();
  const touch=await context.newCDPSession(page);
  const state=()=>page.evaluate(nativeState);
  const display=async()=>{
    const entries=await readNativeUi(page);
    return entries.map(p => ({...p,x:viewWidth-p.y*viewWidth/viewHeight,y:p.x*viewHeight/viewWidth}));
  };
  const sendTouch=(type,point)=>touch.send('Input.dispatchTouchEvent',
    {type,touchPoints:point?[{id:1,x:Math.round(point.x),y:Math.round(point.y)}]:[]});
  const noTouch=()=>sendTouch('touchEnd');
  const errors=[];page.on('pageerror',e=>errors.push(e.message));
  const wait=ms=>page.waitForTimeout(ms);
  const until=async(fn, note, duration=15000)=>{
    const deadline=Date.now()+duration;
    do {
      assert.deepEqual(errors,[]);
      const value=await fn();
      if (value) return value;
      await wait(55);
    } while(Date.now()<deadline);
    if(process.env.WORLD_DUMMY_DEBUG_SCREEN) await page.screenshot({path:process.env.WORLD_DUMMY_DEBUG_SCREEN});
    throw Error(note+'; state='+JSON.stringify(await state())+'; visible='+JSON.stringify((await display()).map(label=>label.text)));
  };
  const label=async(...texts)=>(await display()).find(p=>texts.some(s=>
    typeof s==='string' ? p.text.trim()===s : s.test(p.text.trim())));
  const painted=(...texts)=>until(()=>label(...texts),'Missing canvas label '+texts.join('/'));
  const click=async(...texts)=>{
    await painted(...texts);await wait(375);
    const p=await painted(...texts);
    await sendTouch('touchStart',p);await wait(120);await noTouch();
    await wait(220);
  };
  await page.goto(url);
  await page.locator('#canvas[data-fake-landscape="true"]').waitFor();
  await click('Play as guest');
  await painted('OK');
  await page.locator('input.textInput[maxlength="13"]').fill('Dummy_Ctrl');
  await click('OK');
  await painted('Jungle');
  for (let tries=0;tries<4&&(await state())?.map!==4;++tries) {
    await click('Jungle');
    await wait(600);
  }
  await until(async()=> (await state())?.map===4,'Native picker did not select Jungle');
  for (let tries=0;tries<4&&!(await state())?.live;++tries) {
    await click('Ready');
    await wait(500);
  }
  await until(async()=>{
    const s=await state();return s?.live&&s.map===4;
  },'Did not enter the authored Jungle');
  const dummy=map.spawnAreas.find(a=>a.objectId===339 && a.point && a.mobs==='dummy:1');
  assert.ok(dummy,'Expected the authored Legendary Jungle dummy');
  const target={x:dummy.center[0],y:dummy.center[1]};
  // Collision-free site previously reached through the ordinary Jungle
  // terrain. Move only the disposable saved guest, not the content or wire.
  const near={x:target.x+88,y:target.y-122};
  await wait(650);
  await page.goto('about:blank');
  await gateway.close();
  execFileSync('python3',['tools/candidate/grant_owner_equipment.py',
    path.join(saveDirectory,'cf6185d2-preview.sqlite3'),'data/catalog/catalog.json','--apply'],{encoding:'utf8'});
  execFileSync('python3',['-c',`import sqlite3,struct,sys
with sqlite3.connect(sys.argv[1]) as db:
    db.execute("PRAGMA trusted_schema=OFF")
    db.execute("BEGIN EXCLUSIVE")
    assert db.execute("PRAGMA application_id").fetchone()==(1128679504,)
    slot,actor=db.execute("SELECT slot,actor FROM cf_preview_guest").fetchone()
    assert slot==1 and actor.startswith(bytes((1,))+bytes("jungle","ascii")+bytes((0,)))
    offset=actor.index(0,actor.index(0,1)+1)+1
    assert struct.unpack_from("<d",actor,offset+16)[0]>0
    moved=actor[:offset]+struct.pack("<2d",*map(float,sys.argv[2:]))+actor[offset+16:]
    assert db.execute("UPDATE cf_preview_guest SET actor=? WHERE slot=1 AND actor=?",(moved,actor)).rowcount==1
`,path.join(saveDirectory,'cf6185d2-preview.sqlite3'),String(near.x),String(near.y)]);
  gateway=await startCandidateLocalGateway({...inputs,saveDirectory,port:Number(new URL(url).port),startupTimeoutMs:45000});
  await page.goto(url);
  const action=await painted('Play as guest','Ready');
  if(action.text==='Play as guest') await click('Play as guest');
  for (let tries=0;tries<4&&!(await state())?.live;++tries) {
    await click('Ready');await wait(500);
  }
  await until(async()=>{const s=await state();return s?.live&&s.map===4&&s.native.selector===4711320;},
    'The disposable equipment profile did not rejoin the saved Jungle site',6000);
  const inventoryButton={x:190*viewWidth/720,y:40*viewWidth/720};
  await sendTouch('touchStart',inventoryButton);await wait(110);await noTouch();
  await painted('Inventory');
  await wait(350);
  assert.equal((await state()).native.activeMenu,4);
  // On the native mobile inventory the equipped row stays on the game HUD;
  // close the bag, then drag a worn Basic into empty space to take it off.
  const tap=async p=>{await sendTouch('touchStart',p);await wait(100);await noTouch();};
  await tap({x:viewWidth-20,y:viewHeight-24});
  await until(async()=> (await state())?.native.activeMenu===0,'The native inventory did not close');
  await wait(550);
  const wornBefore=await state();
  assert.equal(wornBefore?.worn,1);
  const from={x:71,y:75}, to={x:185,y:215};
  await sendTouch('touchStart',from);await wait(175);
  for(let step=1;step<=12;step++){
    await sendTouch('touchMove',{x:from.x+(to.x-from.x)*step/12,y:from.y+(to.y-from.y)*step/12});
    await wait(34);
  }
  await wait(170);await noTouch();await wait(650);
  const gearAfter=await state();
  t.diagnostic(JSON.stringify({afterUnequip:gearAfter}));
  assert.ok(gearAfter?.pending.some(op=>op[0]===61)||gearAfter?.worn===0,
    'Dragging the worn Basic did not emit native standalone unequip');
  const openDummy=async()=>{
    await until(async()=> (await state())?.native.selector===4711320,'No native target button near the authored Dummy');
    // Stock bottom-left C slot, rotated onto the upper-left side; on touch
    // screens the icon has no keyboard label.
    const c={x:40*viewWidth/1080,y:40*viewWidth/1080};
    await sendTouch('touchStart',c);await wait(110);await noTouch();
    await until(async()=> (await state())?.native.activeMenu===5 && await label('Damage Type'),
      'The native touch control did not open the Target Dummy',4500);
    if (process.env.WORLD_DUMMY_DEBUG_SCREEN)
      await page.screenshot({path:process.env.WORLD_DUMMY_DEBUG_SCREEN.replace('.png','-open.png')});
  };
  await openDummy();
  await painted(/^Base Body Damage/);
  await painted(/^Base Armor/);
  await painted('Damage Type');
  await painted('Body Type');
  const entered=(await state()).pos;
  assert.ok(distance(entered,target)<=305,'Rendered panel is not from the authored dummy');
  const initial=(await state()).options;
  assert.deepEqual(initial,[10,1,0,0]);
  await click('Lightning');
  await until(async()=> (await state())?.options[2]===2,'Native Dummy edit got stuck behind standalone unequip',3500);
  await click('Armored');
  await until(async()=> (await state())?.options[3]===1,'Native Body Type did not reach server view');
  const changeSlider=async(initial,index,heading)=>{
    const h=await painted(heading), scale=viewWidth/1080;
    const minimum=index===0 ? 1 : 0;
    const left=h.y-148*scale, width=296*scale, x=h.x-28*scale;
    const from=left+width*(initial-minimum)/(50-minimum);
    await sendTouch('touchStart',{x,y:from});await wait(110);
    for(let step=1;step<=8;step++) {
      await sendTouch('touchMove',{x,y:from+(left+width*.69-from)*step/8});
      await wait(30);
    }
    await wait(120);await noTouch();
    await wait(650);
    return until(async()=>{
      const published=await state();
      const v=published?.options[index];
      // Ignore intermediate slider values until the reliable mutation is
      // acknowledged. Verify the drag reached the intended part of the scale.
      return Number.isInteger(v)&&v!==initial && v>=25 && v<=40 &&
        published.pending.every(op=>op[0]!==61 && op[0]!==1) ? {v} : undefined;
    },'Dragging the rotated native slider did not settle at the server: '+heading,7000);
  };
  const damage=(await changeSlider(initial[0],0,/^Base Body Damage/)).v;
  const armor=(await changeSlider(initial[1],1,/^Base Armor/)).v;
  // The sliders may paint optimistically before the reliable reply arrives.
  // Wait for the actual queue to drain without treating a local value as an ACK.
  const settled=await until(async()=>{
    const published=await state();
    if (!published || published.pending.some(op=>op[0]===61 || op[0]===1)) return;
    return published;
  },'Equipment or Dummy mutations did not drain from the native queue',6000);
  const changed=settled.options;
  assert.deepEqual(changed,[damage,armor,2,1]);
  assert.equal(settled.worn,0,'The unequipped slot must be cleared by the authority');
  assert.ok(settled.pending.every(op=>op[0]!==61 && op[0]!==1),
    'Do not leave an acknowledged equipment or Dummy mutation pending');
  t.diagnostic(JSON.stringify({initial,changed,device:await page.evaluate(()=>({
    dpr:devicePixelRatio,scale:visualViewport.scale,touch:navigator.maxTouchPoints,
    rotated:document.querySelector('#canvas').dataset.fakeLandscape
  }))}));
  assert.deepEqual(errors,[]);
});
