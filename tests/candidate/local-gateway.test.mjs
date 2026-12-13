import assert from 'node:assert/strict';
import http from 'node:http';
import { randomBytes } from 'node:crypto';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { execFileSync } from 'node:child_process';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { createPrivateBetaEdge } from '../../tools/candidate/private-beta.mjs';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';

const inputs = { assets: process.env.WORLD_CANDIDATE_ASSETS, binary: process.env.WORLD_CANDIDATE_GATEWAY_BINARY };
const enabled = Boolean(inputs.assets && inputs.binary);
// Opt in to a real pause (no accelerated timers or synthetic WebSocket input).
const idleProbe=process.env.WORLD_CANDIDATE_IDLE_PROBE==='1';

function attempt(url, fields, { method = 'GET', path = '/', upgrade = false } = {}) {
  return new Promise((resolve, reject) => {
    const headers = { ...fields };
    if (upgrade) Object.assign(headers, {
      Connection: 'Upgrade', Upgrade: 'websocket',
      'Sec-WebSocket-Key': 'dGhlIHNhbXBsZSBub25jZQ==', 'Sec-WebSocket-Version': '13',
    });
    const req = http.request(url, { method, path, headers }, res => {
      res.resume();
      resolve(res.statusCode);
    });
    req.on('upgrade', (res, socket) => { socket.destroy(); resolve(res.statusCode); });
    req.on('error', reject);
    req.setTimeout(3000, () => req.destroy(new Error('Local gateway request timed out')));
    req.end();
  });
}

test('real localhost candidate gateway health, host, routes and Origin restrictions', {
  skip: !enabled, timeout: 20000,
}, async t => {
  const gateway = await startCandidateLocalGateway(inputs);
  t.after(gateway.close);
  const response = await fetch(new URL('/healthz', gateway.url));
  assert.equal(response.status, 200);
  assert.deepEqual(await response.json(), {
    ok: true, build: 'cf6185d2', scope: 'loopback', singleGuest: true, productionReady: false,
  });
  const wsPath = '/world/socket/world-map-0';
  assert.equal(await attempt(gateway.url, { Host: 'example.invalid' }), 403);
  assert.equal(await attempt(gateway.url, { Origin: 'https://example.invalid' }), 403);
  assert.equal(await attempt(gateway.url, {}, { method:'POST', path:'/healthz' }), 405);
  assert.equal(await attempt(gateway.url, {}, { path:'/world/admin' }), 404);
  assert.equal(await attempt(gateway.url, {}, { path:'/candidate-catalog.json' }), 404);
  assert.equal(await attempt(gateway.url, {}, { path:'/internal/admin/admissions' }), 404);
  assert.equal(await attempt(gateway.url, {}, { path:'/client.wasm?extra' }), 404);
  assert.equal(await attempt(gateway.url, {}, { path:wsPath, upgrade:true }), 403);
  assert.equal(await attempt(gateway.url, { Origin: 'https://example.invalid' }, { path:wsPath, upgrade:true }), 403);
  assert.equal(await attempt(gateway.url, { Origin: gateway.url }, { path:wsPath, upgrade:true }), 101);
});

