import assert from 'node:assert/strict';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { installNativeUiObserver, readNativeUi } from '../../tools/client/native-ui.mjs';

const inputs = {assets:process.env.WORLD_CANDIDATE_ASSETS, binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY};
const distance = (a,b) => Math.hypot(a.x-b.x,a.y-b.y);
const viewWidth = 1280, viewHeight = 900;
const middle = {x:viewWidth/2,y:viewHeight/2};
const rarityRadius = [25,30,37.5,47.5,75,125,200,325];

function mapNavigation(map, origin) {
  const limit = 10000, margin = 65, step = 110;
  const candidates = map.spawnAreas.filter(x => x.point && x.mobs === 'dummy:1').map(a => ({
    x:a.center[0], y:a.center[1], id:a.objectId, radius:rarityRadius[a.forceRarity],
  })).sort((a,b) => distance(a,origin)-distance(b,origin));
  const polygons = map.collision.map(points => ({
    points, left:Math.min(...points.map(p=>p[0]))-margin, right:Math.max(...points.map(p=>p[0]))+margin,
    top:Math.min(...points.map(p=>p[1]))-margin, bottom:Math.max(...points.map(p=>p[1]))+margin,
  })).filter(r=>r.right>=origin.x-limit && r.left<=origin.x+limit &&
      r.bottom>=origin.y-limit && r.top<=origin.y+limit);
  const clear = ({x,y}) => {
    if (x<map.bounds.minX+margin || x>map.bounds.maxX-margin ||
        y<map.bounds.minY+margin || y>map.bounds.maxY-margin) return false;
    for (const {points,left,right,top,bottom} of polygons) {
      if (x<left || x>right || y<top || y>bottom) continue;
      let inside = false;
      for (let i=0,j=points.length-1; i<points.length; j=i++) {
        const [ax,ay] = points[j], [bx,by] = points[i];
        const dx=bx-ax, dy=by-ay;
        const t=Math.min(1,Math.max(0,((x-ax)*dx+(y-ay)*dy)/(dx*dx+dy*dy || 1)));
        if (Math.hypot(x-ax-t*dx,y-ay-t*dy)<margin) return false;
        if ((ay>y)!==(by>y) && x < ax+(y-ay)*dx/dy) inside=!inside;
      }
      if (inside) return false;
    }
    return true;
  };
  const segment = (a,b) => {
    const n=Math.ceil(distance(a,b)/45);
    for (let i=1; i<=n; ++i)
      if (!clear({x:a.x+(b.x-a.x)*i/n, y:a.y+(b.y-a.y)*i/n})) return false;
    return true;
  };
  const direct = target => {
    const scale=1-(target.radius+110)/distance(target,origin);
    return {x:origin.x+(target.x-origin.x)*scale,y:origin.y+(target.y-origin.y)*scale};
  };
  // Prefer an obstruction-free direct route to a real authored Dummy;
  // otherwise search a small collision-only grid around the native spawn.
  const simple=candidates.find(target=>segment(origin,direct(target)));
  if (simple) return {target:simple, waypoints:[direct(simple)]};

  const score = p => Math.min(...candidates.map(c=>Math.max(0,distance(c,p)-c.radius-140)));
  const key = (i,j) => i+','+j;
  const start = {...origin,i:0,j:0,g:0,f:score(origin)};
  const open=new Map([[key(0,0),start]]), visited=new Set();
  while (open.size) {
    const here = [...open.values()].reduce((a,b)=>a.f<b.f ? a : b);
    const hkey=key(here.i,here.j);
    open.delete(hkey); visited.add(hkey);
    const target=candidates.find(a=>distance(a,here)<=a.radius+155 && distance(a,here)>=a.radius+70);
    if (target) {
      const nodes=[];
      for (let step=here; step.prev; step=step.prev) nodes.push(step);
      const path = nodes.reverse(), waypoints=[];
      for (let i=0, from=origin; i<path.length; ) {
        let j=path.length-1;
        while (j>i && !segment(from,path[j])) --j;
        waypoints.push(path[j]); from=path[j]; i=j+1;
      }
      return {target,waypoints};
    }
    for (let di=-1; di<=1; ++di) for(let dj=-1; dj<=1; ++dj) {
      if (!di&&!dj) continue;
      const i=here.i+di,j=here.j+dj, id=key(i,j);
      if (visited.has(id)||Math.abs(i*step)>limit||Math.abs(j*step)>limit) continue;
      const next={i,j,x:origin.x+i*step,y:origin.y+j*step,g:here.g+Math.hypot(di,dj)*step,prev:here};
      if (open.get(id)?.g<=next.g||!segment(here,next)) continue;
      next.f=next.g+score(next);
      open.set(id,next);
    }
  }
  throw Error('No authored Jungle Dummy walkable from initial position');
}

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
  const nativePoint=t=>t && {x:d.getFloat32(t+40,true),y:d.getFloat32(t+36,true),
      ix:d.getFloat64(t+360,true),iy:d.getFloat64(t+368,true)};
  return {map, live:!!(actor && transform && hp && heap[hp+12]>0 && !(heap[view+12]&4)),
    pos:nativePoint(transform), options:[heap[view+41],heap[view+92],heap[view+40],heap[view+60]],
    native:{selector:ptr(5720148), activeMenu:ptr(4561860)}};
}

