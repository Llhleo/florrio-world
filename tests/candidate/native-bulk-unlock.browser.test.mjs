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
test('native bulk unlock promotes only the selected new-server player on reconnect', {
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
  const url='https://localhost:'+port;
  const key=join(data,'key'), cert=join(data,'cert');
  execFileSync('openssl',['req','-x509','-newkey','rsa:2048','-nodes','-days','1',
    '-subj','/CN=localhost','-addext','subjectAltName=DNS:localhost','-keyout',key,'-out',cert],{stdio:'ignore'});
  const tls={key:await readFile(key),cert:await readFile(cert)}, code=randomBytes(24).toString('base64url');
  const adminToken=randomBytes(32).toString('hex');
  let gateway,edge;
  const start=async()=>{
    gateway=await startCandidateLocalGateway({assets,binary,saveDirectory,guestDirectory,betaOrigin:url,adminToken});
    assert.equal((await (await fetch(gateway.url+'/healthz')).json()).singleGuest,false);
    edge=await createPrivateBetaEdge({origin:url,gateway:gateway.url,code,port,tls,multiplayer:true});
  };
  const stop=async()=>{ await edge?.close(); await gateway?.close(); };
  t.after(stop);
  await start();
  const browser=await chromium.launch({ executablePath,args:['--no-proxy-server','--disable-quic',
    '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1'] });
  t.after(()=>browser.close());
  async function client(name) {
    const context=await browser.newContext({serviceWorkers:'block',locale:'en-US',ignoreHTTPSErrors:true,viewport:{width:1280,height:720},hasTouch:true,isMobile:true,deviceScaleFactor:1});
    await context.route('**/*',r=>new URL(r.request().url()).origin===url?r.continue():r.abort());
    await context.addInitScript(()=>{
      if (location.protocol==='http:' || location.protocol==='https:') localStorage.setItem('florrio_tutorial','complete');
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
    async function enter(first,level=1) {
      await page.goto(url);
      const form=page.getByLabel('试玩访问码');
      await form.fill(code);
      const entered=page.waitForResponse(r=>r.url().endsWith('/beta/login'),{timeout:9000});
      await page.getByRole('button',{name:'进入新版'}).click();
      assert.equal((await entered).status(),303);
      const start=await until(()=>['Play as guest','Skip','Ready'].find(k=>labels[k] &&
        performance.now()-labels[k].at<600),null,'Start');
      if (start==='Play as guest') await click('Play as guest');
      if (start==='Skip') await click('Skip');
      if (first) {
        await visible('OK');
        const nick=page.locator('input.textInput[maxlength="13"]');
        await nick.click();
        await nick.fill(name);
        await click('OK');
      }
      const ready=await until(()=>['Ready','Skip'].find(k=>labels[k] && performance.now()-labels[k].at<450),
        null,'Ready or Skip',26000);
      if (ready==='Skip') await click('Skip');
      await visible('Ready');
      await page.waitForTimeout(700);
      for (let i=0;i<3;i++) {
        if (await page.evaluate(level=>labels['Lvl '+level],level)) break;
        if (await page.evaluate(()=>labels.Ready && performance.now()-labels.Ready.at<350)) await click('Ready');
        await page.waitForTimeout(500);
      }
      await visible('Lvl '+level);
      assert.deepEqual(errors,[]);
    }
    await enter(true);
    return {page,visible,click,enter,errors,until};
  }
  const a=await client('Multi_A'), b=await client('Multi_B');
  const endpoint='/internal/admin/players', auth={Authorization:'Bearer '+adminToken};
  const view=async ()=>(await (await fetch(gateway.url+endpoint,{headers:auth})).json()).players;
  assert.equal((await fetch(gateway.url+endpoint)).status,403);
  const players=await view();
  const alpha=players.find(p=>p.name==='Multi_A'), beta=players.find(p=>p.name==='Multi_B');
  assert.equal(alpha.level,1);
  assert.equal(beta.level,1);
  for (const p of players) assert.ok(!JSON.stringify(p).includes('cf6-'));
  const queue=async (ids,fill='0')=>fetch(gateway.url+endpoint+'/unlock',{method:'POST',
    headers:{...auth,'X-Florr-Player-IDs':ids.join(','),'X-Florr-Fill-Talents':fill}});
  assert.equal((await queue([alpha.id,alpha.id])).status,400);
  const listed=await queue([alpha.id,'preview-'+'a'.repeat(24)]);
  assert.deepEqual((await listed.json()).results.map(r=>r.state),['queued','notFound']);
  assert.equal((await view()).find(p=>p.id===alpha.id).state,'queued');
  await a.visible('Lvl 1'); // No kick or in-progress change.
  await b.visible('Lvl 1');
  await Promise.all([a.page.goto('about:blank'),b.page.goto('about:blank')]);
  await stop();
  await start();
  await Promise.all([a.enter(false,200),b.enter(false)]);
  await a.until(()=>new DataView(Module.HEAPU8.buffer).getUint32(5134072+1190*4,true)>=20,null,'Fossil not granted',5500);
  assert.equal(await b.page.evaluate(()=>new DataView(Module.HEAPU8.buffer).getUint32(5134072+1190*4,true)),0);
  const after=await view();
  assert.equal(after.find(p=>p.id===alpha.id).state,'unlocked');
  assert.equal(after.find(p=>p.id===beta.id).state,'ready');
  assert.equal((await readdir(guestDirectory)).length,1);

});