test('candidate admissions control is authenticated, local, and leaves an existing socket alive', {
  skip: !enabled, timeout: 20000,
}, async t => {
  const adminToken = randomBytes(32).toString('hex');
  const gateway = await startCandidateLocalGateway({ ...inputs, adminToken });
  t.after(gateway.close);
  const auth = { Authorization:`Bearer ${adminToken}` };
  const admin = '/internal/admin/admissions';
  const wsPath = '/world/socket/world-map-0';
  assert.equal(await attempt(gateway.url, {}, { path:admin }),403);
  assert.equal(await attempt(gateway.url, { Authorization:'Bearer '+'0'.repeat(64) }, { path:admin }),403);
  assert.equal(await attempt(gateway.url, { ...auth, Origin:gateway.url }, { path:admin }),403);
  assert.equal(await attempt(gateway.url, { ...auth, Host:'127.0.0.1' }, { path:admin }),403);
  assert.equal(await attempt(gateway.url, auth, { path:admin+'/close' }),405);
  const read = async () => {
    const res = await fetch(new URL(admin,gateway.url), { headers:auth });
    assert.equal(res.status,200);
    return (await res.json()).admissionsOpen;
  };
  assert.equal(await read(),true);
  const socket = await new Promise((resolve,reject) => {
    const req=http.get(gateway.url+wsPath,{headers:{
      Origin:gateway.url, Connection:'Upgrade', Upgrade:'websocket',
      'Sec-WebSocket-Key':'dGhlIHNhbXBsZSBub25jZQ==', 'Sec-WebSocket-Version':'13',
    }});
    req.on('upgrade',(_res,s)=>resolve(s));
    req.on('error',reject);
    req.on('response',res=>{res.resume();reject(new Error('Initial admission denied'));});
  });
  t.after(()=>socket.destroy());
  assert.equal(await attempt(gateway.url,auth,{method:'POST',path:admin+'/close'}),200);
  assert.equal(await read(),false);
  assert.equal(socket.destroyed,false);
  socket.destroy();
  await new Promise(r=>setTimeout(r,100));
  assert.equal(await attempt(gateway.url,{Origin:gateway.url},{path:wsPath,upgrade:true}),503);
  assert.equal(await attempt(gateway.url,auth,{method:'POST',path:admin+'/open'}),200);
  assert.equal(await read(),true);
  assert.equal(await attempt(gateway.url,{Origin:gateway.url},{path:wsPath,upgrade:true}),101);
});