test('native Jungle Target Dummy accepts all four controls and retains them after leaving', {
  skip:!(inputs.assets && inputs.binary && process.env.WORLD_BROWSER), timeout:105000,
}, async t => {
  const map=JSON.parse(await readFile(new URL('../../data/maps/world/jungle.compiled.json',import.meta.url),'utf8'));
  const saveDirectory=await mkdtemp(path.join(tmpdir(),'world-jungle-dummy-'));
  let gateway, browser;
  t.after(async()=> {
    await browser?.close();
    await gateway?.close();
    await rm(saveDirectory,{recursive:true,force:true});
  });
  gateway=await startCandidateLocalGateway({...inputs,saveDirectory});
  const {url}=gateway;
  browser=await chromium.launch({executablePath:process.env.WORLD_BROWSER,args:[
    '--no-proxy-server', '--disable-quic','--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  ]});
  const context=await browser.newContext({serviceWorkers:'block', locale:'en-US',viewport:{width:viewWidth,height:viewHeight}});
  await context.route('**/*', route=>new URL(route.request().url()).origin===url ? route.continue() : route.abort());
  const sameSocketOrigin=url.replace(/^http/,'ws');
  await context.routeWebSocket('**/*',route=>{
    if (new URL(route.url()).origin===sameSocketOrigin) route.connectToServer();
    else route.close();
  });
  await context.addInitScript(installNativeUiObserver);
  await context.addInitScript(()=>localStorage.setItem('florrio_tutorial','complete'));
  const page=await context.newPage();
  const state=()=>page.evaluate(nativeState), display=()=>readNativeUi(page);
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
    throw Error(note+'; state='+JSON.stringify(await state())+'; visible='+JSON.stringify((await display()).map(x=>x.text)));
  };
  const label=async(...texts)=>(await display()).find(p=>texts.some(s=>
    typeof s==='string' ? p.text.trim()===s : s.test(p.text.trim())));
  const painted=(...texts)=>until(()=>label(...texts),'Missing canvas label '+texts.join('/'));
  const move=({x,y})=>page.mouse.move(Math.round(x),Math.round(y));
  const click=async(...texts)=>{
    await painted(...texts);await wait(375);
    const p=await painted(...texts);
    await move(p);await wait(90);
    await page.mouse.click(p.x,p.y,{delay:65});
    await wait(220);
  };
  await page.goto(url);
  await click('Play as guest');
  await painted('OK');
  await page.locator('input.textInput[maxlength="13"]').fill('Dummy_Ctrl');
  await click('OK');
  await painted('Jungle');
  for (let tries=0;tries<4&&(await state())?.map!==4;++tries) {
    await click('Jungle');
    await move(middle);
    await wait(600);
  }
  await until(async()=> (await state())?.map===4,'Native picker did not select Jungle');
  for (let tries=0;tries<4&&!(await state())?.live;++tries) {
    await click('Ready');
    await move(middle);
    await wait(500);
  }
  const spawn=(await until(async()=>{
    const s=await state();return s?.live&&s.map===4&&s.pos;
  },'Did not enter the authored Jungle')).valueOf();
  assert.equal(await label('Damage Type'),undefined);
  const {target,waypoints}=mapNavigation(map,spawn);
  t.diagnostic(JSON.stringify({spawn,target,waypoints:waypoints.map(p=>[p.x,p.y])}));
  const advance=async(point,tolerance,maxTime,opening=false)=>{
    const deadline=Date.now()+maxTime;
    do {
      const s=await state();
      assert.ok(s?.live&&s.map===4, 'Lost the living Jungle test player');
      if (distance(s.pos,point)<=tolerance || opening&&await label('Damage Type')) return s;
      const dx=point.x-s.pos.x,dy=point.y-s.pos.y,ratio=390/Math.hypot(dx,dy);
      await move({x:middle.x+dx*ratio,y:middle.y+dy*ratio});
      await wait(190);
    }while(Date.now()<deadline);
    throw Error('Could not walk to authored marker; point='+JSON.stringify(point)+' current='+JSON.stringify(await state()));
  };
  for (const [i,waypoint] of waypoints.entries()){
    await advance(waypoint, i===waypoints.length-1 ? 60 : 45, 28500,true);
    if (await label('Damage Type')) break;
  }
  await move(middle);
  const openDummy=async(pointer=false)=>{
    await until(async()=> (await state())?.native.selector===4711320,'No native target button near the authored Dummy');
    if (await label('Damage Type')) return;
    if (pointer) {
      const c=await painted('[C]');
      await move({x:c.x-14,y:c.y-15});
      await wait(75);
      await page.mouse.down();await wait(65);await page.mouse.up();
    } else await page.keyboard.press('c');
    await until(async()=> (await state())?.native.activeMenu===5 && await label('Damage Type'),
      'The native [C] control did not open the Target Dummy',4500);
    if (process.env.WORLD_DUMMY_DEBUG_SCREEN)
      await page.screenshot({path:process.env.WORLD_DUMMY_DEBUG_SCREEN.replace('.png','-open.png')});
  };
  await openDummy(true);
  await painted(/^Base Body Damage/);
  await painted(/^Base Armor/);
  await painted('Damage Type');
  await painted('Body Type');
  const entered=(await state()).pos;
  assert.ok(distance(entered,target)<=target.radius+230,'Rendered panel is not from the authored dummy');
  const initial=(await state()).options;
  assert.deepEqual(initial,[10,1,0,0]);
  await click('Lightning');
  await until(async()=> (await state())?.options[2]===2,'Native Damage Type did not reach server view');
  await click('Armored');
  await until(async()=> (await state())?.options[3]===1,'Native Body Type did not reach server view');
  const changeSlider=async(initial, index, heading)=>{
    // Drag the actual thumb from the projected value. The unmodified canvas
    // lays out each 296-unit track directly below the corresponding heading.
    const h=await painted(heading), scale=viewHeight/1080, y=h.y+28*scale;
    const minimum=index===0 ? 1 : 0;
    const left=h.x-148*scale, width=296*scale;
    const from=left+width*(initial-minimum)/(50-minimum);
    await move({x:from,y});await wait(90);await page.mouse.down();await wait(110);
    await page.mouse.move(Math.round(left+width*.69),Math.round(y),{steps:8});
    await wait(120);await page.mouse.up();
    await wait(650); // Native drag notifications settle after release.
    return until(async()=>{
      const v=(await state())?.options[index];
      return Number.isInteger(v)&&v!==initial ? v : undefined;
    }, 'Dragging the native slider did not reach server: '+heading, 5000);
  };
  const damage=await changeSlider(initial[0],0,/^Base Body Damage/);
  const armor=await changeSlider(initial[1],1,/^Base Armor/);
  assert.ok(damage>=1&&damage<=50);
  assert.ok(armor>=0&&armor<=50);
  const changed=(await state()).options;
  assert.deepEqual(changed,[damage,armor,2,1]);
  // The original crafting pane freezes mouse movement while open.
  await move(middle);
  await page.keyboard.press('c');
  await until(async()=> (await state())?.native.activeMenu!==5 && !(await label('Damage Type')),
    'C did not close the native crafting panel');
  const last = waypoints.at(-2) ?? spawn;
  const vlen=distance(entered,last), scale=Math.min(1,500/vlen);
  const retreat={x:entered.x+(last.x-entered.x)*scale,y:entered.y+(last.y-entered.y)*scale};
  await advance(retreat,55,12000);
  await move(middle);
  await until(async()=> (await state())?.native.selector!==4711320 && !(await label('Damage Type')),
    'Native dummy remained available outside the interaction range');
  await page.keyboard.press('c');
  await wait(250);
  assert.equal((await state()).native.activeMenu,0);
  assert.equal(await label('Damage Type'),undefined);
  await advance(entered,60,12000,true);
  await move(middle);
  await openDummy();
  await until(async()=>JSON.stringify((await state())?.options)===JSON.stringify(changed),
    'The acknowledged settings were lost when reopening the native panel');
  t.diagnostic(JSON.stringify({entered,retreat,initial,changed}));
  assert.deepEqual(errors,[]);
});
