import assert from 'node:assert/strict';
import { mkdtemp,mkdir,readdir,readFile,rm } from 'node:fs/promises';
import { execFileSync } from 'node:child_process';
import { randomBytes } from 'node:crypto';
import http from 'node:http';
import https from 'node:https';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { createPrivateBetaEdge } from '../../tools/candidate/private-beta.mjs';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';

const assets=process.env.WORLD_CANDIDATE_ASSETS, binary=process.env.WORLD_CANDIDATE_GATEWAY_BINARY;
const executablePath=process.env.WORLD_BROWSER;
// The test hostname stays on the reserved .localhost loopback domain. The
// native startup compatibility is required for both IP and domain names.
const activePair=process.env.WORLD_CANDIDATE_ACTIVE_PAIR==='1';
const scenarios=activePair
  ? [['m28.localhost',true]]
  : [['localhost',false],['127.0.0.1',true],['m28.localhost',true]];
if(!activePair && process.env.WORLD_CANDIDATE_CAPACITY==='1') scenarios.push(['m28.localhost',true,true]);
for (const [host,publicAccess,exerciseCapacity] of scenarios)
  test((publicAccess?'Public '+host:'Invited')+
    (activePair?': active pair moves and chats before and after a real gateway restart':
      exerciseCapacity?': nine native players coexist through admission pause and reconnect':
      ': two isolated native clients meet and chat without replacing either save'), {
  skip:!assets||!binary||!executablePath, timeout:195000,
}, async t=>{
  // The custom localhost hostname also covers the real native map picker.
  const exerciseMapIsolation=host==='m28.localhost'&&!exerciseCapacity&&!activePair;
  const desktop=exerciseMapIsolation||exerciseCapacity||activePair;
  const data=await mkdtemp(join(tmpdir(),'cf-multi-'));
  const saveDirectory=join(data,'owner'), guestDirectory=join(data,'guests');
  await mkdir(saveDirectory,{mode:0o700});
  await mkdir(guestDirectory,{mode:0o700});
  t.after(()=>rm(data,{recursive:true,force:true}));
  const reserve=http.createServer();
  await new Promise(resolve=>reserve.listen(0,'127.0.0.1',resolve));
  const port=reserve.address().port;
  await new Promise(resolve=>reserve.close(resolve));
  const url='https://'+host+':'+port;
  const key=join(data,'key'), cert=join(data,'cert');
  execFileSync('openssl',['req','-x509','-newkey','rsa:2048','-nodes','-days','1',
    '-subj','/CN=localhost','-addext','subjectAltName=DNS:localhost','-keyout',key,'-out',cert],{stdio:'ignore'});
  const tls={key:await readFile(key),cert:await readFile(cert)}, code=randomBytes(24).toString('base64url');
  const adminToken=exerciseCapacity?randomBytes(32).toString('hex'):undefined;
  let gateway,edge;
  const start=async()=>{
    gateway=await startCandidateLocalGateway({assets,binary,saveDirectory,guestDirectory,betaOrigin:url,publicAccess,
      privateHttpsStartup:publicAccess,adminToken,startupTimeoutMs:30000});
    assert.equal((await (await fetch(gateway.url+'/healthz')).json()).singleGuest,false);
    edge=await createPrivateBetaEdge({origin:url,gateway:gateway.url,code:publicAccess?undefined:code,port,tls,multiplayer:true,publicAccess});
  };
  const stop=async()=>{ await edge?.close(); await gateway?.close(); };
  t.after(stop);
  await start();
  const browser=await chromium.launch({ executablePath,args:['--no-proxy-server','--disable-quic',
    '--host-resolver-rules=MAP m28.localhost 127.0.0.1, MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1'] });
  t.after(()=>browser.close());
  async function client(name,extra=false) {
    const context=await browser.newContext({serviceWorkers:'block',locale:'en-US',ignoreHTTPSErrors:true,viewport:extra?{width:840,height:500}:{width:1280,height:720},hasTouch:!desktop,isMobile:!desktop,deviceScaleFactor:1});
    await context.route('**/*',r=>new URL(r.request().url()).origin===url?r.continue():r.abort());
    const socketOrigin=url.replace(/^https/,'wss');
    await context.routeWebSocket('**/*',route=>{
      if(new URL(route.url()).origin===socketOrigin) route.connectToServer(); else route.close();
    });
    await context.addInitScript(()=>{
      if (location.protocol==='http:' || location.protocol==='https:') localStorage.setItem('florrio_tutorial','complete');
      window.readFlowers=()=>{
        const h=window.Module?.HEAPU8;
        if(!h||h[4574880]!==1) return [];
        const d=new DataView(h.buffer), ptr=p=>p>0 && p+4<=h.length ? d.getUint32(p,true):0;
        const view=ptr(4575800)?ptr(ptr(4575808)):0;
        const own=ptr(view+96), chunk=ptr(4574888+1512);
        if (!own || !chunk) return [];
        const read=entity=>{
          const t=ptr(entity+68),handle=ptr(entity+28),hp=ptr(entity+84);
          return t&&ptr(entity+76)&&handle?{handle,x:d.getFloat32(t+40,true),y:d.getFloat32(t+36,true),
            health:hp?h[hp+12]:0}:null;
        };
        const peers=[];
        for (let i=16;i<125;i++) {
          const item=read(chunk+i*408);
          if (item && (item.handle&32767)===i) peers.push(item);
        }
        return [read(own),...peers].filter(Boolean);
      };
      // Read only the stock client's loaded region; don't change its memory
      // or inject any player, chat, movement or world messages.
      window.readMapKind=()=>{
        const h=window.Module?.HEAPU8;
        if(!h||h[4574880]!==1)return null;
        const d=new DataView(h.buffer), p=x=>d.getUint32(x,true);
        const region=p(4575472)&&p(p(4575480));
        return region?d.getUint16(region+28,true):null;
      };
      const labels=window.labels=Object.create(null);
      const buffers=new WeakMap();
      const record=(c,label,p)=>{
        if (c?.id==='canvas') {
          const rect=c.getBoundingClientRect();
          const x=rect.x+p.x*rect.width/c.width,y=rect.y+p.y*rect.height/c.height;
          if (x>=0 && y>=0 && x<innerWidth && y<innerHeight) labels[label]={x,y,at:performance.now()};
        } else if (c) {
          const map=buffers.get(c)||new Map(); map.set(label,p); buffers.set(c,map);
        }
      };
      const native=CanvasRenderingContext2D.prototype.fillText;
      CanvasRenderingContext2D.prototype.fillText=function(s,x,y,...rest) {
        const m=this.measureText(s);
        record(this.canvas,s,new DOMPoint(x+(m.actualBoundingBoxRight-m.actualBoundingBoxLeft)/2,
          y+(m.actualBoundingBoxDescent-m.actualBoundingBoxAscent)/2)
          .matrixTransform(this.getTransform()));
        return native.call(this,s,x,y,...rest);
      };
      const blit=CanvasRenderingContext2D.prototype.drawImage;
      CanvasRenderingContext2D.prototype.drawImage=function(source,...args) {
        const map=buffers.get(source);
        if(map && this.globalAlpha>0.05) {
          const [sx,sy,sw,sh,dx,dy,dw,dh]=args.length===8?args:
            [0,0,source.width,source.height,args[0],args[1],args[2]??source.width,args[3]??source.height];
          for(const [s,p] of map) if (sw>0 && sh>0 && p.x>=sx && p.x<sx+sw && p.y>=sy && p.y<sy+sh)
            record(this.canvas,s,new DOMPoint(dx+(p.x-sx)*dw/sw,dy+(p.y-sy)*dh/sh).matrixTransform(this.getTransform()));
        }
        return blit.call(this,source,...args);
      };
    });
    const page=await context.newPage();
    const errors=[];let gameSockets=0;
    page.on('pageerror',error=>errors.push(error.message));
    page.on('websocket',ws=>{
      if(new URL(ws.url()).pathname==='/world/socket/world-map-0') ++gameSockets;
    });
    const until=async (fn,arg,label,timeout=22000)=>{
      const end=Date.now()+timeout;
      do {
        const result=await page.evaluate(fn,arg);
        if (result) return result;
        await page.waitForTimeout(65);
      } while(Date.now()<end);
      throw new Error(label+': '+await page.evaluate(()=>Object.keys(labels).filter(k=>performance.now()-labels[k].at<600).slice(-25).join(',')));
    };
    const visible=label=>until(key=>labels[key] && performance.now()-labels[key].at<600 && labels[key],label,label);
    const click=async label=>{
      await visible(label);
      await page.waitForTimeout(400);
      const {x,y}=await visible(label);
      if (desktop) {
        await page.mouse.move(x,y);
        await page.waitForTimeout(85);
        await page.mouse.click(x,y,{delay:60});
      } else await page.touchscreen.tap(x,y);
    };
    const attached=()=>page.evaluate(()=>Boolean(readFlowers()[0]?.handle));
    async function ready() {
      await visible('Ready');
      await page.waitForTimeout(700);
      for(let i=0;i<3 && !await attached();++i) {
        if(await page.evaluate(()=>labels.Ready && performance.now()-labels.Ready.at<600)) await click('Ready');
        await page.waitForTimeout(500);
      }
      await until(()=>Boolean(readFlowers()[0]?.handle),null,'Native Ready did not produce a followed player');
      if (activePair) {
        // Wait for the stock client to consume the Ready click before moving
        // its real steering cursor back to neutral.
        const {width,height}=page.viewportSize();
        await page.mouse.move(width/2,height/2);
      }
      await visible('Lvl 1');
    }
    const world=kind=>until(k=>readMapKind()===k&&readFlowers()[0],kind,'No living flower in map '+kind);
    async function abandon() {
      // Original toolbar on the desktop viewport, as exercised independently
      // by native-voluntary-quit.browser.test.mjs.
      await page.mouse.move(177,23);
      await visible('Abandon game');
      await page.mouse.click(177,23,{delay:65});
      await until(()=>readMapKind()===1&&!readFlowers()[0]&&
        labels.Ready&&performance.now()-labels.Ready.at<600,null,'Missing Garden lobby after Abandon');
    }
    async function enter(first) {
      await page.goto(url);
      const form=page.getByLabel('试玩访问码');
      if (publicAccess) {
        assert.equal(await form.count(),0);
        assert.equal(await page.locator('#canvas').count(),1);
        assert.equal((await context.cookies()).some(c=>c.name==='__Host-florr-beta'),false);
      } else {
        await form.fill(code);
        const entered=page.waitForResponse(r=>r.url().endsWith('/beta/login'),{timeout:9000});
        await page.getByRole('button',{name:'进入新版'}).click();
        assert.equal((await entered).status(),303);
      }
      const start=await until(()=>['Play as guest','Ready'].find(k=>labels[k] &&
        performance.now()-labels[k].at<600),null,'Start');
      if (start==='Play as guest') await click('Play as guest');
      if (first) {
        await visible('OK');
        const nick=page.locator('input.textInput[maxlength="13"]');
        await nick.click();
        await nick.fill(name);
        await click('OK');
      }
      await ready();
      assert.deepEqual(errors,[]);
    }
    await enter(true);
    return {page,context,name,visible,click,enter,ready,world,abandon,errors,until,connections:()=>gameSockets};
  }
  const [a,b]=activePair
    ? await Promise.all([client('Multi_A'),client('Multi_B')])
    : [await client('Multi_A'),await client('Multi_B')];
  if (activePair) {
    assert.ok((await a.world(1)).health>0 && (await b.world(1)).health>0,
      'both native Ready actions must create living flowers');
  }
  const identity=player=>player.page.evaluate(async()=>{
    const token=localStorage.getItem('cp6_player_id');
    if (!/^cf6-[0-9a-f]{64}$/.test(token)) return null;
    const digest=await crypto.subtle.digest('SHA-256',new TextEncoder().encode(token));
    return Array.from(new Uint8Array(digest),v=>v.toString(16).padStart(2,'0')).join('');
  });
  const ids=await Promise.all([identity(a),identity(b)]);
  assert.ok(ids.every(Boolean) && ids[0]!==ids[1],'Expected distinct guest identities');
  if (publicAccess) {
    const saves=await readdir(guestDirectory);
    assert.ok(ids.every(id=>saves.includes(id)),'An anonymous login cannot occupy the owner save');
  }
  const near=(me,other)=>me.until(({x,y})=>readFlowers().slice(1).find(p=>Math.hypot(p.x-x,p.y-y)<30),
    other,'Other player did not reach native entity table',7000);
  const own=player=>player.until(()=>readFlowers()[0],null,'Missing local flower');
  const aPos=await own(a), bPos=await own(b);
  t.diagnostic(JSON.stringify({aPos,bPos}));
  const aByB=await near(b,aPos);
  await near(a,bPos);
  await a.page.mouse.move(970,450);
  await a.page.keyboard.down('d');
  await a.until(o=>{const p=readFlowers()[0];return p && Math.hypot(p.x-o.x,p.y-o.y)>35 && p;},
    aPos,'Authoritative A motion',5500);
  await b.until(({o,id})=>readFlowers().slice(1).find(p=>p.handle===id && Math.hypot(p.x-o.x,p.y-o.y)>25),
    {o:aPos,id:aByB.handle},'Remote player motion',5500);
  await a.page.keyboard.up('d');
  await a.page.mouse.move(640,360);
  const observed=(page,expected)=>page.until(text=>Object.keys(labels).find(k=>k.includes(text)&&
    performance.now()-labels[k].at<750),expected,'Native chat missing: '+expected,8000);
  const lastPost=new Map();
  async function post(from,text) {
    // The native server enforces a 900 ms per-sender cooldown. Pacing every
    // input prevents host speed from accidentally making this a burst test.
    const due=(lastPost.get(from)??0)+1000;
    if(due>Date.now()) await new Promise(resolve=>setTimeout(resolve,due-Date.now()));
    const input=from.page.locator('#textInputContainer input:visible');
    await input.click();
    await input.fill(text);
    await input.press('Enter');
    lastPost.set(from,Date.now());
  }
  async function send(from,to,text,echo=text) {
    await post(from,text);
    return observed(to,echo);
  }
  await send(a,b,'hello from alpha');
  await send(b,a,'你好，来自乙');
  if(exerciseCapacity) {
    // This is nine actual browser-supplied account profiles and Ready
    // actions, not nine upgrades or a network-capacity/load estimate.
    const clients=[a,b];
    for (const group of [[3,4,5],[6,7,8,9]]) {
      clients.push(...await Promise.all(group.map(i=>client('CapSeat_'+i,true))));
    }
    const born=await Promise.all(clients.map(async c=>{
      await c.visible(c.name);
      const own=await c.world(1);
      assert.ok(own.health>0&&Number.isFinite(own.x)&&Number.isFinite(own.y));
      return own;
    }));
    const proof=await Promise.all(clients.map(identity));
    const guestDirectories=await readdir(guestDirectory);
    assert.equal(new Set(proof).size,9);
    assert.ok(proof.every(x=>x&&guestDirectories.includes(x)));
    assert.equal(guestDirectories.length,9);
    assert.deepEqual(clients.map(c=>c.connections()),Array(9).fill(1));

    const auth={Authorization:'Bearer '+adminToken};
    const admin=async(path,method='GET')=>{
      const response=await fetch(gateway.url+'/internal/admin/'+path,
        {headers:auth,method,signal:AbortSignal.timeout(6000),redirect:'error'});
      assert.equal(response.status,200);
      return response.json();
    };
    const assertNine=async ()=>{
      const {players}=await admin('players');
      assert.deepEqual(players.filter(p=>p.online).map(p=>p.name).sort(),clients.map(c=>c.name).sort());
    };
    await assertNine();

    const returnMoving=async()=>{
      const before=await a.world(1);
      const seen=await near(b,before);
      await a.page.mouse.move(640,360);
      await a.page.keyboard.down('a');
      try {
        await a.until(x=>{const p=readFlowers()[0];return p?.health>0&&p.x<x-24;},before.x,
          'First guest no longer controls the original flower',8500);
        await b.until(({x,id})=>readFlowers().slice(1).some(p=>p.handle===id&&p.health>0&&p.x<x-14),
          {x:before.x,id:seen.handle},'Second guest did not receive real post-admission movement',8500);
      } finally {await a.page.keyboard.up('a');}
      await a.page.mouse.move(640,360);
    };
    const pausedProbe=()=>new Promise((resolve,reject)=>{
      // Deliberately a single read of the local synthetic upgrade status.
      // Use the isolated test certificate; no external origin is involved.
      const request=https.get({host:'127.0.0.1',port,path:'/world/socket/world-map-0',agent:false,
        rejectUnauthorized:false,headers:{Host:new URL(url).host,Origin:url,Connection:'Upgrade',
          Upgrade:'websocket','Sec-WebSocket-Version':'13',
          'Sec-WebSocket-Key':randomBytes(16).toString('base64')}});
      request.once('response',r=>{r.resume();resolve(r.statusCode);});
      request.once('upgrade',(r,socket)=>{socket.destroy();resolve(r.statusCode);});
      request.once('error',reject);
      request.setTimeout(6000,()=>request.destroy(Error('Paused local upgrade did not respond')));
    });
    assert.deepEqual(await admin('admissions/close','POST'),{ok:true,admissionsOpen:false});
    assert.equal(await pausedProbe(),503);
    await returnMoving();
    await send(a,b,'at nine, still nearby');
    await send(b,a,'九人时也能附近聊天');
    await assertNine();
    assert.deepEqual(await admin('admissions/open','POST'),{ok:true,admissionsOpen:true});

    const exiting=clients.at(-1);
    await exiting.page.goto('about:blank');
    const deadline=Date.now()+7000;
    let departed=false;
    do {
      const {players}=await admin('players');
      departed=players.filter(p=>p.online).length===8&&players.some(p=>p.name===exiting.name&&!p.online);
      if(!departed)await new Promise(resolve=>setTimeout(resolve,100));
    }while(!departed&&Date.now()<deadline);
    assert.ok(departed,'Leaving a single guest did not keep the other eight online');
    await exiting.enter(false);
    await exiting.visible(exiting.name);
    const rejoined=await exiting.world(1);
    assert.ok(rejoined.health>0);
    assert.equal(await identity(exiting),proof.at(-1));
    assert.equal(exiting.connections(),2);
    assert.deepEqual(await readdir(guestDirectory),guestDirectories);
    await assertNine();
    await returnMoving();
    await send(a,b,'both original clients survived');
    assert.deepEqual([a.connections(),b.connections()],[1,1]);
    assert.deepEqual((await Promise.all([a.world(1),b.world(1)])).map(p=>p.handle),born.slice(0,2).map(p=>p.handle));
    assert.deepEqual(clients.flatMap(c=>c.errors),[]);
    t.diagnostic(JSON.stringify({maxActiveNative:9,identityCount:9,offlineAfterOneLeft:1,
      pausedNewUpgrade:503,firstPairSockets:[1,1],lastSeatSockets:exiting.connections(),liveMovementAndNearbyChat:true}));
    return;
  }
  if(exerciseMapIsolation) {
    await Promise.all([a.world(1),b.world(1)]);
    assert.match(await send(a,b,'!map m28同图广播','m28同图广播'),/^\[Map\] Multi_A \(#/);
    assert.deepEqual([a.connections(),b.connections()],[1,1]);
    await b.abandon();
    await b.click('Desert');
    await b.until(()=>readMapKind()===2,null,'Native Desert map selection not applied');
    await b.ready();
    await Promise.all([a.world(1),b.world(2)]);
    // Require the sender's native echo for each message. No guessed state,
    // silent textbox submission, or empty feed can satisfy this negative.
    const isolation=[
      [a,b,'A nearby stays Garden',false],[a,b,'A map stays Garden',true],
      [b,a,'B nearby stays Desert',false],[b,a,'B map stays Desert',true],
    ];
    for(const [speaker,,message,all] of isolation) {
      await post(speaker,(all?'!map ':'')+message);
      const line=await observed(speaker,message);
      assert.equal(line.startsWith('[Map] '),all);
    }
    await new Promise(resolve=>setTimeout(resolve,1250));
    for (const [,recipient,message] of isolation) {
      assert.equal(await recipient.page.evaluate(text=>Object.keys(labels).some(k=>k.includes(text)),message),
        false,'Unexpected cross-map delivery: '+message);
    }
    await b.abandon();
    await b.ready();
    const [aBack,bBack]=await Promise.all([a.world(1),b.world(1)]);
    // Returning to Garden deliberately chooses a random safe spawn. Whole-map
    // chat must recover even when the new bodies are outside nearby range.
    assert.match(await send(a,b,'!map m28返图甲','m28返图甲'),/^\[Map\] Multi_A \(#/);
    assert.match(await send(b,a,'!map m28返图乙','m28返图乙'),/^\[Map\] Multi_B \(#/);
    assert.deepEqual([a.connections(),b.connections()],[1,1]);
    t.diagnostic(JSON.stringify({maps:[1,2,1],sockets:[1,1],separateMapChatSent:4,
      separateMapChatLeaks:0,returnedDistance:Math.round(Math.hypot(aBack.x-bBack.x,aBack.y-bBack.y)),
      bidirectionalMapChatRestored:true}));
  }
  assert.equal((await readdir(guestDirectory)).length,publicAccess?2:1);
  await Promise.all([a.page.goto('about:blank'),b.page.goto('about:blank')]);
  await stop();
  await start();
  await Promise.all([a.enter(false),b.enter(false)]);
  const resumed=await Promise.all([identity(a),identity(b)]);
  assert.ok(ids.every((id,i)=>id===resumed[i]),'Browser identity changed after restart');
  if (activePair) {
    const [beforeA,beforeB]=await Promise.all([own(a),own(b)]);
    await Promise.all([a.page.mouse.move(970,370),b.page.mouse.move(970,370)]);
    await Promise.all([[a,beforeA],[b,beforeB]].map(([actor,before])=>
      actor.until(p=>{const at=readFlowers()[0];return at?.health>0 &&
        Math.hypot(at.x-p.x,at.y-p.y)>20;},before,'Restarted native player did not move while alive',6500)));
    await Promise.all([a.page.mouse.move(640,360),b.page.mouse.move(640,360)]);
    // The moving browser views can disagree about the other player's last
    // coordinate. Successful native nearby delivery proves they're in range.
    await Promise.all([send(a,b,'both saves recovered'),send(b,a,'乙也恢复了')]);
    assert.ok((await a.world(1)).health>0 && (await b.world(1)).health>0,
      'both restarted players must still be alive after nearby delivery');
  } else {
    await near(a,await own(b));
    await near(b,await own(a));
    await send(a,b,'both saves recovered');
  }
  assert.equal((await readdir(guestDirectory)).length,publicAccess?2:1);
  assert.deepEqual([...a.errors,...b.errors],[]);
});
