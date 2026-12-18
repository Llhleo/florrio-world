import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';

const inputs={assets:process.env.WORLD_CANDIDATE_ASSETS,binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY,startupTimeoutMs:45000};
const enabled=Boolean(inputs.assets && inputs.binary && process.env.WORLD_BROWSER);

// Disposable single owner, private loopback process and synthetic touch input.
// The real cf6185d2 client receives every state change through the gateway.
test('native independent and equipment-linked talent presets survive a restart', {
  skip:!enabled,timeout:220000,
},async t=>{
  const saveDirectory=await mkdtemp(path.join(tmpdir(),'cf-talent-test-'));
  const db=path.join(saveDirectory,'cf6185d2-preview.sqlite3');
  let gateway;
  t.after(async()=>{
    await gateway?.close();
    await rm(saveDirectory,{recursive:true,force:true});
  });
  gateway=await startCandidateLocalGateway({...inputs,saveDirectory});
  const {url}=gateway;
  const browser=await chromium.launch({executablePath:process.env.WORLD_BROWSER,args:[
    '--no-proxy-server','--disable-quic','--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  ]});
  t.after(()=>browser.close());
  const context=await browser.newContext({serviceWorkers:'block',locale:'en-US',
    viewport:{width:1280,height:720},hasTouch:true,isMobile:true,deviceScaleFactor:1});
  await context.route('**/*',route=>new URL(route.request().url()).origin===url?route.continue():route.abort());
  await context.addInitScript(()=>{
    if (location.origin.startsWith('http')) localStorage.setItem('florrio_tutorial','complete');
    const offscreen=new WeakMap();
    window.labels=Object.create(null);
    const record=(ctx,label,p)=>{
      const canvas=ctx.canvas;
      if (canvas?.id==='canvas' && p.x>=0 && p.y>=0 && p.x<canvas.width && p.y<canvas.height) {
        const rect=canvas.getBoundingClientRect();
        window.labels[label]={x:rect.x+p.x*rect.width/canvas.width,y:rect.y+p.y*rect.height/canvas.height,at:performance.now()};
      } else if (canvas) {
        const marks=offscreen.get(canvas) || new Map();
        marks.set(label,p);
        offscreen.set(canvas,marks);
      }
    };
    const fill=CanvasRenderingContext2D.prototype.fillText;
    CanvasRenderingContext2D.prototype.fillText=function(text,x,y,...rest) {
      const result=fill.call(this,text,x,y,...rest);
      const span=this.measureText(text);
      record(this,text,new DOMPoint(x+(span.actualBoundingBoxRight-span.actualBoundingBoxLeft)/2,
        y+(span.actualBoundingBoxDescent-span.actualBoundingBoxAscent)/2).matrixTransform(this.getTransform()));
      return result;
    };
    const blit=CanvasRenderingContext2D.prototype.drawImage;
    CanvasRenderingContext2D.prototype.drawImage=function(source,...args) {
      const result=blit.call(this,source,...args);
      const marks=offscreen.get(source);
      if (marks && source!==this.canvas && this.globalAlpha>0.05) {
        const [sx,sy,sw,sh,dx,dy,dw,dh]=args.length===8?args:
          [0,0,source.width,source.height,args[0],args[1],args[2]??source.width,args[3]??source.height];
        for (const [label,p] of marks) if (sw>0 && sh>0 && p.x>=sx && p.x<sx+sw && p.y>=sy && p.y<sy+sh)
          record(this,label,new DOMPoint(dx+(p.x-sx)*dw/sw,dy+(p.y-sy)*dh/sh).matrixTransform(this.getTransform()));
      }
      return result;
    };
  });
  const page=await context.newPage();
  const errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  const wait=ms=>page.waitForTimeout(ms);
  const until=async(f,arg,note,timeout=15000)=>{
    const end=Date.now()+timeout;
    do {
      assert.deepEqual(errors,[]);
      const value=await page.evaluate(f,arg);
      if (value) return value;
      await wait(60);
    } while (Date.now()<end);
    throw new Error(note+'; visible: '+await page.evaluate(()=>Object.keys(labels)
      .filter(k=>performance.now()-labels[k].at<500).slice(-14).join(',')));
  };
  const painted=label=>until(l=>labels[l] && performance.now()-labels[l].at<450,label,'Missing native '+label);
  const tap=async label=>{
    await painted(label);
    await wait(450);
    const {x,y}=await page.evaluate(l=>labels[l],label);
    await page.touchscreen.tap(x,y);
    await wait(400);
  };
  const ready=async (level,expectBasic=true)=>{
    await painted('Ready');
    await wait(700); // native title transitions before enabling its hit box
    for (let attempt=0;attempt<3;++attempt) {
      if (await page.evaluate(l=>!!labels[l],level)) break;
      const waiting=await page.evaluate(()=>labels.Ready && performance.now()-labels.Ready.at<350);
      if (waiting) await tap('Ready');
      await wait(500);
    }
    await painted(level);
    if(expectBasic) await painted('Basic');
  };
  const stop=async()=>{await page.goto('about:blank');await gateway.close();};
  const resume=async(enter=true)=>{
    gateway=await startCandidateLocalGateway({...inputs,saveDirectory,port:Number(new URL(url).port)});
    await page.goto(url);
    const first=await until(()=>labels['Play as guest']?'Play as guest':
      (labels.Skip||labels.Ready||labels['Add a Passkey to keep playing'])?'title':false,null,'Missing start');
    if (first==='Play as guest') await tap(first);
    const prompt=await until(()=>labels.Skip?'Skip':labels.Ready?'Ready':false,null,'Missing native title',25000);
    if (prompt==='Skip') await tap('Skip');
    if (enter) await enterTalents();
  };
  const enterTalents=async()=>{
    await ready('Lvl 200');
    await wait(500);
    await page.touchscreen.tap(29,640);
    await painted('Talents');
    await wait(450);
  };
  const verify=async(tp,ids)=>{
    await painted(String(tp));
    const expected=Array(14).fill(0);
    for (const id of ids) expected[id>>3]|=1<<(id&7);
    // Confirm the account projection, followed flower and actual budget.
    // These reads do not write to the heap or inject any game command.
    await until(bits=>{
      const heap=window.Module.HEAPU8;
      const view=new DataView(heap.buffer);
      const ptr=p=>p>0 && p+4<=heap.length ? view.getUint32(p,true):0;
      const camera=ptr(4575800)?ptr(ptr(4575808)):0;
      const actor=camera && ptr(camera+96),flower=actor && ptr(actor+76);
      return flower && ptr(5145836)===200 &&
        bits.every((b,i)=>b===heap[5138872+i] && b===heap[flower+146+i]);
    },expected,'Account and actual flower disagree after talent update '+ids,5000);
  };
  const slot=async index=>{
    const x=503,y=295+21.5*index;
    await page.touchscreen.tap(x,y);
  };
  const equipmentPage=index=>until(index=>{
    const heap=window.Module.HEAPU8,view=new DataView(heap.buffer);
    const ptr=p=>p>0 && p+4<=heap.length ? view.getUint32(p,true):0;
    const camera=ptr(4575800)?ptr(ptr(4575808)):0;
    const actor=camera && ptr(camera+96),flower=actor && ptr(actor+76);
    return flower && heap[flower+164]===index;
  },index,'Wrong active native equipment page: '+index,6000);
  const stored=async(index,ids)=>{
    const expected=Array(14).fill(0);
    for(const id of ids) expected[id>>3]|=1<<(id&7);
    await until(({index,bits})=>{
      const heap=window.Module?.HEAPU8;
      return heap && bits.every((b,i)=>heap[6357466+14*index+i]===b);
    },{index,bits:expected},'Native preset slot did not retain its mask');
  };
  const active=index=>until(i=>window.Module?.HEAPU8[6357542]===i,index,
    'Native preset did not become active: '+index);
  const savedState=()=>JSON.parse(execFileSync('python3',['-c',`
import json, sqlite3, sys
with sqlite3.connect('file:'+sys.argv[1]+'?mode=ro',uri=True) as db:
    row=db.execute('SELECT active,saved FROM cf_preview_talent_presets WHERE slot=1').fetchone()
    print(json.dumps([row[0],list(row[1])] if row else None))
`,db],{encoding:'utf8'}));
  const verifySaved=(index,ids)=>{
    const mask=Array(14).fill(0);
    for (const id of ids) mask[id>>3]|=1<<(id&7);
    const state=savedState();
    assert.equal(state?.[0],index,'Active index never reached the exclusive owner save');
    assert.ok(state[1][0]&1,'Native preset #1 was not persisted');
    assert.deepEqual(state[1].slice(1,15),mask);
  };

  await page.goto(url);
  const first=await until(()=>labels['Play as guest']?'Play as guest':labels.OK?'OK':false,null,'Missing guest dialog');
  if(first==='Play as guest') await tap(first);
  await painted('OK');
  const field=page.locator('input.textInput[maxlength="13"]');
  await field.tap();
  await field.fill('Preset_Proof');
  await tap('OK');
  await ready('Lvl 1');
  await equipmentPage(0);
  await stop();
  execFileSync('python3',['tools/candidate/set_owner_test_level.py','--nickname','Preset_Proof','--apply',db]);
  const grant=JSON.parse(execFileSync('python3',[
    'tools/candidate/grant_owner_talents_gallery.py','--nickname','Preset_Proof','--apply',db,
  ],{encoding:'utf8'}));
  assert.equal(grant.budget,993);
  const rows=await readFile(new URL('../../reference/2026-12-04/exports/talents.jsonl',import.meta.url),'utf8');
  const all=rows.trim().split(String.fromCharCode(10)).map(line=>JSON.parse(line).id).filter(id=>id>0);
  assert.equal(all.length,96);

  await resume();
  await verify(0,all);
  await active(0);
  // Saving the current equipment with the real O shortcut emits a Settings
  // row with one extra byte after zoom on this pinned build. It used to
  // poison the reliable queue and prevent later talent updates taking effect.
  await page.touchscreen.tap(29,640);
  await wait(550);
  await page.keyboard.press('o',{delay:100});
  await wait(750);
  await page.touchscreen.tap(29,640);
  await painted('Talents');
  await wait(450);
  // The native button switches to a new allocation and remembers the edited
  // old allocation. No HTML override or test writes to the browser heap.
  await slot(1);
  await active(1);
  await verify(993,[]);
  await stored(0,all);
  await wait(1200); // allow the native remote-settings flush after its actor acknowledgement
  await stop();
  verifySaved(1,all);

  await resume();
  await active(1);
  await verify(993,[]);
  // Full owner slot uses 993 TP. f2282 must not replace it with an empty
  // mask using the unmodified Lv200 allowance (399 TP).
  await stored(0,all);
  await slot(0);
  await active(0);
  await verify(0,all);

  // A=five Basics/full tree, B=empty equipment/empty tree. Verify both
  // linked switches without clicking talents, then reconnect with B active.
  const gear=(filled,note)=>until(filled=>{
    const heap=Module.HEAPU8,d=new DataView(heap.buffer),p=k=>d.getUint32(k,true);
    const actor=p(p(p(4575808))+96),flower=actor && p(actor+76);
    return flower && [...Array(20).keys()].every(i=>heap[flower+24+i*2] === (filled && i<5 ? 1 : 0));
  },filled,note,6500);
  const load=async num=>{
    await page.keyboard.down('l');await wait(300);
    await page.keyboard.press(num,{delay:110});await wait(180);
    await page.keyboard.up('l');await wait(800);
  };
  const closeTree=async()=>{await page.touchscreen.tap(29,640);await wait(650);};
  const openTree=async()=>{await page.touchscreen.tap(29,640);await painted('Talents');await wait(450);};
  const saveGear=async()=>{await page.keyboard.press('o',{delay:110});await wait(850);};
  await gear(true,'Initial gear did not restore');
  await closeTree();await saveGear();
  await load('2');await gear(false,'Native L+2 did not apply the empty gear preset');
  await openTree();await slot(1);await active(1);await verify(993,[]);
  await closeTree();await saveGear();
  const verifyPair=async(index,worn)=>{
    await load(String(index+1));await gear(worn,'Native gear for paired slot '+index);
    await active(index);await equipmentPage(index);await openTree();await verify(worn?0:993,worn?all:[]);
    await closeTree();
  };
  await verifyPair(0,true);await verifyPair(1,false);
  await stop();
  assert.equal(execFileSync('python3',['-c',`
import sqlite3,sys
with sqlite3.connect('file:'+sys.argv[1]+'?mode=ro',uri=True) as db:
    print(db.execute('SELECT active FROM cf_preview_equipment_presets WHERE slot=1').fetchone()[0])
`,db],{encoding:'utf8'}).trim(),'1','Wrong durable active page');
  await resume(false);await ready('Lvl 200',false);await active(1);await equipmentPage(1);
  await verifyPair(0,true);await verifyPair(1,false);
  assert.deepEqual(errors,[]);
});
