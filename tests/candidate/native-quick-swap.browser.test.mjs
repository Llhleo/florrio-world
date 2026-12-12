import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { installNativeUiObserver, readNativeUi } from '../../tools/client/native-ui.mjs';

const inputs={assets:process.env.WORLD_CANDIDATE_ASSETS, binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY};
test('native R press swaps authoritative active/reserve petal rows', {
  skip:!(inputs.assets && inputs.binary && process.env.WORLD_BROWSER),timeout:100000,
}, async t=>{
  const saveDirectory=await mkdtemp(path.join(tmpdir(),'cf-quick-swap-'));
  const db=path.join(saveDirectory,'cf6185d2-preview.sqlite3');
  let gateway=await startCandidateLocalGateway({...inputs,saveDirectory});
  const {url}=gateway;
  t.after(async()=>{await gateway.close();await rm(saveDirectory,{recursive:true,force:true});});
  const browser=await chromium.launch({executablePath:process.env.WORLD_BROWSER,args:[
    '--no-proxy-server','--disable-quic','--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  ]});
  t.after(()=>browser.close());
  const context=await browser.newContext({locale:'en-US',serviceWorkers:'block',
    viewport:{width:1280,height:900},deviceScaleFactor:1});
  await context.route('**/*',route=>new URL(route.request().url()).origin===url ? route.continue() : route.abort());
  await context.addInitScript(installNativeUiObserver);
  await context.addInitScript(()=>{if(location.protocol==='http:')localStorage.setItem('florrio_tutorial','complete');});
  const page=await context.newPage();
  const errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  const wait=ms=>page.waitForTimeout(ms);
  const until=async(fn,message,timeout=23000)=>{
    const limit=Date.now()+timeout;
    do{
      const result=await fn();
      if(result) return result;
      assert.deepEqual(errors,[]);
      await wait(60);
    }while(Date.now()<limit);
    assert.fail(message+': '+(await readNativeUi(page)).map(x=>x.text));
  };
  const painted=(...labels)=>until(async()=>(await readNativeUi(page)).find(l=>labels.includes(l.text)),
    'Native labels missing: '+labels);
  const click=async text=>{
    await painted(text);await wait(450);
    const {x,y}=await painted(text);
    await page.mouse.move(x,y);await wait(90);
    await page.mouse.click(x,y,{delay:65});await wait(450);
  };
  const go=async(level)=>{
    const first=(await painted('Play as guest','OK','Ready','Skip')).text;
    if(first==='Play as guest') await click(first);
    if(level===1) {
      await painted('OK');
      const name=page.locator('input.textInput[maxlength="13"]');
      await name.click();await name.fill('QuickSwap_12');await click('OK');
    } else {
      const next=(await painted('Ready','Skip')).text;
      if(next==='Skip') await click(next);
    }
    for(let i=0;i<4;++i){
      const labels=await readNativeUi(page);
      if(labels.some(p=>p.text==='Lvl '+level))break;
      if(labels.some(p=>p.text==='Ready'))await click('Ready');
      await wait(750);
    }
    await painted('Lvl '+level);
    await page.mouse.move(640,450);
  };
  const stop=async()=>{await page.goto('about:blank');await gateway.close();};
  const resume=async()=>{
    gateway=await startCandidateLocalGateway({...inputs,saveDirectory,port:Number(new URL(url).port)});
    await page.goto(url);await go(200);
  };
  const slots=async()=>page.evaluate(()=>{
    const heap=Module.HEAPU8,d=new DataView(heap.buffer),ptr=p=>d.getUint32(p,true);
    const actor=ptr(ptr(ptr(4575808))+96),flower=actor&&ptr(actor+76);
    if(!flower)return [];
    return Array.from(heap.slice(flower+24,flower+64));
  });
  const matches=async(expected)=>{const row=await slots();return expected.every(([i,id,rank])=>
    row[2*i]===id && row[2*i+1]===rank);};
  const stage=async(expected,note)=>until(()=>matches(expected),note,5000);
  const basics=Array.from({length:5},(_,i)=>[i,1,0]);
  const cleared=Array.from({length:5},(_,i)=>[i,0,0]);
  await page.goto(url);await go(1);await painted('Basic');
  await stage(basics,'Fresh five-slot primary row');
  await page.keyboard.press('r');
  await stage([...cleared,...basics.map(([i,id,rank])=>[i+5,id,rank])],
    'R did not move a five-slot starter row into its packed reserve positions');
  await page.keyboard.press('r');
  await stage([...basics,...cleared.map(([i,id,rank])=>[i+5,id,rank])],
    'Second R did not move Basic back to the active row');
  await stop();
  const op=(name,...args)=>execFileSync('python3',['tools/candidate/'+name+'.py',db,...args],{encoding:'utf8'});
  const owner=['--nickname','QuickSwap_12','--apply'];
  op('set_owner_test_level',...owner);
  op('grant_owner_equipment','data/catalog/catalog.json','--apply');
  op('grant_owner_fossil',...owner);
  // The gateway is stopped, and only the test-only SQLite copy is staged.
  execFileSync('python3',['-c',`import sqlite3,sys
with sqlite3.connect(sys.argv[1]) as db:
    blob,=db.execute("SELECT actor from cf_preview_guest where slot=1").fetchone()
    ptr=blob.index(0,blob.index(0,1)+1)+1
    assert blob[ptr+48:ptr+51]==bytes([200,1,0])
    wear=bytes([1,0,1,0])+bytes(8)+bytes([7,2,119,8])+bytes(8)
    assert blob[ptr+51:ptr+76]==bytes([1,0])*5+bytes(15)
    db.execute("UPDATE cf_preview_guest SET actor=? where slot=1",(blob[:ptr+51]+wear+blob[ptr+76:],))
`,db]);
  await resume();
  const before=[[0,1,0],[1,1,0],[5,7,2],[6,119,8]];
  const swapped=[[0,7,2],[1,119,8],[5,1,0],[6,1,0]];
  await stage(before,'Initial five-slot owner reserve projection is not packed');
  await page.keyboard.press('r');
  await stage(swapped,'R did not swap both occupied row pairs');
  // Confirm the real purple Iris appears in the world near the followed
  // flower after its ordinary recharge, not only in the bottom loadout.
  await until(()=>page.evaluate(()=>{
    const c=Module.canvas, size=200;
    const data=c.getContext('2d').getImageData(c.width/2-100,c.height/2-100,size,size).data;
    let pixels=0;
    for(let i=0;i<data.length;i+=4){
      const r2=(i/4%size-100)**2+(Math.floor(i/4/size)-100)**2;
      if(r2>27**2 && r2<90**2 && data[i]>155 && data[i+1]<155 && data[i+2]>170)++pixels;
    }
    return pixels>20;
  }),'Active Iris never materialized in the native orbit after R',14000);
  await stop();
  const persisted=JSON.parse(execFileSync('python3',['-c',`import json,sqlite3,sys
with sqlite3.connect('file:'+sys.argv[1]+'?mode=ro',uri=True) as db:
    blob,=db.execute("SELECT actor from cf_preview_guest where slot=1").fetchone()
    p=blob.index(0,blob.index(0,1)+1)+1+51
    slots=[]
    for _ in range(20):
        t=blob[p]; p+=1
        q=blob[p] if t else 0; p+=bool(t)
        slots.extend((t,q))
    print(json.dumps(slots))
`,db],{encoding:'utf8'}));
  assert.deepEqual(persisted.slice(0,4),[7,2,119,8],'R must persist the authoritative primary row');
  assert.deepEqual(persisted.slice(20,24),[1,0,1,0],'Storage must retain the fixed reserve offset');
  await resume();
  await stage(swapped,'Restart did not restore both packed rows');
  await page.keyboard.press('1');
  await stage([[0,1,0],[1,119,8],[5,7,2],[6,1,0]],'Number 1 did not swap only its active/reserve pair');
  assert.deepEqual(errors,[]);
});
