// Non-production browser fixture. There is no HTTP listener, no pass-through
// HTTP route and no WebSocket server. Chromium's entire guest origin is
// fulfilled in memory, including local discovery; nothing is uploaded or saved.
import { readFileSync } from 'node:fs';
import { createHash } from 'node:crypto';
import { execFile, spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
import path from 'node:path';
import { chromium } from 'playwright-core';
import { discoveryResponse } from '../client/discovery.mjs';
import { adaptNativePreview, candidateIdentity, mapCandidateGuestUrl, verifyCandidateAssets } from './native-preview.mjs';
import { adaptCandidateDustDamage } from './native-dust-damage.mjs';
import { installNativeAudioObserver } from './cf-match-audio-observer.mjs';
import { inspectCfMatchAudioSettings } from './cf-match-audio-settings.mjs';
import { installNativeUiObserver } from '../client/native-ui.mjs';

const ORIGIN = 'http://localhost:17897';
const mapLabels = Object.freeze({0:'Training Grounds',1:'Garden',2:'Desert',3:'Ocean',4:'Jungle',7:'Ant Hell',16:'Hel',17:'Sewers',19:'Factory',20:'Pyramid',21:'Crystal Room'});
const shell = `<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<style>html,body{margin:0;overflow:hidden}#canvas{position:fixed;inset:0;width:100vw;height:100vh}</style>
<div id="preroll"></div><div id="xsolla-container" hidden><div id="xsolla-container2"><div id="xsolla-close"></div></div></div>
<div id="status-container"><span id="loading">Loading</span><span id="unsupported" hidden>Unsupported</span><span id="errorDialog" hidden>Failed</span></div>
<canvas id="canvas"></canvas><div id="textInputContainer"></div>
<script src="/bootstrap.js"></script><script src="/client.js"></script></html>`;
const bootstrap = `'use strict';
const allows = (${mapCandidateGuestUrl.toString()});
window.__previewDenied = [];
window.__candidateGate = (value, transport) => {
  try { return allows(location.origin, value, transport); }
  catch (error) {
    const u = new URL(value);
    if (window.__previewDenied.length < 8) window.__previewDenied.push({transport,scheme:u.protocol,host:u.hostname,port:u.port,path:u.pathname==='/'?'/':'other',query:!!u.search});
    throw error;
  }
};
window.cp6 = {}; window.baseHref = '/'; window.versionHash = '${candidateIdentity.build}';
window.Module = { canvas: document.querySelector('#canvas'), locateFile: name => '/' + name,
  onRuntimeInitialized() { window.__fixtureInitialized = true; document.querySelector('#loading').hidden = true; },
  onAbort() { window.__fixtureAborted = true; } };
window.__guestLabel = null;
window.__nativeReadyDrawn = false;
window.__nativeSceneLabels = { ready: null, player: null, map: null };
const knownMapLabels = new Set(${JSON.stringify(Object.values(mapLabels))});
const localSceneLabels = new WeakMap();
const recordLabel = (ctx, key, point, text) => {
  const canvas = ctx.canvas;
  if (!canvas || point.x < 0 || point.x >= canvas.width || point.y < 0 || point.y >= canvas.height) return;
  if (canvas === Module.canvas) {
    const css = canvas.getBoundingClientRect();
    window.__nativeSceneLabels[key] = { x: css.left + css.width * point.x / canvas.width,
      y: css.top + css.height * point.y / canvas.height, at: performance.now(), text };
  } else {
    const labels = localSceneLabels.get(canvas) ?? {};
    labels[key] = { x: point.x, y: point.y, text };
    localSceneLabels.set(canvas, labels);
  }
};
const paint = CanvasRenderingContext2D.prototype.fillText;
CanvasRenderingContext2D.prototype.fillText = function(text, x, y, ...rest) {
  if (text === 'Play as guest') {
    const t = this.getTransform(), p = new DOMPoint(x,y).matrixTransform(t);
    window.__guestLabel = { x:p.x, y:p.y };
  }
  if (text === 'Ready') window.__nativeReadyDrawn = true;
  const key = text === 'Ready' ? 'ready' : knownMapLabels.has(text) ? 'map' :
    text === 'CfScene' || text === 'CfGarden' ? 'player' :
    window.__fixtureDeath && text === 'You were destroyed by:' ? 'deathTitle' :
    window.__fixtureDeath && text === 'Continue' ? 'deathContinue' :
    window.__fixtureProgress && ['Iris','Inventory','Ladybug','0.5x','0.7x','1.3x'].includes(text) ? text :
    (window.__fixtureFossil && text === 'Fossil' ? 'fossil' : null);
  const result = paint.call(this,text,x,y,...rest);
  if (key && this.globalAlpha > 0.05) {
    const span = this.measureText(text), t = this.getTransform();
    const dx = (span.actualBoundingBoxRight - span.actualBoundingBoxLeft) / 2;
    const dy = (span.actualBoundingBoxDescent - span.actualBoundingBoxAscent) / 2;
    recordLabel(this, key, new DOMPoint(x + dx, y + dy).matrixTransform(t), text);
  }
  return result;
};
// The game paints its HUD to a separate canvas. Count a label only when the
// original compositor blits the correct (possibly cropped) area to the display.
const blit = CanvasRenderingContext2D.prototype.drawImage;
CanvasRenderingContext2D.prototype.drawImage = function(source, ...args) {
  const result = blit.call(this, source, ...args);
  const markers = localSceneLabels.get(source);
  if (!markers || this.globalAlpha <= 0.05 || source === this.canvas) return result;
  const rect = args.length === 8 ? args : [0,0,source.width,source.height,args[0],args[1],args[2] ?? source.width,args[3] ?? source.height];
  const [sx,sy,sw,sh,dx,dy,dw,dh] = rect;
  for (const [key, label] of Object.entries(markers)) {
    if (!(sw > 0 && sh > 0) || label.x < sx || label.x >= sx + sw || label.y < sy || label.y >= sy + sh) continue;
    const p = new DOMPoint(dx + (label.x - sx) * dw / sw, dy + (label.y - sy) * dh / sh);
    recordLabel(this, key, p.matrixTransform(this.getTransform()), label.text);
  }
  return result;
};`;

export const publicProtocolBuild = '1-dbd70a553b6bda0a9a40426b3809296750122561';
const fixtureMarkers = { identity: 'cf-test-guest', nickname: 'CfFixture', fossilCount: 7, trailingProgress: 37 };
// These addresses describe only the SHA-verified candidate. f2010 gates
// profileReady after calling f2636. The reader itself stores the profile name,
// all 1,200 inventory counts, and then the 142 progress bytes in that order.
const profileProbe = { profileReady: 5146002, nickname: 5134008, inventory: 5134072, progress: 5145848 };

// Only public constants and an empty fresh-guest query. Never record raw data
// from a browser: an actual connection may contain a query, account or token.
export function expectedAnonymousGreeting() {
  return Buffer.concat([Buffer.from([48]), Buffer.from(publicProtocolBuild + '\0\0' + candidateIdentity.build + '\0', 'ascii')]);
}

async function installFixtureHttp(context, { source, wasm, requestEvents, intercepted, rejectedExternal, paths }) {
  context.on('request', req => { if (/^https?:/.test(req.url())) requestEvents.add(req); });
  // There is no route.continue(): every request is fulfilled in memory or blocked.
  await context.route('**/*', async route => {
    intercepted.add(route.request());
    const url = new URL(route.request().url());
    if (url.origin !== ORIGIN || route.request().method() !== 'GET') {
      rejectedExternal.push(url.origin === ORIGIN ? 'non-get' : 'external');
      return route.abort();
    }
    paths.push(url.pathname);
    const match = {
      '/': ['text/html', shell], '/bootstrap.js':['text/javascript',bootstrap],
      '/client.js':['text/javascript',source], '/client.wasm':['application/wasm',wasm],
    }[url.pathname];
    if (match) return route.fulfill({contentType:match[0],body:match[1],headers:{
      'content-security-policy':"default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; style-src 'unsafe-inline'; connect-src 'self' ws://localhost:17897; img-src 'self' data: blob:; font-src 'self'; worker-src 'none'; form-action 'none'; frame-src 'none'; object-src 'none'; base-uri 'none'",
    }});
    const discovery = discoveryResponse(url.pathname);
    return route.fulfill({status:discovery?.status ?? 404, contentType:'application/json', body: JSON.stringify(discovery?.body ?? {})});
  });
}

function recordNativeErrors(page, failures) {
  page.on('pageerror', error => {
    const nativeFrames = String(error.stack).match(/wasm-function\[\d+\]:0x[\da-f]+/gi)?.slice(0, 6) ?? [];
    failures.push([String(error.message).slice(0,160), ...nativeFrames].join(' '));
  });
}

async function observeGuest(page, greeting, responseFrameCount, fossilCount = fixtureMarkers.fossilCount,
  trailingProgress = fixtureMarkers.trailingProgress) {
  const observed = await page.evaluate(({ addresses, markers }) => {
    const saved = localStorage.getItem('cp6_player_id');
    // Never export persisted identities or profile strings, just compare against
    // the synthetic fixture. The nine-byte nickname uses the native short string.
    const identity = saved === markers.identity ? 'synthetic' : saved === null || saved === '' ? 'absent' : 'unexpected';
    const h = Module.HEAPU8;
    const nicknameMatched = h[addresses.nickname + 11] === markers.nickname.length &&
      [...markers.nickname].every((c, i) => h[addresses.nickname + i] === c.charCodeAt(0));
    const fossilCount = new DataView(h.buffer).getUint32(addresses.inventory + 1190 * 4, true);
    return { identity, profileReady: h[addresses.profileReady] === 1, nicknameMatched, fossilCount,
      trailingProgress: h[addresses.progress + 141], nativeReadyDrawn: window.__nativeReadyDrawn };
  }, { addresses: profileProbe, markers: fixtureMarkers });
  const profileMatched = observed.profileReady && observed.nicknameMatched && observed.fossilCount === fossilCount &&
    observed.trailingProgress === trailingProgress;
  const stage = !greeting ? 'title' : observed.identity !== 'synthetic' ? 'greeting' : profileMatched ? 'profile' : 'identity';
  return { stage, responseFrameCount, ...observed };
}

async function observeNativeScene(page, guestStage, actorLabel = 'CfScene', mapKind = 1, mapSeed = 1) {
  return page.evaluate(({stage, actorLabel, mapKind, mapSeed, mapLabel}) => {
    const h = Module.HEAPU8;
    const memory = new DataView(h.buffer);
    const pointer = p => (Number.isInteger(p) && p > 0 && p + 4 <= h.length) ? memory.getUint32(p, true) : 0;
    // cf6185d2 f649 uses the active world's first view and its UI bit 4;
    // f1613 uses that view's followed entity (+96), then its flower component (+76).
    const active = h[4574880] === 1;
    const viewCount = active ? pointer(4575800) : 0;
    const view = viewCount ? pointer(pointer(4575808)) : 0;
    const viewFlags = view > 0 && view + 12 < h.length ? h[view + 12] : null;
    const followed = view ? pointer(view + 96) : 0;
    const followsPlayer = !!pointer(followed ? followed + 76 : 0);
    // f1044 installs the map-resource list at ECS +576/+584 (world+8); f1989
    // reads the kind/seed stored at region+28/+32. f959 builds actor transform at +68.
    const region = active && pointer(4575472) ? pointer(pointer(4575480)) : 0;
    const regionKind = region > 0 && region + 34 < h.length ? memory.getUint16(region + 28, true) : null;
    const regionSeed = regionKind !== null ? pointer(region + 32) : null;
    const transform = followsPlayer ? pointer(followed + 68) : 0;
    const playerPosition = transform && transform + 44 <= h.length ?
      { x: memory.getFloat32(transform + 40, true), y: memory.getFloat32(transform + 36, true) } : null;
    const recent = label => label && performance.now() - label.at < 300;
    const readyVisible = !!recent(window.__nativeSceneLabels.ready);
    const playerVisible = !!recent(window.__nativeSceneLabels.player) && window.__nativeSceneLabels.player.text === actorLabel;
    const correctRegion = regionKind === mapKind && regionSeed === mapSeed;
    const sceneMap = window.__nativeSceneLabels.map;
    const lobby = stage === 'profile' && correctRegion && viewFlags !== null && !!(viewFlags & 4) && !followed && readyVisible;
    // Hel disables the minimap in its authored map properties: its HUD
    // does not draw a map name. Require the Hel terrain in the body probe.
    const mapIdentified = mapKind === 16 || (recent(sceneMap) && sceneMap.text === mapLabel);
    const playerScene = stage === 'profile' && correctRegion && viewFlags !== null && !(viewFlags & 4) &&
      followsPlayer && playerPosition && Number.isFinite(playerPosition.x) && Number.isFinite(playerPosition.y) &&
      playerVisible && mapIdentified && !readyVisible;
    return { stage: playerScene ? 'player' : lobby ? 'lobby' : stage === 'title' ? 'title' : 'connection',
      viewCount, viewFlags, followsPlayer, readyVisible, playerVisible, regionKind, regionSeed, playerPosition };
  }, {stage:guestStage, actorLabel, mapKind, mapSeed, mapLabel:mapLabels[mapKind]});
}

function positionMatches(position, coordinates) {
  return position && Math.abs(position.x - coordinates[0]) < 0.02 && Math.abs(position.y - coordinates[1]) < 0.02;
}

async function awaitNativeScene(page, guestStage, stage, failures, actorLabel, expectedPosition, mapKind = 1, mapSeed = 1) {
  let observed;
  for (let i=0; i<120 && !failures.length; i++) {
    observed = await observeNativeScene(page, guestStage, actorLabel, mapKind, mapSeed);
    if (observed.stage === stage && (!expectedPosition || positionMatches(observed.playerPosition, expectedPosition))) return observed;
    await new Promise(resolve => setTimeout(resolve, 50));
  }
  throw new Error(`Native candidate ${stage} did not render: ${JSON.stringify(observed)}; runtime errors: ${JSON.stringify(failures)}`);
}

// At the far right of Garden the native camera stops scrolling. Pointer
// steering is relative to the painted flower, not the viewport center.
// Used only on the Garden -> Jungle crossing: omit HUD/minimap
// and require one round, yellow flower-sized connected patch on the terrain.
function edgeFlower(wide = false) {
  const c=Module.canvas, rect=c.getBoundingClientRect(), w=c.width, h=c.height;
  const y0=Math.floor(h*(wide ? .18 : .27)), band=Math.floor(h*(wide ? .78 : .46));
  const pixels=c.getContext('2d').getImageData(0,y0,w,band).data;
  const nx=Math.ceil(w/2),ny=Math.ceil(band/2),mask=new Uint8Array(nx*ny),stack=new Int32Array(nx*ny);
  for(let y=0;y<ny;y++)for(let x=0;x<nx;x++){
    const i=4*(y*2*w+x*2),r=pixels[i],g=pixels[i+1],b=pixels[i+2];
    if(r>190&&g>140&&b<150&&r>g*1.03&&pixels[i+3]>240)mask[y*nx+x]=1;
  }
  const found=[];
  for(let base=0;base<mask.length;base++){
    if(!mask[base])continue;
    let top=1,count=0,xmin=nx,xmax=0,ymin=ny,ymax=0;
    stack[0]=base;mask[base]=0;
    const add=i=>{if(mask[i]){mask[i]=0;stack[top++]=i;}};
    while(top){
      const i=stack[--top],x=i%nx,y=Math.floor(i/nx);
      ++count;xmin=Math.min(xmin,x);xmax=Math.max(xmax,x);ymin=Math.min(ymin,y);ymax=Math.max(ymax,y);
      if(x>0)add(i-1);if(x+1<nx)add(i+1);if(y>0)add(i-nx);if(y+1<ny)add(i+nx);
    }
    const dx=xmax-xmin+1,dy=ymax-ymin+1;
    if(dx>=12&&dx<=38&&dy>=12&&dy<=38&&dx/dy>.8&&dx/dy<1.25&&count>dx*dy*.58 &&
       (!wide || (xmin+xmax)>w*.22 && (xmin+xmax)<w*.78))
      found.push({pixels:count,x:rect.left+(xmin+xmax)*rect.width/w,y:rect.top+(y0+ymin+ymax)*rect.height/h});
  }
  return found.length===1?found[0]:null;
}

async function awaitRenderedBody(page, failures, mapKind = 1) {
  // The center crop excludes the separately rendered face in the top-left HUD,
  // the minimap and tutorial text. Require a centered patch of flower pixels.
  for (let i=0; i<40 && !failures.length; i++) {
    const body = await page.evaluate(kind => {
      const canvas = Module.canvas, width = 220, height = 180;
      const pixels = canvas.getContext('2d').getImageData((canvas.width-width)/2, (canvas.height-height)/2, width, height).data;
      let count=0, sumX=0, sumY=0, helTerrain=0;
      for (let n=0; n<pixels.length; n+=4) {
        const r=pixels[n],g=pixels[n+1],b=pixels[n+2];
        // Ocean's native water overlay shifts the actor from golden to olive;
        // require its blue channel below both visible yellow channels.
        if (kind===16 && r>95 && g<115 && b<115 && r>2*g && r>2*b) ++helTerrain;
        const flowerColor = kind===3 ? r>145 && g>140 && Math.abs(r-g)<24 && b+32<Math.min(r,g) :
          r>180 && g>130 && b<150 && r>1.03*g;
        if (pixels[n+3] > 240 && flowerColor) {
          count++;
          sumX += n/4 % width;
          sumY += Math.floor(n/4/width);
        }
      }
      if (kind===16 && helTerrain < width*height*.35) return 0;
      return count > 100 && Math.abs(sumX/count - width/2) < 50 && Math.abs(sumY/count - height/2) < 50 ? count : 0;
    },mapKind);
    if (body > 0) return body;
    await new Promise(resolve => setTimeout(resolve, 50));
  }
  throw new Error(`Native ${mapLabels[mapKind]} player body is absent from the center canvas; runtime errors: ${JSON.stringify(failures)}`);
}

function validateBootstrapFrames(frames) {
  // Validate the whole batch before sending any prefix and copy each frame.
  if (!Array.isArray(frames) || frames.length < 1 || frames.length > 6) {
    throw new Error('Invalid local candidate bootstrap frames');
  }
  return Array.from(frames, frame => {
    if (!(frame instanceof Uint8Array) || frame.length < 1 || frame.length > 65536) {
      throw new Error('Invalid local candidate bootstrap frames');
    }
    return Buffer.from(frame);
  });
}

async function observeSceneHandles(page) {
  return page.evaluate(() => {
    const h = Module.HEAPU8, d=new DataView(h.buffer);
    const get = p => p > 0 && p+4 <= h.length ? d.getUint32(p,true) : 0;
    const view = get(get(4575808)), region = get(get(4575480));
    // Component records refer back to their entity at +0; f1044 reads the
    // generation-bearing handle at entity+28.
    return {camera:get(get(view)+28),actor:get(get(view+96)+28),region:get(get(region)+28)};
  });
}

const initialRequest = 'initial-request 1 1', snapshotReceipt = 'receipt 1 1', followingRequest = 'following-request 1 2';
const lobbyReceipt = 'receipt 1 2', sceneReceipt = 'receipt 1 3', movementReceipt = 'receipt 1 4';
const readyRequest = /^ready-request 1 [1-9]\d*$/;
const motionPattern = /^moved-input (\d+) (\d+) ([-+\deE.]+) ([-+\deE.]+)$/;
const transportMarkers = new Set([initialRequest, snapshotReceipt, followingRequest, lobbyReceipt, sceneReceipt, movementReceipt]);
const lobbyTransport = [initialRequest, snapshotReceipt, followingRequest, lobbyReceipt];
const maxObservedFrames = 48;
function decodeLocalTransport(executable, frames) {
  return new Promise((resolve, reject) => {
    const fail = () => reject(new Error('Local candidate transport observer failed'));
    const observer = execFile(executable, ['--observe'], { timeout: 3000, maxBuffer: 4096 }, (error, stdout) => {
      if (error) return fail();
      const lines = stdout.trim().split(/\r?\n/);
      if (lines.length !== frames.length || lines.some(line => line !== 'unknown' &&
        !/^(initial-request|receipt|following-request|ready-request) \d+ \d+$/.test(line) && !motionPattern.test(line))) return fail();
      return resolve(lines);
    });
    // The local test executable receives only the bounded stream from the one
    // verified synthetic route, over stdin; return labels, never frame bytes.
    observer.stdin.on('error', fail);
    observer.stdin.end(frames.map(frame => frame.toString('hex') + '\n').join(''));
  });
}

async function observeLocalTransport(executable, frames) {
  const lines = await decodeLocalTransport(executable, frames);
  return [...new Set(lines.filter(line => transportMarkers.has(line) || readyRequest.test(line)))];
}

async function awaitLocalMotion(executable, frames, afterFrameCount, failures) {
  let seen = 0;
  for (let i=0; i<60 && !failures.length; i++) {
    if (frames.length > afterFrameCount && frames.length !== seen) {
      const prefix = frames.slice();
      seen = prefix.length;
      const lines = await decodeLocalTransport(executable, prefix);
      for (let index=afterFrameCount; index<lines.length; index++) {
        const parsed = motionPattern.exec(lines[index]);
        if (!parsed) continue;
        const [epoch, sequence, angle, distance] = parsed.slice(1).map(Number);
        if (epoch === 1 && Number.isSafeInteger(sequence) && sequence > 5 &&
            Number.isFinite(angle) && Math.abs(angle) <= 7 && Number.isFinite(distance) && distance > 0 && distance <= 8192) {
          return { motion:{epoch, sequence, angle, distance}, replayFrames:prefix.slice(0,index+1).map(frame=>frame.toString('hex')) };
        }
      }
    }
    await new Promise(resolve => setTimeout(resolve, 50));
  }
  throw new Error(`Native candidate did not emit a positive-distance control after the mouse moved (${afterFrameCount}/${frames.length} frames)`);
}

async function awaitLocalTransport(executable, frames, required, failures, settle = false) {
  let observed = [], seen = 0;
  for (let i=0; i<60 && !failures.length; i++) {
    if (frames.length !== seen) {
      const prefix = frames.slice();
      seen = prefix.length;
      observed = await observeLocalTransport(executable, prefix);
    }
    let next = 0;
    for (const marker of observed) {
      const kind = required[next];
      if (kind instanceof RegExp ? kind.test(marker) : marker === kind) next++;
    }
    if (next === required.length) {
      if (settle) {
        // In the profile-only control give the native queue time to retransmit.
        await new Promise(resolve => setTimeout(resolve, 500));
        observed = await observeLocalTransport(executable, frames.slice());
      }
      if (!failures.length) return observed;
      break;
    }
    await new Promise(resolve => setTimeout(resolve, 50));
  }
  throw new Error(`Native candidate transport progression incomplete (${frames.length} frames): ${JSON.stringify(observed)}`);
}

export async function runNativeBrowserFixture({ directory, executablePath, guest = false, onAnonymousGreeting, guestBootstrap, onNativeCatalog, candidateDustBalance = false }) {
  const observerExecutable = guestBootstrap?.observeWithExecutable;
  const mapKind = guestBootstrap?.mapKind ?? 1;
  const switchMapKind = guestBootstrap?.switchMapKind;
  if (!Number.isInteger(mapKind) || !Object.hasOwn(mapLabels,mapKind) || (mapKind !== 1 && guestBootstrap?.expectedStage !== 'scene')) {
    throw new Error('Invalid isolated candidate map render fixture');
  }
  if (switchMapKind !== undefined && (!Number.isInteger(switchMapKind) || mapKind === switchMapKind ||
      !Object.hasOwn(mapLabels,switchMapKind) || guestBootstrap?.expectedStage !== 'scene')) {
    throw new Error('Invalid isolated candidate map switch fixture');
  }
  const wantsMovement = guestBootstrap?.expectedStage === 'movement';
  const wantsScene = wantsMovement || guestBootstrap?.expectedStage === 'scene';
  const wantsLobby = wantsScene || guestBootstrap?.expectedStage === 'lobby';
  const wantsSnapshot = wantsLobby || guestBootstrap?.expectedStage === 'snapshot';
  const fossilConformance = guestBootstrap?.fossilConformance === true;
  const deathConformance = guestBootstrap?.deathConformance === true;
  if (guestBootstrap?.fossilConformance !== undefined &&
      (!fossilConformance || !wantsMovement || typeof guestBootstrap.afterMovement !== 'function'))
    throw new Error('Invalid local Fossil conformance configuration');
  if (guestBootstrap?.deathConformance !== undefined &&
      (!deathConformance || !wantsMovement || typeof guestBootstrap.afterMovement !== 'function'))
    throw new Error('Invalid local death conformance configuration');
  const initialFossil = fossilConformance ? 0 : fixtureMarkers.fossilCount;
  if (guestBootstrap !== undefined && (!guest || typeof guestBootstrap?.createFrames !== 'function' ||
      !['identity', 'profile', 'snapshot', 'lobby', 'scene', 'movement'].includes(guestBootstrap.expectedStage) ||
      (wantsMovement && (typeof guestBootstrap.onReady !== 'function' || typeof guestBootstrap.onMotion !== 'function')) ||
      (guestBootstrap.afterMovement !== undefined && (!wantsMovement || typeof guestBootstrap.afterMovement !== 'function')) ||
      ((wantsSnapshot || observerExecutable !== undefined) &&
        (typeof observerExecutable !== 'string' || !observerExecutable || guestBootstrap.expectedStage === 'identity')))) {
    throw new Error('Invalid local candidate guest bootstrap configuration');
  }
  const js = readFileSync(path.join(directory, 'client.js'));
  const wasm = readFileSync(path.join(directory, 'client.wasm'));
  verifyCandidateAssets(js, wasm);
  const { source } = adaptNativePreview(js);
  const browser = await chromium.launch({ executablePath, args: [
    '--no-proxy-server', '--disable-quic', '--host-resolver-rules=MAP * ~NOTFOUND',
  ]});
  const failures = [], rejectedExternal = [], paths = [], frameLengths = [];
  const observedGameBytes = [];
  let afterMovement = false;
  let snapshotObservation = null;
  let sceneObservation = null;
  let lobbyObservation = null;
  let movementObservation = null;
  let mapBodyPixels = null;
  let mapSwitchObservation = null, mapSockets = 0;
  const requestEvents = new Set(), intercepted = new Set();
  let firstGameFrame = null, verifiedGameRoute = null;
  try {
    const context = await browser.newContext({ serviceWorkers:'block', locale:'en-US', viewport:{ width:1280, height:900 } });
    if (fossilConformance) {
      // A disposable local preference only. Start at zero Fossil and leave
      // all authoritative inventory changes to the conformance binary.
      await context.addInitScript(() => {
        window.__fixtureFossil = true;
        localStorage.setItem('florrio_tutorial', 'complete');
      });
    }
    const servedWasm = candidateDustBalance ? adaptCandidateDustDamage(wasm) : wasm;
    await installFixtureHttp(context, {source, wasm:servedWasm, requestEvents, intercepted, rejectedExternal, paths});
    await context.routeWebSocket('**/*', route => {
      const url = new URL(route.url());
      if (url.host !== new URL(ORIGIN).host || url.protocol !== 'ws:' || url.username || url.password || url.search || url.hash ||
          !/^\/world\/socket\/world-(latency|map-[0-9])$/.test(url.pathname))
        return route.close();
      paths.push(url.pathname);
      if (url.pathname.startsWith('/world/socket/world-map-')) mapSockets++;
      route.onMessage(msg => {
        const bytes = Buffer.from(msg);
        if (url.pathname === '/world/socket/world-latency' && bytes.length === 1 && bytes[0] === 0)
          route.send(bytes); // Same loopback ping/echo contract as the private host.
        if (!firstGameFrame && url.pathname === '/world/socket/world-map-0') {
          const synthetic = expectedAnonymousGreeting();
          const anonymous = synthetic.equals(bytes);
          firstGameFrame = { bytes:bytes.length, firstByte:bytes[0], containsPublicBuild:bytes.includes(candidateIdentity.build),
            matchesPublicAnonymousGreeting:anonymous,
            publicGreetingSHA256:anonymous ? createHash('sha256').update(synthetic).digest('hex') : null };
          if (anonymous) verifiedGameRoute = route;
        } else if (observerExecutable && route === verifiedGameRoute && observedGameBytes.length <
            (deathConformance && afterMovement ? 128 : fossilConformance ? 80 : maxObservedFrames)) {
          if (!Buffer.isBuffer(msg) || bytes.length < 1 || bytes.length > 8192) failures.push('Unexpected local test frame');
          else observedGameBytes.push(bytes);
        }
        if (frameLengths.length < 24) frameLengths.push({ path:url.pathname, bytes:bytes.length });
      });
    });
    const page = await context.newPage();
    recordNativeErrors(page, failures);
    await page.goto(ORIGIN);
    try {
      // Playwright's page-side polling can invoke eval after CSP takes effect.
      // Poll from Node without relaxing the page's script policy.
      await waitForNativePhase(() => page.evaluate(() => !!(window.__fixtureInitialized && window.__guestLabel)),
        'guest entry', failures, 300);
    } catch (error) {
      throw new Error('Native guest page did not initialize: ' + JSON.stringify({
        errors:failures, paths, initialized:await page.evaluate(()=>!!window.__fixtureInitialized),
        aborted:await page.evaluate(()=>!!window.__fixtureAborted),
      }),{cause:error});
    }
    const { summary: catalog, rows: nativeCatalog } = await page.evaluate(includeRows => {
      function readRows(ptr, kind) {
        // Each public catalog utility returns newline-delimited JSON in a C string.
        const heap = Module.HEAPU8, limit = 2 * 1024 * 1024;
        if (!Number.isInteger(ptr) || ptr <= 0 || ptr >= heap.length) throw Error(`Invalid ${kind} export`);
        const slice = heap.subarray(ptr, Math.min(heap.length, ptr + limit));
        const end = slice.indexOf(0);
        if (end < 0) throw Error(`Unterminated ${kind} export`);
        const lines = new TextDecoder('utf-8', { fatal:true }).decode(slice.subarray(0,end)).trim().split('\n');
        if (lines.length > 512) throw Error(`Oversized ${kind} export`);
        const rows = lines.map(line => JSON.parse(line));
        if (rows.some(row => !Number.isSafeInteger(row?.id) || row.id < 1 || typeof row.sid !== 'string' || !Array.isArray(row.rarities)) ||
            new Set(rows.map(row => row.id)).size !== rows.length) throw Error(`Invalid ${kind} rows`);
        return rows;
      }
      const petals = readRows(Module._Util_GetPetals(), 'petal');
      const summary = { petalCount: petals.length, fossilId: petals.find(row => row.sid === 'fossil')?.id };
      return { summary, rows: includeRows ? { petals, mobs: readRows(Module._Util_GetMobs(), 'mob') } : null };
    }, typeof onNativeCatalog === 'function');
    if (nativeCatalog) await onNativeCatalog(nativeCatalog);
    if (guest) {
      const pos = await page.evaluate(()=>window.__guestLabel);
      await page.mouse.click(pos.x, pos.y);
      await waitForNativePhase(() => page.evaluate(() => !!document.querySelector('#canvas')),
        'guest canvas', failures, 300);
      for (let i=0; i<100 && !firstGameFrame; i++)
        await new Promise(r=>setTimeout(r,50));
    }
    if (firstGameFrame?.matchesPublicAnonymousGreeting && onAnonymousGreeting) {
      // Deliver reconstructed public constants, never browser-supplied bytes.
      await onAnonymousGreeting(expectedAnonymousGreeting());
    }
    let guestObservation = await observeGuest(page, !!verifiedGameRoute, 0, initialFossil);
    if (guestBootstrap) {
      if (!verifiedGameRoute || guestObservation.identity !== 'absent' || guestObservation.profileReady) {
        throw new Error('Local bootstrap requires a fresh, verified anonymous candidate greeting');
      }
      // The local generator receives reconstructed bytes, not a browser packet.
      const frames = validateBootstrapFrames(await guestBootstrap.createFrames(expectedAnonymousGreeting()));
      if (wantsSnapshot && frames.length !== (switchMapKind !== undefined ? 6 : wantsScene ? 5 : wantsLobby ? 4 : 3)) {
        throw new Error('Candidate bootstrap has an unexpected snapshot or lobby frame count');
      }
      const initialFrames = wantsSnapshot ? frames.slice(0, 2) : frames;
      const expectedStage = wantsSnapshot ? 'profile' : guestBootstrap.expectedStage;
      for (const frame of initialFrames) verifiedGameRoute.send(frame);
      for (let i=0; i<60; i++) {
        guestObservation = await observeGuest(page, true, initialFrames.length, initialFossil);
        if (guestObservation.stage === expectedStage || failures.length || guestObservation.identity === 'unexpected') break;
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      if (guestObservation.stage !== expectedStage || failures.length) {
        throw new Error(`Native guest did not reach expected ${expectedStage} stage: ${JSON.stringify(guestObservation)}; runtime errors: ${JSON.stringify(failures)}`);
      }
      if (observerExecutable) {
        snapshotObservation = await awaitLocalTransport(observerExecutable, observedGameBytes, [initialRequest], failures, !wantsSnapshot);
        if (snapshotObservation.length !== 1) throw new Error('Native transport advanced before the empty snapshot was sent');
        if (wantsSnapshot) {
          verifiedGameRoute.send(frames[2]);
          snapshotObservation = await awaitLocalTransport(observerExecutable, observedGameBytes, [initialRequest, snapshotReceipt, followingRequest], failures);
          guestObservation = await observeGuest(page, true, 3, initialFossil);
          if (guestObservation.stage !== 'profile') throw new Error('Native guest lost its synthetic profile after the empty snapshot');
        }
        if (wantsLobby) {
          verifiedGameRoute.send(frames[3]);
          snapshotObservation = await awaitLocalTransport(observerExecutable, observedGameBytes, lobbyTransport, failures);
          guestObservation = await observeGuest(page, true, 4, initialFossil);
          lobbyObservation = await awaitNativeScene(page, guestObservation.stage, 'lobby', failures, undefined, undefined, mapKind);
          sceneObservation = lobbyObservation;
        }
        if (wantsScene) {
          const target = await page.evaluate(() => {
            const label = window.__nativeSceneLabels.ready;
            return label && performance.now() - label.at < 300 ? { x: label.x, y: label.y } : null;
          });
          if (!target) throw new Error('Native Ready hit target is no longer visible');
          await page.mouse.move(target.x, target.y);
          await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
          await page.mouse.click(target.x, target.y, { delay: 60 });
          const afterReady = [...lobbyTransport, readyRequest];
          const readyProgress = await awaitLocalTransport(observerExecutable, observedGameBytes, afterReady, failures);
          const center = page.viewportSize();
          let playerFrame = frames[4];
          if (wantsMovement) {
            const readySequence = Number(readyProgress.find(label => readyRequest.test(label)).split(' ')[2]);
            if (!Number.isSafeInteger(readySequence) || readySequence < 5) throw new Error('Invalid local Ready sequence');
            [playerFrame] = validateBootstrapFrames([await guestBootstrap.onReady(readySequence)]);
            await page.mouse.move(center.width / 2, center.height / 2);
          }
          verifiedGameRoute.send(playerFrame);
          snapshotObservation = await awaitLocalTransport(observerExecutable, observedGameBytes, [...afterReady, sceneReceipt], failures);
          guestObservation = await observeGuest(page, true, 5, initialFossil);
          const actorLabel = wantsMovement ? 'CfGarden' : 'CfScene';
          sceneObservation = await awaitNativeScene(page, guestObservation.stage, 'player', failures, actorLabel, undefined, mapKind);
          if (mapKind !== 1) mapBodyPixels = await awaitRenderedBody(page,failures,mapKind);
          if (switchMapKind !== undefined) {
            const before = sceneObservation;
            const handlesBefore = await observeSceneHandles(page);
            verifiedGameRoute.send(frames[5]);
            snapshotObservation = await awaitLocalTransport(observerExecutable, observedGameBytes,
              [...afterReady,sceneReceipt,movementReceipt],failures);
            guestObservation = await observeGuest(page,true,6);
            sceneObservation = await awaitNativeScene(page,guestObservation.stage,'player',failures,actorLabel,undefined,switchMapKind);
            mapSwitchObservation = {before,after:sceneObservation,handlesBefore,handlesAfter:await observeSceneHandles(page),
              bodyPixels:await awaitRenderedBody(page,failures,switchMapKind),mapSockets};
          }
          if (wantsMovement) {
            const beforeBodyPixels = await awaitRenderedBody(page, failures);
            const afterFrameCount = observedGameBytes.length;
            await page.mouse.move(center.width / 2 + 290, center.height / 2, {steps:3});
            const {motion,replayFrames} = await awaitLocalMotion(observerExecutable, observedGameBytes, afterFrameCount, failures);
            // Only the run's verified anonymous map socket is used. A trusted,
            // isolated local authority replays its bounded frame prefix in memory.
            const moved = await guestBootstrap.onMotion(Object.freeze(replayFrames), afterFrameCount);
            if (!moved || moved.sequence !== motion.sequence || ![moved.before,moved.after].every(coords =>
              Array.isArray(coords) && coords.length === 2 && coords.every(Number.isFinite)) ||
              !positionMatches(sceneObservation.playerPosition, moved.before) ||
              Math.hypot(moved.before[0]-moved.after[0], moved.before[1]-moved.after[1]) < 0.02) {
              throw new Error('Local authority did not advance the observed player from the matching native input');
            }
            const [motionFrame] = validateBootstrapFrames([moved.frame]);
            verifiedGameRoute.send(motionFrame);
            snapshotObservation = await awaitLocalTransport(observerExecutable, observedGameBytes, [...afterReady, sceneReceipt, movementReceipt], failures);
            guestObservation = await observeGuest(page, true, 6, initialFossil);
            sceneObservation = await awaitNativeScene(page, guestObservation.stage, 'player', failures, actorLabel, moved.after);
            const afterBodyPixels = await awaitRenderedBody(page, failures);
            movementObservation = {motion, authoritySequence:moved.sequence, before:moved.before, after:moved.after, beforeBodyPixels, afterBodyPixels};
            // Test-only continuation for the verified synthetic route; snapshots
            // are immutable copies and all extra responses pass the same size/type checks.
            if (guestBootstrap.afterMovement) {
              afterMovement = true;
              if (deathConformance) await page.evaluate(()=>window.__fixtureDeath = true);
              await guestBootstrap.afterMovement({
                page,
                frames: () => Object.freeze(observedGameBytes.map(frame => frame.toString('hex'))),
                send(frame) {
                  const [checked] = validateBootstrapFrames([frame]);
                  verifiedGameRoute.send(checked);
                },
              });
            }
          }
        }
      }
    }
    return { build:candidateIdentity.build, nativeGuestButton:true, catalog,
      // No pass-through handlers exist. Unrecognized HTTP/WS stays blocked.
      continuedNetworkRequests:[...requestEvents].filter(req=>!intercepted.has(req)).length, firstGameFrame, rejectedExternal:rejectedExternal.length,
      paths:[...new Set(paths)], frameLengths, guestObservation, snapshotObservation,
      lobbyObservation, sceneObservation:sceneObservation ?? await observeNativeScene(page, guestObservation.stage),
      movementObservation, mapBodyPixels, mapSwitchObservation, errors:failures, denied:await page.evaluate(()=>window.__previewDenied) };
  } finally { await browser.close(); }
}

function authorityPipe(binary, sourceRoot, lifecycle = false, map = null, portalProfile = 'wild', pyramidPath) {
  const modes={wild:'--portal-stdio',isolated:'--portal-isolated-stdio',experienced:'--portal-experienced-stdio'};
  if(!Object.hasOwn(modes,portalProfile))throw Error('Unknown private portal test profile');
  const mode=pyramidPath?'--pyramid-stdio':map==='crystal_room'?'--crystal-room-stdio':map?modes[portalProfile]:
    lifecycle?'--lifecycle-stdio':'--stdio';
  const child = spawn(binary, pyramidPath ? [sourceRoot,mode,pyramidPath] : [sourceRoot,mode], {stdio:['pipe','pipe',map?'inherit':'ignore']});
  const lines = createInterface({input:child.stdout, crlfDelay:Infinity});
  const next = lines[Symbol.asyncIterator]();
  let failed=false, cold=true;
  child.on('error', () => { failed = true; lines.close(); });
  child.stdin.on('error', () => { failed = true; lines.close(); });
  return {
    async exchange(command) {
      if (failed) throw new Error('Local Garden authority pipe is unavailable');
      // The first reply includes loading all authored map geometry into a
      // freshly spawned, often unoptimized C++ test process. Bound startup
      // separately; subsequent commands retain the original five-second guard.
      const timeoutMs=cold&&map?(pyramidPath?45000:20000):5000;
      cold=false;
      child.stdin.write(command + '\n');
      let timer;
      try {
        const row = await Promise.race([next.next(), new Promise((_, reject) => {
          timer = setTimeout(() => reject(new Error('Local Garden authority did not reply')), timeoutMs);
        })]);
        if (row.done || row.value.length > 128 * 1024) throw new Error('Invalid local Garden authority reply');
        const state = JSON.parse(row.value);
        if (typeof state.active !== 'boolean' || !Array.isArray(state.frames) || state.frames.length > 4 ||
            state.frames.some(frame => typeof frame !== 'string' || !/^(?:[\da-f]{2})+$/.test(frame)) ||
            (state.active && (!Number.isSafeInteger(state.life) || state.life < 1 || !Array.isArray(state.position) ||
              state.position.length !== 2 || !state.position.every(Number.isFinite) || (lifecycle &&
                (typeof state.alive!=='boolean'||!Number.isFinite(state.health)||typeof state.protected!=='boolean'))))) {
          throw new Error('Invalid local Garden authority reply');
        }
        const frames = state.frames.length ? validateBootstrapFrames(state.frames.map(frame => Buffer.from(frame,'hex'))) : [];
        const actor = state.active ? {life:state.life,position:state.position} : null;
        if (actor && lifecycle) Object.assign(actor,{alive:state.alive,health:state.health,protected:state.protected});
        if (actor && map) Object.assign(actor,{map:state.map,attack:state.attack,entrance:state.entrance,
          inside:state.inside,dwell:state.dwell,targetHp:state.targetHp,targetHandle:state.targetHandle,
          targetMaxHp:state.targetMaxHp,targetEffects:state.targetEffects,mapSeed:state.mapSeed,
          transfers:state.transfers,returnGate:state.returnGate,wall:state.wall});
        return {frames,actor};
      } finally { clearTimeout(timer); }
    },
    close() { child.stdin.end(); lines.close(); child.kill(); },
  };
}

async function waitForNativePhase(read, label, failures, attempts = 150) {
  for (let i=0; i<attempts && !failures.length; i++) {
    const observed = await read();
    if (observed) return observed;
    await new Promise(resolve => setTimeout(resolve, 50));
  }
  throw new Error(`Native candidate ${label} not observed: ${JSON.stringify(failures)}`);
}

// After one setup outside an authored gate, only native mouse controls and
// ordinary authority ticks are used. No actor repositioning or frame fixtures.
async function runClosedMapWalk(page,{arrival,stage,initial,tick,until,watching,errors,map,kind,mapSeed}) {
  const distance=(p,q)=>Math.hypot(...p.map((v,i)=>v-q[i]));
  const trace=(...a)=>{if(process.env.PORTAL_TRACE) console.error('['+map+']',...a);};
  if(arrival.mapSeed!==mapSeed || !arrival.returnGate || !arrival.wall) throw Error('Seed or real wall probe missing: '+JSON.stringify(arrival));
  const acknowledged=await until(a=>a.transfers===1,map+' native receipt not observed');
  const [dx,dy,wx,wy]=arrival.wall;
  const gate=arrival.returnGate, stopAt=[wx,wy];
  trace('arrived',acknowledged.position,gate,stopAt);
  const anchor=()=>page.evaluate(edgeFlower,true);
  const body=await watching(()=>waitForNativePhase(anchor,'painted flower',errors));
  const clamp=(v,l)=>Math.max(1,Math.min(l-2,v));
  // The camera pans/clamps near the low corridor; use the rendered flower
  // rather than assuming its pixel center is the viewport center.
  let lastAnchor=body, missed=0;
  const steer=async ([x,y],hold=320,nearGate=false)=>{
    let a=await anchor();
    if(a){lastAnchor=a;missed=0;}
    else {
      // The native charging effect can temporarily shrink/fade the flower.
      // Keep the last real pointer while approaching and stop on its last
      // painted anchor inside the gate. Never issue movement without a view.
      if(!nearGate && ++missed>8)throw Error('Cannot locate unique native flower for steering');
      if(hold>0)return;
      a=lastAnchor;
    }
    const norm=Math.max(1,Math.hypot(x,y));
    await page.mouse.move(clamp(a.x+x/norm*hold,1280),clamp(a.y+y/norm*hold,900));
  };
  let previous=acknowledged.position, reached, current=acknowledged, rest=0;
  for(let i=0;i<130;i++){
    await steer([dx,dy]);
    current=await tick();
    if(current.map!==map) throw Error('Left the map during the wall test');
    const step=distance(current.position,previous);
    // The mouse may move a few pixels along the wall before settling.
    // Check the swept contact coordinate across the wall, not parallel to it.
    const contactError=Math.abs((current.position[0]-wx)*dx+(current.position[1]-wy)*dy);
    rest=contactError<1 && step<.5 ? rest+1 : 0;
    previous=current.position;
    if((i%10)===0) trace('wall',i,current.position,step);
    if(rest>=5){reached=current;break;}
  }
  if(!reached)throw Error('No native movement into a real wall: '+JSON.stringify({current,stopAt}));
  await steer([0,0],0);
  const atWall=await watching(()=>awaitNativeScene(page,'profile','player',errors,'CfGarden',undefined,kind,mapSeed));
  if (distance([atWall.playerPosition.x,atWall.playerPosition.y],reached.position)>6)
    throw Error('Painted and simulated wall positions disagreed');
  let home;
  for(let i=0;i<145;i++){
    const delta=gate.map((p,k)=>p-current.position[k]);
    const m=Math.hypot(...delta);
    await steer(delta,m<89?0:Math.min(320,1.3*m),m<=96);
    current=await tick();
    if((i%10)===0) trace('return',i,current.position,current.map);
    if(current.map===stage.map){home=current;break;}
  }
  // The authored Crystal Room directs the return to the Garden entrance
  // object itself. The ordinary authority reserves a free landing outside
  // its trigger, not necessarily within the trigger's 96-unit radius.
  const homeLimit=map==='crystal_room'?260:96;
  if(!home || home.life===arrival.life || home.life===stage.life || !home.alive ||
      distance(home.position,stage.entrance)>homeLimit)throw Error('Native return route failed: '+JSON.stringify(current));
  await page.mouse.move(640,450);
  const homeKind=stage.map==='desert'?2:1;
  const homeScene=await watching(()=>awaitNativeScene(page,'profile','player',errors,'CfGarden',undefined,homeKind,1));
  const confirmed=await until(a=>a.transfers===2,stage.map+' native receipt not observed');
  for(let i=0;i<22;i++) await tick();
  if(initial.current.map!==stage.map || initial.current.life!==confirmed.life) throw Error('Bounce-back after return');
  return {arrival,reached,home,homeScene,atWall,bodyPixels:body.pixels,
    confirmed,wallPosition:stopAt,movedDistance:distance(reached.position,arrival.position)};
}

// A separate, bounded proof using one disposable Chromium profile and one real
// local Garden simulation. No browser-supplied identity is ever put in a report.
export async function runNativeAuthorityRespawnFixture(options) {
  return runNativeAuthorityFixture(options,true);
}

export async function runNativeReconnectFixture(options) {
  return runNativeAuthorityFixture(options,false);
}

async function runNativeAuthorityFixture({directory, executablePath, authorityBinary, sourceRoot, map, onEncounter, manaEncounter=false, reloadWhileDead=false, portalProfile='wild',mummyEncounter=false,pyramidPath,pyramidSeed,audioAudit=false}, lifecycle) {
  if ((manaEncounter && !onEncounter) || (onEncounter && (!lifecycle || map || typeof onEncounter!=='function'))) throw new Error('Invalid local encounter proof');
  const mapKinds={desert:2,ocean:3,jungle:4,sewers:17,ant_hell:7,factory:19,pyramid:20,crystal_room:21};
  if (map && (!lifecycle || !Object.hasOwn(mapKinds,map))) throw new Error('Unsupported portal trial');
  if ((map==='pyramid')!==!!pyramidPath || (pyramidPath && (!Number.isInteger(pyramidSeed) || pyramidSeed<0 || pyramidSeed>0xffffffff || pyramidSeed===1)))
    throw new Error('Expected a non-default pinned Pyramid fixture seed');
  if (audioAudit && (!lifecycle || map!=='desert' || portalProfile!=='isolated' || mummyEncounter))
    throw Error('Match audio requires the private Desert combat fixture');
  const crystal=map==='crystal_room';
  if(crystal && portalProfile!=='isolated') throw Error('Crystal Room requires the private isolated trial');
  const originMap=pyramidPath?'desert':'garden';
  let kind=pyramidPath?2:1;
  const js = readFileSync(path.join(directory,'client.js'));
  const wasm = readFileSync(path.join(directory,'client.wasm'));
  verifyCandidateAssets(js,wasm);
  const {source} = adaptNativePreview(js);
  const browser = await chromium.launch({executablePath,
    ignoreDefaultArgs:audioAudit?['--mute-audio']:undefined,args:[
    '--no-proxy-server','--disable-quic','--host-resolver-rules=MAP * ~NOTFOUND',
  ]});
  // The multimap pipe exercises the actual picker and allows a second socket.
  const authority = authorityPipe(authorityBinary,sourceRoot,lifecycle,map || reloadWhileDead,portalProfile,pyramidPath);
  const errors = [], paths = [], rejectedExternal = [], greetingKinds = [];
  const requestEvents = new Set(), intercepted = new Set();
  const anonymous = expectedAnonymousGreeting();
  const guestField = 1 + Buffer.byteLength(publicProtocolBuild,'ascii') + 1;
  const known = Buffer.concat([
    anonymous.subarray(0,guestField), Buffer.from(fixtureMarkers.identity,'ascii'), anonymous.subarray(guestField),
  ]);
  const connections = [{id:10, expected:anonymous, kind:'anonymous'}, {id:11, expected:known, kind:'known-synthetic'}];
  let turn = 0, mapSockets = 0, pending = Promise.resolve();
  const enqueue = action => { pending = pending.then(action).catch(error => errors.push(String(error.message).slice(0,160))); };
  try {
    const context = await browser.newContext({serviceWorkers:'block',locale:'en-US',viewport:{width:1280,height:900}});
    if (lifecycle) await context.addInitScript(()=>window.__fixtureDeath=true);
    if (audioAudit) {
      await context.addInitScript(installNativeAudioObserver);
      await context.addInitScript(installNativeUiObserver);
    }
    if (onEncounter) await context.addInitScript(()=>{
      window.__fixtureProgress=true;
      localStorage.setItem('florrio_tutorial','complete');
    });
    await installFixtureHttp(context,{source,wasm,requestEvents,intercepted,rejectedExternal,paths});
    const page = await context.newPage();
    recordNativeErrors(page,errors);
    const audioPhase=async name=>{
      if(audioAudit)await page.evaluate(phase=>window.__cfMatchAudio.setPhase(phase),name);
    };
    await context.routeWebSocket('**/*', route => {
      const url = new URL(route.url());
      if (url.host !== new URL(ORIGIN).host || url.protocol !== 'ws:' || url.username || url.password || url.search || url.hash) return route.close();
      if (url.pathname === '/world/socket/world-latency') {
        route.onMessage(msg => { if (Buffer.isBuffer(msg) && msg.length === 1 && msg[0] === 0) route.send(msg); });
        return;
      }
      if (url.pathname !== '/world/socket/world-map-0') return route.close();
      ++mapSockets;
      const record = connections[turn];
      if (record.route) return route.close();
      record.route = route;
      route.onMessage(msg => {
        if (record.frozen || errors.length) return;
        if (!Buffer.isBuffer(msg) || !msg.length || msg.length > 8192) {
          errors.push('Invalid local candidate map frame');
          return;
        }
        record.received = (record.received ?? 0) + 1;
        if (record.received > (map?1024:192)) {
          errors.push('Local candidate connection exceeded the proof frame budget');
          return;
        }
        const packet = Buffer.from(msg);
        enqueue(async () => {
          if (record.frozen || errors.length) return;
          const opening = !record.open;
          if (opening) {
            if (!packet.equals(record.expected)) throw new Error('Candidate reloaded with an unexpected guest greeting');
            record.open = true;
            greetingKinds.push(record.kind);
          }
          // Send only the verified, bounded disposable socket to the local pipe.
          const reply = await authority.exchange(`${opening?'OPEN':'RX'} ${record.id} ${packet.toString('hex')}`);
          record.responses = (record.responses ?? 0) + reply.frames.length;
          record.current = reply.actor;
          if (reply.actor && !record.first) {
            record.first = reply.actor;
            await page.mouse.move(640,450);
            if (record.id === 11) record.frozen = true;
          }
          if (reply.actor && record.move && reply.actor.position[0] > record.first.position[0] + 0.02) {
            record.moved = reply.actor;
            record.frozen = true;
          }
          for (const frame of reply.frames) route.send(frame);
        });
      });
    });
    async function enter(record) {
      const entry = await waitForNativePhase(async () => {
        if (record.open) return {auto:true};
        return page.evaluate(() => window.__fixtureInitialized && window.__guestLabel);
      }, 'guest entry', errors);
      if (!entry.auto && !record.open) {
        await audioPhase('guest');
        await page.mouse.click(entry.x,entry.y);
      }
      const proof = await waitForNativePhase(async () => {
        if (!record.open) return null;
        // An OPEN can be waiting for the child to finish its bounded cold
        // start; do not consume the separate native-render polling budget.
        if (!record.responses) await pending;
        // The real authority starts honest new guests with no Fossil or
        // conformance-only metadata. Keep sentinel checks in the codec probe.
        const guest = await observeGuest(page,true,record.responses ?? 0,0,0);
        if (guest.stage !== 'profile') return null;
        const scene = await observeNativeScene(page,guest.stage,'CfGarden',kind);
        return scene.stage === 'lobby' ? {guest,scene} : null;
      }, 'native '+originMap+' lobby', errors);
      const target = await page.evaluate(() => window.__nativeSceneLabels.ready);
      if (!target) throw new Error('Native candidate Ready target disappeared');
      await page.mouse.move(target.x,target.y);
      await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
      await audioPhase('ready');
      await page.mouse.click(target.x,target.y,{delay:60});
      const actor = await waitForNativePhase(() => record.first,'authority Ready',errors);
      const scene = await awaitNativeScene(page,proof.guest.stage,'player',errors,'CfGarden',actor.position,kind);
      return {scene, body:await awaitRenderedBody(page,errors,kind)};
    }
    await page.goto(ORIGIN);
    const initial = connections[0];
    const firstScene = await enter(initial);
    let soundSettings,soundPhases;
    if (audioAudit) {
      await audioPhase('settings');
      soundSettings=await inspectCfMatchAudioSettings(page);
      await audioPhase('map_entry');
    }
    if (lifecycle) {
      // The private pipe can stage a portal approach, spawn a controlled test
      // target, and cause a real simulation death. All client lifecycle commands,
      // movement and attacks come exclusively from native controls.
      const command = async (name,argument) => {
        let actor;
        enqueue(async()=>{
          const reply = await authority.exchange(`${name} ${initial.id}${argument?" "+argument:""}`);
          actor = initial.current = reply.actor;
          initial.responses = (initial.responses ?? 0) + reply.frames.length;
          for (const frame of reply.frames) initial.route.send(frame);
        });
        await pending;
        if (errors.length) throw new Error(`Local lifecycle fixture failed: ${JSON.stringify(errors)}`);
        return actor;
      };
      if (onEncounter) {
        await command(manaEncounter ? 'MANA-ENCOUNTER' : 'ENCOUNTER');
        const encounter=await onEncounter(page,async()=>{
          await new Promise(resolve=>setTimeout(resolve,50));
          return command('TICK');
        });
        await pending;
        return {encounter,greetingKinds,errors,
          continuedNetworkRequests:[...requestEvents].filter(req=>!intercepted.has(req)).length};
      }
      let portalTrial;
      if (map) {
        const stage = await command('STAGE',map);
        if (stage.map!==originMap || stage.inside || !stage.entrance) throw new Error('Invalid staged approach');
        await awaitNativeScene(page,'profile','player',errors,'CfGarden',stage.position,kind);
        const tick = async () => {
          await new Promise(resolve=>setTimeout(resolve,50));
          return command('TICK');
        };
        const until = async (rule,label,maximum=40) => {
          let last;
          for (let i=0;i<maximum;++i){
            last=await tick();
            if (process.env.PORTAL_TRACE) console.error(label,last.position,last.inside,last.dwell,last.attack,last.targetHp);
            if(rule(last)) return last;
          }
          throw new Error(label+' '+JSON.stringify(last));
        };
        let inside,arrival=stage;
        for(let i=0;i<125 && arrival.map===originMap;++i) {
          const [x,y]=stage.entrance.map((p,axis)=>p-arrival.position[axis]);
          const m=Math.max(1,Math.hypot(x,y));
          if(map==='jungle') {
            const origin=await page.evaluate(edgeFlower);
            if(!origin)throw Error('Could not uniquely locate the Garden flower for edge steering');
            const reach=arrival.inside?0:Math.min(240,m*1.25);
            await page.mouse.move(Math.max(1,Math.min(1278,origin.x+reach*x/m)),Math.max(1,Math.min(898,origin.y+reach*y/m)));
          } else if (crystal) {
            // Garden #267 is far from the camera clamp. Once the native
            // character is centered and inside, stop driving input during
            // the real portal spin rather than chasing its fading pixels.
            const reach=arrival.inside?0:Math.min(240,m*1.25);
            await page.mouse.move(640+reach*x/m,450+reach*y/m);
          } else await page.mouse.move(640+360*x/m,450+360*y/m);
          arrival=await tick();
          if (arrival.inside && !inside) inside=arrival;
          if (process.env.PORTAL_TRACE) console.error('approach',i,arrival.position,arrival.inside,arrival.dwell);
        }
        if(!inside || arrival.map!==map) throw new Error('Native movement failed to hold the portal '+JSON.stringify(arrival));
        await page.mouse.move(640,450);
        if (arrival.dwell<20 || arrival.life===inside.life) throw new Error('Missing dwell or new destination life');
        kind=mapKinds[map];
        // Keep the simulation alive while the browser animates its camera.
        // Suspending it allows reliable inputs to pile up during the map fade.
        const watching = async work => {
          let ticking=false;
          const timer=setInterval(async()=>{
            if(ticking) return;
            ticking=true;
            try {await command('TICK');} catch (error) {errors.push(error.message);}
            finally {ticking=false;}
          },50);
          try {return await work();} finally {clearInterval(timer);await pending;}
        };
        const destination=await watching(()=>awaitNativeScene(page,'profile','player',errors,'CfGarden',undefined,kind,pyramidSeed??1));
        if (pyramidPath || crystal) {
          const study=await runClosedMapWalk(page,{arrival,stage,initial,tick,until,watching,errors,map,kind,mapSeed:pyramidSeed??1});
          return {greetingKinds,mapSockets,connections:connections.filter(r=>r.open).length,errors,
            continuedNetworkRequests:[...requestEvents].filter(req=>!intercepted.has(req)).length,
            firstScene:firstScene.scene,destination,...study};
        }
        // Jungle ingress is near its opposite (left) boundary. The genuine
        // actor is not in the screen-center crop while the camera is clamped.
        const nearEdge=map==='jungle' && arrival.position[0]<900;
        const anchor=()=>nearEdge?waitForNativePhase(()=>page.evaluate(edgeFlower),'edge flower',errors):Promise.resolve({x:640,y:450});
        const body=await watching(async()=>nearEdge?(await anchor()).pixels:await awaitRenderedBody(page,errors,kind));
        if (process.env.PORTAL_TRACE) console.error('Native transfer confirmed',map,arrival.position,arrival.dwell,body);
        const baseline=initial.current;
        if(baseline.map!==map || Math.hypot(...baseline.position.map((p,i)=>p-arrival.position[i]))>900)
          throw Error('Destination relocated during camera fade: '+JSON.stringify({arrival,baseline}));
        const from=await anchor();
        await page.mouse.move(from.x+220,from.y+100);
        const moved=await until(a=>Math.hypot(...a.position.map((p,i)=>p-baseline.position[i]))>12,'No destination motion');
        const stop=await anchor();
        await page.mouse.move(stop.x,stop.y);
        let last=moved.position,rest=0;
        const current=await until(a=>{
          const delta=Math.hypot(...a.position.map((p,i)=>p-last[i]));
          last=a.position;
          rest=delta<0.05 ? rest+1 : 0;
          return rest>2;
        },'Waiting for native actor to stop',80);
        await awaitNativeScene(page,'profile','player',errors,'CfGarden',current.position,kind);
        const before=await command(mummyEncounter?'MUMMY':'TARGET');
        if(before.targetHp!==(mummyEncounter?6:100) || before.attack) throw new Error('Expected live neutral target: '+JSON.stringify(before));
        await audioPhase('combat');
        await page.mouse.down({button:'left'});
        const hit=await until(a=>a.attack && a.targetHp>0 && a.targetHp<before.targetHp,'No damage while holding native attack',48);
        if (!hit.targetHandle || hit.targetHandle!==before.targetHandle) throw new Error('Target projection lost');
        const health=await waitForNativePhase(()=>page.evaluate(({expected,handle})=>{
          const h=Module.HEAPU8, d=new DataView(h.buffer), ptr=p=>d.getUint32(p,true), chunk=ptr(4574888+1512);
          const entity=chunk+(handle&32767)*408;
          if(ptr(entity+28)!==handle || !ptr(entity+100) || !ptr(entity+84)) return false;
          const value=h[ptr(entity+84)+12];
          return value===expected ? value : false;
        },{expected:Math.max(1,Math.round(hit.targetHp/hit.targetMaxHp*255)),handle:hit.targetHandle}),'native target health',errors);
        await page.mouse.up({button:'left'});
        await until(a=>!a.attack,'No attack release on destination');
        portalTrial={stage,inside,arrival,destination,body,moved,before,hit,health};
        if (mummyEncounter) {
          if (hit.targetHp!==1 || (hit.targetEffects & 20)!==20)
            throw Error('No authoritative Undead transition on the real strike');
          await until(a=>a.targetHp===undefined && !a.targetHandle,'Mummy failed to expire',52);
          await waitForNativePhase(()=>page.evaluate(handle=>{
            const h=Module.HEAPU8,d=new DataView(h.buffer),ptr=p=>d.getUint32(p,true);
            const chunk=ptr(4574888+1512);
            return chunk && ptr(chunk+(handle&32767)*408+28)!==handle;
          },hit.targetHandle),'native removal of expired Mummy',errors);
          portalTrial.mummyGone=true;
        }
        if (process.env.PORTAL_TRACE) console.error('Native attack confirmed',map,hit.targetHp,health);
      }
      await audioPhase('death');
      const dead = await command('KILL');
      const readButton = label => page.evaluate(key => {
        const labels=window.__nativeSceneLabels, button=labels[key], now=performance.now();
        if (!button || now-button.at>300) return null;
        if (key==='deathContinue' && (!labels.deathTitle || now-labels.deathTitle.at>300)) return null;
        return button;
      },label);
      if (reloadWhileDead) {
        await waitForNativePhase(()=>readButton('deathContinue'),'initial death screen',errors);
        initial.frozen=true;
        await pending;
        const closed=await authority.exchange(`CLOSE ${initial.id}`);
        if (closed.actor || closed.frames.length) throw new Error('Dead socket did not close');
        turn=1;
        await page.reload();
        const {scene:rendered,body:bodyPixels}=await enter(connections[1]);
        // Check the client's own HP and equipped descriptor, not only the
        // server state: the previous failure rendered X eyes and empty slots.
        const hud=await page.evaluate(()=>{
          const heap=Module.HEAPU8, d=new DataView(heap.buffer);
          const ptr=p=>p>0 && p+4<=heap.length ? d.getUint32(p,true) : 0;
          const view=ptr(ptr(4575808)),actor=view && ptr(view+96);
          const health=actor && ptr(actor+84), flower=actor && ptr(actor+76);
          return {hp:health && heap[health+12],guard:!!(health && (heap[health+14]&1)),
            first:flower && heap[flower+24]};
        });
        return {dead,fresh:connections[1].first,rendered,bodyPixels,hud,greetingKinds,errors,
          continuedNetworkRequests:[...requestEvents].filter(req=>!intercepted.has(req)).length};
      }
      const clickUntil = async (label, acknowledged) => {
        let previous=null, stable=0, clicks=0, lastClick=0;
        return waitForNativePhase(async()=>{
          const result=await acknowledged(clicks>0);
          if (result) return result;
          if (clicks>=3 || Date.now()-lastClick<750) return null;
          const button = await readButton(label);
          const nearby=(a,b)=>a&&b&&Math.hypot(a.x-b.x,a.y-b.y)<2;
          stable=nearby(button,previous)?stable+1:0;
          previous=button;
          if (stable<3) return null;
          await page.mouse.move(button.x,button.y);
          await page.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
          const hovered=await readButton(label);
          if (!nearby(button,hovered) || await acknowledged(false)) return null;
          await page.mouse.click(hovered.x,hovered.y,{delay:60});
          lastClick=Date.now();
          clicks++;
          stable=0;
          return null;
        },`authoritative ${label} transition`,errors);
      };
      await clickUntil('deathContinue',async()=>{
        if (map) await command('TICK');
        return (await observeNativeScene(page,'profile','CfGarden',kind)).stage==='lobby';
      });
      if (initial.current?.alive) throw new Error('Unexpected authority state in the post-death lobby');
      await audioPhase('respawn');
      const fresh = await clickUntil('ready',async(clicked)=>{
        const actor=clicked?await command('TICK'):initial.current;
        return actor?.alive&&actor.life!==dead?.life?actor:null;
      });
      const rendered = await awaitNativeScene(page,'profile','player',errors,'CfGarden',fresh.position,kind);
      const renderedHandle = (await observeSceneHandles(page)).actor;
      const bodyPixels = await awaitRenderedBody(page,errors,kind);
      if(audioAudit) {
        await page.waitForTimeout(250);
        soundPhases=await page.evaluate(()=>window.__cfMatchAudio.report());
      }
      if (map) {
        initial.frozen=true;
        await pending;
        const closed = await authority.exchange(`CLOSE ${initial.id}`);
        if (closed.actor || closed.frames.length) throw new Error('Previous socket did not close');
        turn=1;
        await page.reload();
        const after=await enter(connections[1]);
        const rejoined=connections[1].first;
        if (rejoined.life!==fresh.life || rejoined.map!==map || !rejoined.alive ||
            Math.hypot(...rejoined.position.map((p,i)=>p-fresh.position[i]))>30)
          throw new Error('Lost respawn on reload: '+JSON.stringify({fresh,rejoined}));
        Object.assign(portalTrial,{after,rejoined});
      }
      return {first:initial.first,dead,fresh,rendered,renderedHandle,bodyPixels,greetingKinds,errors,portalTrial,
        ...(audioAudit?{soundSettings,soundPhases,mediaRequests:[...requestEvents].filter(r=>r.resourceType()==='media').length}:{}),
        continuedNetworkRequests:[...requestEvents].filter(req=>!intercepted.has(req)).length};
    }
    initial.move = true;
    await page.mouse.move(930,450,{steps:3});
    const moved = await waitForNativePhase(() => initial.moved,'authoritative mouse movement',errors);
    await awaitNativeScene(page,'profile','player',errors,'CfGarden',moved.position);
    await pending;
    const beforeReload = await observeGuest(page,true,initial.responses,0,0);
    if (beforeReload.identity !== 'synthetic' || beforeReload.stage !== 'profile') throw new Error('Disposable guest state was not persisted');
    const closed = await authority.exchange(`CLOSE ${initial.id}`);
    if (closed.actor || closed.frames.length) throw new Error('Old fixture socket did not close');
    turn = 1;
    await page.reload(); // Reload in the same ephemeral origin; never seed browser storage.
    const reconnected = connections[1];
    const after = await enter(reconnected);
    const rejoined = reconnected.first;
    if (rejoined.life !== moved.life || rejoined.position.some((value,index)=>value!==moved.position[index])) {
      throw new Error('Candidate rejoin did not retain the authoritative player and coordinates');
    }
    return {continuedNetworkRequests:[...requestEvents].filter(req=>!intercepted.has(req)).length, errors,
      greetingKinds, connections:greetingKinds.length, closedFirst:true, first:initial.first, moved, rejoined,
      beforeBodyPixels:firstScene.body,rejoinedBodyPixels:after.body,rejoinedScene:after.scene};
  } finally {
    try { await browser.close(); } finally { authority.close(); }
  }
}
