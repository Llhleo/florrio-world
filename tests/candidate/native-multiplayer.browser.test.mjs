import assert from 'node:assert/strict';
import { mkdtemp,mkdir,readdir,readFile,rm } from 'node:fs/promises';
import { execFileSync } from 'node:child_process';
import { randomBytes } from 'node:crypto';
import http from 'node:http';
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
for (const [host,publicAccess] of [['localhost',false],['127.0.0.1',true],['m28.localhost',true]])
  test((publicAccess?'Public '+host:'Invited')+
    ': two isolated native clients meet and chat without replacing either save', {
  skip:!assets||!binary||!executablePath, timeout:150000,
}, async t=>{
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
  let gateway,edge;
  const start=async()=>{
    gateway=await startCandidateLocalGateway({assets,binary,saveDirectory,guestDirectory,betaOrigin:url,publicAccess,privateHttpsStartup:publicAccess});
    assert.equal((await (await fetch(gateway.url+'/healthz')).json()).singleGuest,false);
    edge=await createPrivateBetaEdge({origin:url,gateway:gateway.url,code:publicAccess?undefined:code,port,tls,multiplayer:true,publicAccess});
  };
  const stop=async()=>{ await edge?.close(); await gateway?.close(); };
  t.after(stop);
  await start();
  const browser=await chromium.launch({ executablePath,args:['--no-proxy-server','--disable-quic',
    '--host-resolver-rules=MAP m28.localhost 127.0.0.1, MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1'] });
  t.after(()=>browser.close());
  async function client(name) {
    const context=await browser.newContext({serviceWorkers:'block',locale:'en-US',ignoreHTTPSErrors:true,viewport:{width:1280,height:720},hasTouch:true,isMobile:true,deviceScaleFactor:1});
    await context.route('**/*',r=>new URL(r.request().url()).origin===url?r.continue():r.abort());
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
          const t=ptr(entity+68), handle=ptr(entity+28);
          return t && ptr(entity+76) && handle ? {handle, x:d.getFloat32(t+40,true),y:d.getFloat32(t+36,true)} : null;
        };
        const peers=[];
        for (let i=16;i<125;i++) {
          const item=read(chunk+i*408);
          if (item && (item.handle&32767)===i) peers.push(item);
        }
        return [read(own),...peers].filter(Boolean);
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
    const errors=[];
    page.on('pageerror',error=>errors.push(error.message));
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
      await page.touchscreen.tap(x,y);
    };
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
      await visible('Ready');
      await page.waitForTimeout(700);
      for (let i=0;i<3;i++) {
        if (await page.evaluate(()=>labels['Lvl 1'])) break;
        if (await page.evaluate(()=>labels.Ready && performance.now()-labels.Ready.at<350)) await click('Ready');
        await page.waitForTimeout(500);
      }
      await visible('Lvl 1');
      assert.deepEqual(errors,[]);
    }
    await enter(true);
    return {page,visible,click,enter,errors,until};
  }
  const a=await client('Multi_A'), b=await client('Multi_B');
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
  async function send(from,to,text) {
    const input=from.page.locator('#textInputContainer input:visible');
    await input.click();
    await input.fill(text);
    await input.press('Enter');
    await to.until(t=>Object.keys(labels).some(k=>k.includes(t)),text,'Native chat missing',8000);
  }
  await send(a,b,'hello from alpha');
  await send(b,a,'你好，来自乙');
  assert.equal((await readdir(guestDirectory)).length,publicAccess?2:1);
  await Promise.all([a.page.goto('about:blank'),b.page.goto('about:blank')]);
  await stop();
  await start();
  await Promise.all([a.enter(false),b.enter(false)]);
  const resumed=await Promise.all([identity(a),identity(b)]);
  assert.ok(ids.every((id,i)=>id===resumed[i]),'Browser identity changed after restart');
  await near(a,await own(b));
  await near(b,await own(a));
  await send(a,b,'both saves recovered');
  assert.equal((await readdir(guestDirectory)).length,publicAccess?2:1);
  assert.deepEqual([...a.errors,...b.errors],[]);
});
