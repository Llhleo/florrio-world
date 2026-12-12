import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';

const inputs={assets:process.env.WORLD_CANDIDATE_ASSETS,binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY};
const enabled=Boolean(inputs.assets && inputs.binary);

// Disposable single owner, private loopback process and synthetic touch input.
// The real cf6185d2 client receives every state change through the gateway.
test('native talent actions and named-owner talents/Gallery apply, persist and reset', {
  skip:!enabled,timeout:150000,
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
  const touch=await context.newCDPSession(page);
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
  const hold=async(x,y)=>{
    await touch.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[{x,y}]});
    await wait(950);
    await touch.send('Input.dispatchTouchEvent',{type:'touchEnd',touchPoints:[]});
    await wait(500);
  };
  // Current native full Settings sync docks this menu at the lower left.
  // Derive all controls from the painted title instead of using full-screen
  // coordinates from the earlier preview (which close today's panel).
  const talentControl=async(dx,dy,press=hold)=>{
    await painted('Talents');
    const title=await page.evaluate(()=>labels.Talents);
    await press(Math.round(title.x+dx),Math.round(title.y+dy));
  };
  const rotationOne=()=>talentControl(0,256);
  const healthOne=()=>talentControl(91,353);
  const healthTwo=()=>talentControl(57,270);
  const closeTalents=()=>talentControl(209,0,(x,y)=>page.touchscreen.tap(x,y));
  const ready=async level=>{
    await painted('Ready');
    await wait(700); // native title transitions before enabling its hit box
    for (let attempt=0;attempt<3;++attempt) {
      if (await page.evaluate(l=>!!labels[l],level)) break;
      const waiting=await page.evaluate(()=>labels.Ready && performance.now()-labels.Ready.at<350);
      if (waiting) await tap('Ready');
      await wait(500);
    }
    await painted(level);
    await painted('Basic');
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
  const saved=()=>JSON.parse(execFileSync('python3',['-c',`
import json, sqlite3, struct, sys
db=sqlite3.connect('file:'+sys.argv[1]+'?mode=ro',uri=True)
assert db.execute('pragma integrity_check').fetchone()==('ok',)
actor=db.execute('SELECT actor FROM cf_preview_guest WHERE slot=1').fetchone()[0]
i=actor.index(0,actor.index(0,1)+1)+1
assert actor[i+48:i+50]==bytes([200,1])
print(json.dumps([struct.unpack_from('<d',actor,i+24)[0],list(actor[i+51:i+51+actor[i+50]])]))
`,db],{encoding:'utf8'}));

  await page.goto(url);
  const first=await until(()=>labels['Play as guest']?'Play as guest':labels.OK?'OK':false,null,'Missing guest dialog');
  if (first==='Play as guest') await tap(first);
  await painted('OK');
  const field=page.locator('input.textInput[maxlength="13"]');
  await field.tap();
  await field.fill('Talent_11');
  await tap('OK');
  await ready('Lvl 1');
  await stop();
  execFileSync('python3',['tools/candidate/set_owner_test_level.py','--nickname','Talent_11','--apply',db]);
  assert.deepEqual(saved(),[11634,[]]);
  await resume();
  await verify(399,[]);
  const costs=await page.evaluate(()=>{
    const d=new DataView(window.Module.HEAPU8.buffer);
    return Array.from({length:112},(_,id)=>d.getUint32(5700176+56*id,true));
  });
  // f921 looks up a four-byte cost per node. Verify every occupied and
  // every removed ID against the source of the server's talent table.
  const expectedCosts=Array(112).fill(0);
  const rows=await readFile(new URL('../../reference/2026-12-04/exports/talents.jsonl',import.meta.url),'utf8');
  for (const line of rows.trim().split('\n')) {
    const {id,cost}=JSON.parse(line);
    expectedCosts[id]=cost;
  }
  assert.deepEqual(costs,expectedCosts);
  await rotationOne(); // Rotation I
  await verify(398,[52]);
  await healthTwo(); // Health II, client buys I before II
  await verify(391,[12,13,52]);
  await stop();
  assert.deepEqual(saved(),[19661,[12,13,52]]);
  await resume();
  await verify(391,[12,13,52]);
  await healthOne(); // refund parent and its dependent
  await verify(398,[52]);
  await tap('Reset');
  await verify(399,[]);
  await stop();
  assert.deepEqual(saved(),[11634,[]]);
  const kills=JSON.parse(execFileSync('python3',['-c',`
import json, sqlite3, struct, sys
with sqlite3.connect('file:'+sys.argv[1]+'?mode=ro',uri=True) as c:
    row=c.execute('SELECT counts FROM cf_preview_progress WHERE slot=1').fetchone()
    print(json.dumps(list(struct.unpack('<1880I',row[0])[1200:]) if row else [0]*680))
`,db],{encoding:'utf8'}));
  // Apply the same atomic operation as production, but only to this
  // stopped, disposable single-owner save. No browser/protocol shortcut.
  const grant=JSON.parse(execFileSync('python3',[
    'tools/candidate/grant_owner_talents_gallery.py','--nickname','Talent_11','--apply',db,
  ],{encoding:'utf8'}));
  const all=costs.flatMap((cost,id)=>cost ? [id] : []);
  assert.equal(grant.talents,96);
  assert.equal(grant.budget,993);
  assert.deepEqual(saved(),[11634,all]); // actor mutator did not touch unrelated stats
  await resume(false);
  const gallery=await page.evaluate(()=>{
    const h=window.Module.HEAPU8;
    const v=new DataView(h.buffer);
    const actual=Array.from(h.slice(5138888,5138973));
    const expected=Array.from({length:85},(_,id)=>{
      const p=5280080+1384*id,lowest=h[p+154];
      return id && h[p+155] && !h[p+169] && lowest<8 ? (255<<lowest)&255 : 0;
    });
    return {actual,expected,claimedKills:Array.from({length:680},(_,i)=>
      Number(v.getBigUint64(5138976+8*i,true))),
      achievementProgress:Array.from(h.slice(5145848,5145990))};
  });
  assert.deepEqual(gallery.actual,gallery.expected);
  assert.equal(gallery.actual.filter(Boolean).length,72);
  assert.equal(gallery.actual.reduce((n,mask)=>n+mask.toString(2).replace(/0/g,'').length,0),569);
  assert.deepEqual(gallery.claimedKills,kills);
  assert.ok(gallery.achievementProgress.every(n=>n===0));
  await enterTalents();
  await verify(0,all);
  await closeTalents();
  await wait(400);
  await page.touchscreen.tap(137,23); // native Mob Gallery toolbar
  await painted('Mob Gallery');
  await stop();
  assert.deepEqual(saved(),[123319,all]);
  await resume();
  await verify(0,all);
  const remaining=all.filter(id=>id<52 || id>56);
  await rotationOne(); // remove Rotation I and its four dependants
  await verify(15,remaining);
  await rotationOne(); // still over 399 spent: proves the server granted the budget too
  await verify(14,[...remaining,52]);
  await tap('Reset');
  await verify(993,[]);
  await stop();
  assert.deepEqual(saved(),[11634,[]]);
  await resume();
  await verify(993,[]);
  await rotationOne();
  await verify(992,[52]);
  await stop();
  assert.deepEqual(saved(),[11634,[52]]);
  assert.deepEqual(errors,[]);
});