async function playAndResume(t, durable, beta=false, betaHost="localhost", privateHttpsStartup=false, exercisePicker=0, preNameBinary) {
  let edge,betaOrigin,code;
  if (beta) {
    const files=await mkdtemp(path.join(tmpdir(),'florr-beta-test-cert-'));
    t.after(()=>rm(files,{recursive:true,force:true}));
    const key=path.join(files,'key'),cert=path.join(files,'cert');
    execFileSync('openssl',['req','-x509','-newkey','rsa:2048','-nodes','-days','1','-subj','/CN=localhost',
      '-addext','subjectAltName=DNS:localhost,IP:127.0.0.1','-keyout',key,'-out',cert],{stdio:'ignore'});
    const slot=http.createServer();
    await new Promise(resolve=>slot.listen(0,'127.0.0.1',resolve));
    const port=slot.address().port;
    await new Promise(resolve=>slot.close(resolve));
    betaOrigin='https://'+betaHost+':'+port;
    code=randomBytes(24).toString('base64url');
    const tls={key:await readFile(key),cert:await readFile(cert)};
    edge={opts:{origin:betaOrigin,code,port,tls}};
  }
  const saveDirectory = durable ? await mkdtemp(path.join(tmpdir(), 'florr-candidate-save-test-')) : undefined;
  let gateway = await startCandidateLocalGateway({ ...inputs, binary:preNameBinary ?? inputs.binary, saveDirectory, betaOrigin, privateHttpsStartup });
  if(beta) {
    edge.instance=await createPrivateBetaEdge({...edge.opts,gateway:gateway.url});
    t.after(()=>edge.instance.close());
  }
  const browserUrl=()=>betaOrigin??gateway.url;
  t.after(async () => {
    await gateway.close();
    if (saveDirectory) await rm(saveDirectory, { recursive: true, force: true });
  });
  const browser = await chromium.launch({ executablePath: process.env.WORLD_BROWSER,
    args: ['--no-proxy-server', '--disable-quic', '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1'] });
  t.after(() => browser.close());
  const context = await browser.newContext({ serviceWorkers:'block', locale:'en-US', ignoreHTTPSErrors:beta, viewport:{ width:1280, height:900 } });
  const rejectedExternal = [];
  await context.route('**/*', route => {
    const url = new URL(route.request().url());
    if (url.origin === browserUrl()) return route.continue();
    rejectedExternal.push('external HTTP');
    return route.abort();
  });
  await context.addInitScript(exercisePicker => {
    const offscreen = new WeakMap();
    window.candidateLabels = {};
    const record = (ctx, label, p) => {
      const canvas = ctx.canvas;
      if (canvas?.id === 'canvas' && p.x >= 0 && p.y >= 0 && p.x < canvas.width && p.y < canvas.height) {
        const rect = canvas.getBoundingClientRect();
        window.candidateLabels[label] = { x:rect.x + p.x * rect.width / canvas.width,
          y:rect.y + p.y * rect.height / canvas.height, at:performance.now() };
      } else if (canvas) {
        const labels = offscreen.get(canvas) || new Map();
        labels.set(label,p);
        offscreen.set(canvas,labels);
      }
    };
    const fill = CanvasRenderingContext2D.prototype.fillText;
    CanvasRenderingContext2D.prototype.fillText = function(text,x,y,...rest) {
      const result = fill.call(this,text,x,y,...rest);
      const label = /^CfGuest[0-9a-f]{6}$/.test(text) ? 'SavedPlayer' : text;
      if (['Play as guest','Ready','Garden','Desert','Ocean','Jungle','Hel','CfGarden','SavedPlayer','Basic','OK','Map_777','Lvl 1','This pretty little flower is called...'].includes(label)) {
        const span = this.measureText(text);
        record(this,label,new DOMPoint(x + (span.actualBoundingBoxRight - span.actualBoundingBoxLeft) / 2,
          y + (span.actualBoundingBoxDescent - span.actualBoundingBoxAscent) / 2).matrixTransform(this.getTransform()));
      }
      return result;
    };
    const blit = CanvasRenderingContext2D.prototype.drawImage;
    CanvasRenderingContext2D.prototype.drawImage = function(source,...args) {
      const result = blit.call(this,source,...args);
      const marks = offscreen.get(source);
      if (marks && source !== this.canvas && this.globalAlpha > 0.05) {
        const [sx,sy,sw,sh,dx,dy,dw,dh] = args.length === 8 ? args :
          [0,0,source.width,source.height,args[0],args[1],args[2] ?? source.width,args[3] ?? source.height];
        for (const [label,p] of marks) if (sw > 0 && sh > 0 && p.x >= sx && p.x < sx+sw && p.y >= sy && p.y < sy+sh)
          record(this,label,new DOMPoint(dx + (p.x-sx)*dw/sw,dy + (p.y-sy)*dh/sh).matrixTransform(this.getTransform()));
      }
      return result;
    };
    // The native HUD is not sufficient on its own: also confirm the
    // authoritative profile count and first equipped descriptor consumed
    // by this unmodified cf6185d2 client. No heap or drawing changes.
    window.candidateStarter = () => {
      const heap=window.Module?.HEAPU8;
      if (!heap) return false;
      const d=new DataView(heap.buffer);
      const ptr=p=>p>0 && p+4<=heap.length ? d.getUint32(p,true) : 0;
      const view=ptr(4575800) ? ptr(ptr(4575808)) : 0;
      const actor=view && ptr(view+96), flower=actor && ptr(actor+76);
      const label=window.candidateLabels.Basic;
      return flower && heap[flower+24]===1 && ptr(5134072+10*4)===5 &&
        ptr(5134072+1190*4)===0 && label && label.y>770 && performance.now()-label.at<500;
    };
    // Read only the source-verified candidate's selected view and own transform.
    window.candidateMap = () => {
      const heap=window.Module?.HEAPU8;
      if (!heap) return null;
      const d=new DataView(heap.buffer), ptr=p=>p>0 ? d.getUint32(p,true) : 0;
      if (ptr(4575472)!==1) return null;
      const region=ptr(ptr(4575480));
      return region ? d.getUint16(region+28,true) : null;
    };
    window.candidatePosition = () => {
      const heap = window.Module?.HEAPU8;
      if (!heap || heap[4574880] !== 1) return null;
      const d = new DataView(heap.buffer);
      const ptr = p => p > 0 && p + 4 <= heap.length ? d.getUint32(p,true) : 0;
      const view = ptr(4575800) ? ptr(ptr(4575808)) : 0;
      const region = ptr(4575472) ? ptr(ptr(4575480)) : 0;
      if (!view || !region || heap[view+12] & 4 || d.getUint16(region+28,true) !== (exercisePicker || 1)) return null;
      const actor = ptr(view+96), transform = actor && ptr(actor+76) && ptr(actor+68);
      if (!transform || transform+44 > heap.length) return null;
      return { x:d.getFloat32(transform+40,true), y:d.getFloat32(transform+36,true) };
    };
  },exercisePicker);
  const page = await context.newPage();
  const failures = [];
  const assetsSeen = new Map();
  page.on('response', response => {
    const url=new URL(response.url());
    if (url.origin===browserUrl() && (url.pathname==='/client.js' || url.pathname==='/client.wasm'))
      assetsSeen.set(url.pathname,response.status());
  });
  page.on('pageerror', error => failures.push(error.message));
  const gameSockets = new Set();
  page.on('websocket', socket => {
    const url = socket.url(), base = browserUrl().replace(/^http/, 'ws');
    if (url === base + '/world/socket/world-map-0') gameSockets.add(socket);
    else if (url !== base + '/world/socket/world-latency') rejectedExternal.push('external WebSocket');
  });
  await page.goto(browserUrl());
  if (beta) {
    assert.equal((await context.request.get(browserUrl()+'/client.wasm')).status(),401);
    await page.getByLabel('试玩访问码').fill(code);
    const submission=page.waitForResponse(r=>r.url().endsWith('/beta/login'),{timeout:8000});
    await page.getByRole('button',{name:'进入新版'}).click();
    const sent=await submission;
    assert.equal(sent.status(),303, 'form returned '+sent.status()+'; Origin='+await sent.request().headerValue('origin')+
      '; content-type='+await sent.request().headerValue('content-type'));
    await page.locator('#canvas').waitFor({timeout:8000});
    assert.equal((await context.request.get(browserUrl()+'/internal/admin/admissions')).status(),404);
  }
  // waitForFunction compiles the predicate inside the page and is blocked by
  // the real host's CSP. Poll via direct CDP evaluations without relaxing CSP.
  const until = async (f, arg, detail, timeout = 9000) => {
    const expires = Date.now() + timeout;
    while (Date.now() < expires && !failures.length) {
      const result = await page.evaluate(f,arg);
      if (result) return result;
      await new Promise(resolve => setTimeout(resolve,40));
    }
    throw new Error(detail + ': ' + JSON.stringify(failures));
  };
  const settlePointer = () => page.evaluate(() => new Promise(resolve =>
    requestAnimationFrame(() => requestAnimationFrame(resolve))));
  const button = async label => {
    let previous;
    const { x, y } = await until(l => {
      const p = window.candidateLabels?.[l];
      return p && performance.now()-p.at < 500 ? p : false;
    },label,'Unpainted candidate button ' + label);
    previous={x,y};
    const settled=Date.now()+2000;
    while (Date.now()<settled) {
      await new Promise(resolve=>setTimeout(resolve,40));
      const at=await page.evaluate(l=>window.candidateLabels?.[l],label);
      if (at && Math.hypot(previous.x-at.x,previous.y-at.y)<1) {
        await page.mouse.move(at.x,at.y);
        await settlePointer();
        await page.mouse.click(at.x,at.y,{delay:70});
        // Native hit testing consumes release during its frame. Leaving the
        // control immediately can cancel a valid click under browser load.
        await settlePointer();
        return;
      }
      if (at) previous=at;
    }
    throw new Error('Candidate button did not settle: ' + label);
  };
  const enterReady = async (actorLabel=durable ? 'Map_777' : 'CfGarden') => {
    // The client can paint the button before its hit box settles. Stop
    // pointer movement immediately after clicking, then only retry while
    // still in the lobby, never after the active actor has appeared.
    const read = label => {
      const p = window.candidatePosition();
      return p && window.candidateLabels[label] && p;
    };
    for (let turn=0; turn<4; ++turn) {
      const current=await page.evaluate(read,actorLabel);
      if (current) return current;
      await button('Ready');
      await page.mouse.move(640,450);
      const stop=Date.now()+1000;
      while (Date.now()<stop && !failures.length) {
        const active=await page.evaluate(read,actorLabel);
        if (active) return active;
        await new Promise(resolve=>setTimeout(resolve,40));
      }
    }
    throw new Error('The original client did not draw an active actor on the expected map');
  };
  try {
    await button('Play as guest');
  } catch (error) {
    const loaded = await page.evaluate(() => Boolean(window.Module?.HEAPU8?.length &&
      document.querySelector('#loading')?.hidden && document.querySelector('#errorDialog')?.hidden));
    if (loaded && failures.length===0 && assetsSeen.get('/client.js')===200 && assetsSeen.get('/client.wasm')===200
        && !await page.evaluate(() => Object.hasOwn(window.candidateLabels,'Play as guest'))) {
      throw Object.assign(new Error('WASM initialized, but the native guest screen was not painted', {cause:error}),
        {name:'NativeBootError',code:'WASM_READY_CANVAS_NOT_PAINTED'});
    }
    throw error;
  }
  const identity = async () => page.evaluate(async durable => {
    const token=localStorage.getItem('cp6_player_id');
    if (!durable) return token === 'cf-test-guest';
    if (!/^cf6-[0-9a-f]{64}$/.test(token)) return null;
    // Never return the bearer credential to process logs or test reports.
    const bytes=await crypto.subtle.digest('SHA-256',new TextEncoder().encode(token));
    return Array.from(new Uint8Array(bytes),byte=>byte.toString(16).padStart(2,'0')).join('');
  },durable);
  const switchBuild = async binary => {
    const url=gateway.url, port=Number(new URL(url).port);
    await page.goto('about:blank');
    await gateway.close();
    gateway=await startCandidateLocalGateway({...inputs,binary,saveDirectory,port});
    assert.equal(gateway.url,url);
    await page.goto(url);
    const entry=await until(()=>['Play as guest','OK','Ready'].find(key=>window.candidateLabels[key]),
      null,'Build switch did not reopen the title');
    if (entry==='Play as guest') await button(entry);
  };
  let originalOwner;
  if (preNameBinary) {
    await enterReady('SavedPlayer');
    await until(()=>window.candidateStarter(),null,'Existing actor missing before migration');
    originalOwner=await identity();
    assert.match(originalOwner,/^[0-9a-f]{64}$/);
    await switchBuild(inputs.binary);
  }
  if (durable) {
    // Submit the actual native nickname dialog and its co-batched Ready.
    // Invalid text must not leave the prompt. The valid choice must leave
    // a named player at the map picker, not start an unintended life.
    const field=page.locator('input.textInput[maxlength="13"]');
    await until(()=>window.candidateLabels['This pretty little flower is called...'],null,'Missing native name dialog');
    if (exercisePicker && idleProbe) {
      const socket=[...gameSockets].at(-1);
      await page.waitForTimeout(85000);
      assert.ok(socket && !socket.isClosed() && [...gameSockets].at(-1)===socket,
        'Authenticated title disconnected while waiting for the nickname');
    }
    await field.fill('a__b');
    await button('OK');
    await page.waitForTimeout(250);
    assert.equal(await field.isVisible(),true);
    assert.equal(await page.evaluate(()=>Boolean(window.candidateLabels.Ready)),false);
    await field.fill('Map_777');
    await page.waitForTimeout(150);
    await button('OK');
    await until(()=>window.candidateLabels.Map_777 && window.candidateLabels.Ready &&
      !window.candidatePosition() && new DataView(window.Module.HEAPU8.buffer).getUint32(5145836,true)===1,
      null,'Name not committed to the lobby at the original level');
  }
  if (preNameBinary) {
    // A pre-name binary ignores the additive display row. Upgrade once more
    // before Ready: the name must reappear without asking the user again.
    for (const [binary,label] of [[preNameBinary,'SavedPlayer'],[inputs.binary,'Map_777']]) {
      await switchBuild(binary);
      await until(key=>window.candidateLabels[key] && window.candidateLabels.Ready &&
        !window.candidateLabels.OK,label,'Nickname rollback lost the existing guest');
      assert.equal(await identity(),originalOwner);
    }
  }
  if (exercisePicker) {
    // Use actual native labels, not a DOM select or simulated map input.
    // Confirm one region changes on each tap before committing on Ready.
    await until(()=>window.candidateMap()===1 && window.candidateLabels.Ready,
      null,'Missing initial Garden lobby');
    for (const [label,kind] of [['Ocean',3],['Jungle',4],['Hel',16],['Garden',1],['Desert',2]]) {
      await button(label);
      await until(id=>window.candidateMap()===id,kind,'Wrong map selected for '+label);
    }
    if (exercisePicker===16) {
      await button('Hel');
      await until(()=>window.candidateMap()===16,null,'Hel native region not selected');
    }
  }
  const initial=await enterReady();
  if (durable) await until(()=>window.candidateLabels['Lvl 1'] && !window.candidateLabels.SavedPlayer,
    null,'Wrong name or level on the native HUD');
  await until(()=>window.candidateStarter(),null,'Starter HUD or owned count differs from profile');
  await page.mouse.move(970,450);
  await page.keyboard.down('d');
  await until(previous => {
    const pos = window.candidatePosition();
    // The memory read is the last applied wire target, not canvas interpolation.
    return pos && Math.hypot(pos.x-previous.x,pos.y-previous.y) > 160;
  },initial,'No authoritative movement on selected map',6500);
  await page.keyboard.up('d');
  await page.mouse.move(640,450);
  const stopped = await until(() => {
    const pos=window.candidatePosition();
    if (!pos) return false;
    const last=window.candidateLastPos;
    const equal=last && last.x===pos.x && last.y===pos.y;
    window.candidateLastPos=pos;
    window.candidateStableAt=equal ? (window.candidateStableAt ?? performance.now()) : null;
    return equal && performance.now()-window.candidateStableAt>=300 ? pos : false;
  },undefined,'The authoritative player did not stop');
  assert.ok(Math.hypot(stopped.x-initial.x,stopped.y-initial.y)>120);
  const admitted=await identity();
  if (!durable) {
    assert.equal(admitted,true);
    await page.reload();
  } else {
    assert.match(admitted,/^[0-9a-f]{64}$/);
    const pid=gateway.pid, url=gateway.url, port=Number(new URL(url).port);
    // Crash the exact tracked local process, without a disconnect callback or
    // graceful destructor to save. The world had >300 ms at rest, past 250 ms
    // commit cadence. Keep the browser's real same-origin storage intact.
    assert.equal(process.kill(pid,'SIGKILL'),true);
    await gateway.exited;
    await gateway.close();
    await page.goto('about:blank');
    gateway=await startCandidateLocalGateway({ ...inputs, port, saveDirectory });
    assert.equal(gateway.url,url);
    assert.notEqual(gateway.pid,pid);
    await rejectUnknownGuests(context,url);
    await page.goto(url);
  }
  const entry=await until(() => {
    const fresh = p=>p && performance.now()-p.at<1000;
    if (fresh(window.candidateLabels.Ready)) return 'ready';
    return fresh(window.candidateLabels['Play as guest'])?'guest':false;
  },undefined,'No entry after reloading the same actual browser origin');
  if (entry==='guest') await button('Play as guest');
  if (exercisePicker) await until(kind=>window.candidateMap()===kind,
    exercisePicker,'Preview restarted on a different map from the last Ready');
  const rejoined=await enterReady();
  if (durable) assert.equal(await page.evaluate(()=>Boolean(window.candidateLabels['This pretty little flower is called...'])),false);
  await until(()=>window.candidateStarter(),null,'Starter HUD or inventory lost on reconnect');
  // The exact persisted coordinate is verified by the native store/world
  // test. The running browser can take a movement tick or be nudged by a
  // mob before painting a sampled frame. The old spawn remains far outside.
  assert.ok(Math.hypot(rejoined.x-stopped.x,rejoined.y-stopped.y)<64,
    'Rejoin lost the prior authoritative location');
  assert.ok(Math.hypot(rejoined.x-initial.x,rejoined.y-initial.y)>100, 'Rejoin reset to initial spawn');
  assert.equal(await identity(),admitted);
  assert.deepEqual(failures, []);
  assert.equal(rejectedExternal.length, 0);
  assert.ok(gameSockets.size>=2, 'Game did not open a new real WebSocket when rejoining');
}

