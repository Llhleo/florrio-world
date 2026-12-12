import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium, devices } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { installNativeUiObserver, readNativeUi } from '../../tools/client/native-ui.mjs';

const inputs={assets:process.env.WORLD_CANDIDATE_ASSETS, binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY};
const chrome=process.env.WORLD_BROWSER;
test('portrait mobile loadout edits survive restart and native Abandon/Ready', {
  skip:!(inputs.assets && inputs.binary && chrome),timeout:140000,
}, async t=>{
  const saveDirectory=await mkdtemp(path.join(tmpdir(),'cf-equipment-test-'));
  const db=path.join(saveDirectory,'cf6185d2-preview.sqlite3');
  let gateway=await startCandidateLocalGateway({...inputs,saveDirectory});
  const {url}=gateway;
  t.after(async()=>{await gateway.close();await rm(saveDirectory,{recursive:true,force:true});});
  const browser=await chromium.launch({executablePath:chrome,args:[
    '--no-proxy-server','--disable-quic','--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  ]});
  t.after(()=>browser.close());
  const context=await browser.newContext({...devices['iPhone 13 Pro Max'],locale:'en-US',serviceWorkers:'block',
    viewport:{width:428,height:744},deviceScaleFactor:1});
  await context.route('**/*',route=>new URL(route.request().url()).origin===url ? route.continue() : route.abort());
  await context.addInitScript(installNativeUiObserver);
  await context.addInitScript(()=>{if(location.protocol==='http:') localStorage.setItem('florrio_tutorial','complete');});
  const page=await context.newPage();
  const touch=await context.newCDPSession(page);
  const errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  const wait=ms=>page.waitForTimeout(ms);
  const painted=async(...texts)=>{
    const deadline=Date.now()+22000;
    do {
      const rows=await readNativeUi(page);
      const p=rows.find(l=>texts.includes(l.text));
      if(p) return p;
      assert.deepEqual(errors,[]);
      await wait(75);
    } while(Date.now()<deadline);
    assert.fail('Native portrait labels missing: '+texts+' '+JSON.stringify(await readNativeUi(page)));
  };
  // The observer returns display-normalized logical canvas coordinates.
  // The original portrait renderer physically rotates the canvas 90 degrees.
  const screen=({x,y})=>({x:428*(1-y/744),y:744*x/428});
  const point=(x,y)=>screen({x:x*428/744,y:y*744/428});
  const tap=async(x,y)=>{
    const p=point(x,y);
    await page.touchscreen.tap(p.x,p.y);
    await wait(400);
  };
  const click=async text=>{
    await painted(text);await wait(450);
    const p=screen(await painted(text));
    await page.touchscreen.tap(p.x,p.y);await wait(450);
  };
  const go=async(level)=>{
    const first=(await painted('Play as guest','OK','Ready','Skip')).text;
    if(first==='Play as guest') await click(first);
    if(level===1) {
      await painted('OK');
      const name=page.locator('input.textInput[maxlength="13"]');
      await name.tap();await name.fill('Portrait_12');await click('OK');
    } else {
      const next=(await painted('Ready','Skip')).text;
      if(next==='Skip') await click(next);
    }
    for(let i=0;i<4;++i) {
      const labels=await readNativeUi(page);
      if(labels.some(p=>p.text==='Lvl '+level)) break;
      if(labels.some(p=>p.text==='Ready')) await click('Ready');
      await wait(800);
    }
    await painted('Lvl '+level);
  };
  const stop=async()=>{await page.goto('about:blank');await gateway.close();};
  const resume=async()=>{
    gateway=await startCandidateLocalGateway({...inputs,saveDirectory,port:Number(new URL(url).port)});
    await page.goto(url);await go(200);
  };
  const slot=async()=>page.evaluate(()=>{
    const heap=Module.HEAPU8,d=new DataView(heap.buffer),ptr=p=>d.getUint32(p,true);
    const actor=ptr(ptr(ptr(4575808))+96),flower=actor&&ptr(actor+76);
    if(!flower) return null;
    return Array.from(heap.slice(flower+24,flower+64));
  });
  const drag=async(from,to)=>{
    await touch.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[from]});await wait(200);
    for(let j=1;j<=10;++j){
      await touch.send('Input.dispatchTouchEvent',{type:'touchMove',touchPoints:[{
        x:from.x+(to.x-from.x)*j/10,y:from.y+(to.y-from.y)*j/10
      }]});
      await wait(35);
    }
    await touch.send('Input.dispatchTouchEvent',{type:'touchEnd',touchPoints:[]});await wait(700);
  };
  await page.goto(url);await go(1);await painted('Basic');await stop();
  const op=(name,...args)=>execFileSync('python3',['tools/candidate/'+name+'.py',db,...args],{encoding:'utf8'});
  const owner=['--nickname','Portrait_12','--apply'];
  op('set_owner_test_level',...owner);
  op('grant_owner_equipment','data/catalog/catalog.json','--apply');
  op('grant_owner_fossil',...owner);
  op('grant_owner_talents_gallery',...owner);
  await resume();
  assert.equal(await page.locator('#canvas').getAttribute('data-fake-landscape'),'true');

  const search=page.locator('input.textInput[maxlength="20"]:visible');
  const showItem=async(name,rank)=>{
    await search.tap();await search.fill(name);await painted(name);await wait(500);
    const header=await painted(rank);
    return screen({...header,y:header.y+33*744/428});
  };
  const waitSlots=async(expected,label)=>{
    const end=Date.now()+4000;
    let result;
    do {
      result=await slot();
      if(result && expected.every(([id,type,rank])=>result[id*2]===type && result[id*2+1]===rank)) return;
      await wait(50);
    } while(Date.now()<end);
    assert.fail(label+': slots '+JSON.stringify(result));
  };
  const active=[{x:71,y:74},{x:71,y:122}], alternate={x:29,y:68};
  await waitSlots([[0,1,0],[1,1,0],[10,0,0]],'Starter loadout was not projected');
  await drag(active[0],point(300,100));
  await waitSlots([[0,0,0],[1,1,0]],'Native standalone drag did not return the initial Basic to inventory');
  await drag(active[1],point(300,100));
  await waitSlots([[0,0,0],[1,0,0]],'Another worn Basic could not be removed');
  await tap(23,316);
  await painted('Inventory');
  await wait(550);
  await drag(await showItem('Fossil','Eternal'),active[0]);
  await waitSlots([[0,119,8],[1,0,0],[10,0,0]],'An owned Fossil could not equip in the emptied primary slot');
  await painted('x19');
  await drag(await showItem('Dust','Eternal'),alternate);
  await waitSlots([[0,119,8],[1,0,0],[10,111,8]],'An owned Dust could not equip in the alternate slot');
  await stop();
  await resume();
  await waitSlots([[0,119,8],[1,0,0],[10,111,8]],'Restart lost an equipped item or reintroduced removed Basic');
  await drag(active[0],alternate);
  await waitSlots([[0,111,8],[1,0,0],[10,119,8]],'Dragging between occupied rows did not swap both items');
  await drag(alternate,active[1]);
  await waitSlots([[0,111,8],[1,119,8],[10,0,0]],'Dragging into an empty slot did not move the worn item');
  await stop();
  await resume();
  const committed=[[0,111,8],[1,119,8],[10,0,0]];
  await waitSlots(committed,'Both slot swaps must survive restart');
  // In the Lv200 portrait toolbar the actual red X at (408,183) is
  // the landscape canvas point (183,20). This touch emits exit status 4
  // on the pinned native client, unlike the desktop mouse's status 3.
  await tap(183,20);
  await painted('Ready');
  assert.equal(await slot(),null,'The old flower remained attached after Abandon');
  await click('Ready');
  await waitSlots(committed,'The same username lost its committed loadout after Abandon and Ready');
  await painted('Lvl 200');
  assert.deepEqual(errors,[]);
});