async function rejectUnknownGuests(context,url) {
  const harmless = await context.newPage();
  try {
    await harmless.goto(new URL('/healthz',url).href);
    const result = await harmless.evaluate(async () => {
      const reject = token => new Promise((resolve,reject) => {
        const endpoint = new URL('/world/socket/world-map-0',location.origin);
        endpoint.protocol='ws:';
        const socket=new WebSocket(endpoint);
        let delivered=0,opened=false;
        const timeout=setTimeout(()=>{socket.close();reject(new Error('No candidate identity rejection'));},3000);
        socket.onopen=()=>{
          opened=true;
          const body=new TextEncoder().encode(
            ['1-dbd70a553b6bda0a9a40426b3809296750122561',token,
             'cf6185d2dc13ee53eb001bc77cf608c2106c6e61',''].join(String.fromCharCode(0)));
          socket.send(Uint8Array.of(48,...body));
        };
        socket.onmessage=()=>{++delivered;socket.close();};
        socket.onclose=()=>{clearTimeout(timeout);resolve(opened && delivered===0);};
      });
      return [await reject('cf-test-guest'), await reject('cf6-'+'0'.repeat(64)), await reject('')];
    });
    assert.deepEqual(result,[true,true,true],'Invalid guest learned data from the old saved profile');
  } finally { await harmless.close(); }
}

test('unmodified candidate WASM joins, moves and reconnects through the real loopback gateway', {
  skip: !enabled || !process.env.WORLD_BROWSER, timeout: 50000,
}, t => playAndResume(t,false));

test('unmodified candidate WASM restores the same moved guest after abrupt process restart', {
  skip: !enabled || !process.env.WORLD_BROWSER || process.platform==='win32', timeout: 60000,
}, t => playAndResume(t,true));

test('real native WASM logs in over private HTTPS, enters and moves in Garden, then reconnects over WSS', {
  skip:!enabled || !process.env.WORLD_BROWSER, timeout:45000,
}, t=>playAndResume(t,false,true));

test('HTTPS IP loads WASM but remains unplayable without the startup compatibility', {
  skip: !enabled || !process.env.WORLD_BROWSER, timeout: 50000,
}, async t => {
  await assert.rejects(playAndResume(t,false,true,'127.0.0.1'),
    { name:'NativeBootError', code:'WASM_READY_CANVAS_NOT_PAINTED' });
});

test('modern native client enters, moves and reconnects on independently verified HTTPS IP', {
  skip: !enabled || !process.env.WORLD_BROWSER, timeout: 50000,
}, t => playAndResume(t,false,true,'127.0.0.1',true));


test('native home selection cycles all five main maps, enters Desert, moves and restores it after restart', {
  skip:!enabled || !process.env.WORLD_BROWSER || process.platform==='win32', timeout:idleProbe ? 150000 : 60000,
}, t=>playAndResume(t,true,false,'localhost',false,2));

test('native Hel selection enters the playable map, moves and restores after restart', {
  skip:!enabled || !process.env.WORLD_BROWSER || process.platform==='win32', timeout:idleProbe ? 150000 : 60000,
}, t=>playAndResume(t,true,false,'localhost',false,16));

// Point WORLD_CANDIDATE_PRE_NICKNAME_BINARY to the map-only gateway executable.
// Run with the ordinary WORLD_CANDIDATE_ASSETS, WORLD_CANDIDATE_GATEWAY_BINARY
// and WORLD_BROWSER inputs: node --test --test-name-pattern=rollback tests/candidate/local-gateway.test.mjs
test('one-time nickname upgrade, rollback and restart reuse the same existing v1 guest', {
  skip:!enabled || !process.env.WORLD_BROWSER || !process.env.WORLD_CANDIDATE_PRE_NICKNAME_BINARY ||
    process.platform==='win32', timeout:90000,
}, t=>playAndResume(t,true,false,'localhost',false,false,process.env.WORLD_CANDIDATE_PRE_NICKNAME_BINARY));
