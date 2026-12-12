import assert from 'node:assert/strict';
import test from 'node:test';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { setTimeout as pause } from 'node:timers/promises';
import { runNativeBrowserFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory = process.env.WORLD_CANDIDATE_ASSETS;
const executablePath = process.env.WORLD_BROWSER;
const observer = process.env.WORLD_CANDIDATE_BOOTSTRAP_BINARY;
const authority = process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const deathFixture = process.env.WORLD_CANDIDATE_RESPAWN_BINARY;
const root = process.env.WORLD_CANDIDATE_AUTHORITY_ROOT ?? fileURLToPath(new URL('../../', import.meta.url));
const options = { timeout: 5000, encoding: 'utf8', maxBuffer: 128 * 1024 };

function decode(line) {
  assert.match(line, /^(?:[\da-f]{2})+$/);
  return Buffer.from(line, 'hex');
}

async function deathScreen(page) {
  let previous, stable = 0;
  for (let i=0;i<75;i++) {
    const state = await page.evaluate(() => {
      const d = new DataView(Module.HEAPU8.buffer);
      const view = d.getUint32(d.getUint32(4575808,true),true);
      const actor = view ? d.getUint32(view+96,true) : 0;
      const health = actor ? d.getUint32(actor+84,true) : 0;
      const recent = key => {
        const marker = window.__nativeSceneLabels[key];
        return marker && performance.now()-marker.at < 300 ? marker : null;
      };
      return {handle:actor ? d.getUint32(actor+28,true) : null, health:health ? d.getUint8(health+12) : null,
        title:recent('deathTitle'), button:recent('deathContinue')};
    });
    // Continue slides down while the native overlay opens. Probe a current,
    // settled hit target, not the transient position where text first appears.
    if (state.health===0 && state.title && state.button && previous &&
        Math.hypot(state.button.x-previous.x,state.button.y-previous.y)<1) {
      if (++stable>=3) return state;
    } else stable=0;
    previous=state.button;
    if (i===74) assert.fail(`Missing native death screen: ${JSON.stringify(state)}`);
    await pause(40);
  }
}

async function waitFor(read, predicate, label) {
  let state;
  for (let i=0;i<80;i++) {
    state = await read();
    if (predicate(state)) return state;
    await pause(45);
  }
  assert.fail(`${label}: ${JSON.stringify(state)}`);
}

async function nativeActor(page) {
  return page.evaluate(() => {
    const d = new DataView(Module.HEAPU8.buffer);
    const view = d.getUint32(d.getUint32(4575808,true),true);
    const actor = view ? d.getUint32(view+96,true) : 0;
    const health = actor ? d.getUint32(actor+84,true) : 0;
    const tr = actor ? d.getUint32(actor+68,true) : 0;
    const recent = key => {
      const marker = window.__nativeSceneLabels[key];
      return marker && performance.now()-marker.at<300 ? marker : null;
    };
    return {handle:actor ? d.getUint32(actor+28,true) : null, health:health ? d.getUint8(health+12) : null,
      flags:view ? d.getUint8(view+12) : null, x:tr ? d.getFloat32(tr+40,true) : null,
      y:tr ? d.getFloat32(tr+36,true) : null, ready:recent('ready'), dead:!!recent('deathContinue'),
      name:recent('player')?.text ?? null};
  });
}

const observed = (frames,boundary) => execFileSync(deathFixture,['--describe',String(boundary)],{
  ...options,input:frames().join('\n')+'\n',
}).trim().split(/\r?\n/).filter(Boolean).map(row=>row.split(' ').map((v,i)=>i===0?v:Number(v)));
const packet = (stage,sequence) => decode(execFileSync(deathFixture,[stage,String(sequence)],options).trim());

const settlePointer = page => page.evaluate(() => new Promise(resolve =>
  requestAnimationFrame(() => requestAnimationFrame(resolve))));
async function clickNative(page, target) {
  await page.mouse.move(target.x,target.y);
  await settlePointer(page);
  await page.mouse.down();
  try { await settlePointer(page); }
  finally { await page.mouse.up(); }
}
async function settledReady(page) {
  let previous, settled=0;
  return waitFor(()=>nativeActor(page), state => {
    if (state.handle!==null || state.flags!==4 || state.dead || !state.ready) {
      settled=0;
      previous=undefined;
      return false;
    }
    if (previous && state.ready.at!==previous.at &&
        Math.hypot(state.ready.x-previous.x,state.ready.y-previous.y)<1) ++settled;
    else settled=0;
    previous=state.ready;
    return settled>=3;
  }, 'Original client did not settle its post-death Ready control');
}

test('real candidate dies, emits Continue and its exact exit commands, and re-enters on native Ready', {
  skip: !directory || !executablePath || !observer || !authority || !deathFixture, timeout:45000,
}, async t => {
  let sequence, reentered = false;
  const start = number => execFileSync(authority,[root,'--start',String(number)],options).trim().split(/\r?\n/).map(decode);
  const report = await runNativeBrowserFixture({directory,executablePath,guest:true,guestBootstrap:{
    expectedStage:'movement', observeWithExecutable:observer, deathConformance:true,
    createFrames:()=>start(5), onReady:ready=>start(ready)[4],
    onMotion(frames, boundary) {
      const moved = JSON.parse(execFileSync(authority,[root,'--move',String(boundary)],{...options,input:frames.join('\n')+'\n'}));
      sequence = moved.sequence;
      return {...moved,frame:decode(moved.frame)};
    },
    async afterMovement({page,frames,send}) {
      send(packet('--death',sequence));
      const dead = await deathScreen(page);
      assert.equal(dead.handle,32769);
      let boundary = frames().length;
      await clickNative(page,dead.button);
      const rows = await waitFor(()=>observed(frames,boundary), lines=>lines.some(([tag,,cmd])=>tag==='record'&&cmd===62), 'Native Continue batch absent');
      const cont = rows.find(([tag,,cmd])=>tag==='record'&&cmd===76);
      const status = rows.find(([tag,,cmd])=>tag==='record'&&cmd===56);
      const leave = rows.find(([tag,,cmd])=>tag==='record'&&cmd===62);
      assert.ok(rows.some(([tag,s,c,n])=>tag==='tail'&&s===cont[1]&&c===76&&n===5));
      assert.deepEqual(status,['record',cont[1]+1,56,2]);
      assert.deepEqual(leave,['record',status[1]+1,62,0]);

      // ACK only one record at a time. The real WASM retransmits the still
      // pending records at the head, independently verifying both boundaries.
      boundary=frames().length;
      send(packet('--ack-continue',cont[1]));
      await waitFor(()=>observed(frames,boundary), lines=>lines.some(([tag,s,c,n])=>tag==='head'&&s===status[1]&&c===56&&n===3), 'Exit status was not the next reliable record');
      boundary=frames().length;
      send(packet('--ack-exit-status',status[1]));
      await waitFor(()=>observed(frames,boundary), lines=>lines.some(([tag,s,c,n])=>tag==='head'&&s===leave[1]&&c===62&&n===0), 'Leave was not a standalone empty record');

      send(packet('--lobby',leave[1]));
      boundary=frames().length;
      const readyCommand=([tag,s,c,v])=>tag==='record'&&s>leave[1]&&c===104&&v===1;
      let ready;
      for (let attempt=0;attempt<3&&!ready;++attempt) {
        const lobby=await settledReady(page);
        ready=observed(frames,boundary).find(readyCommand);
        if (ready) break;
        await clickNative(page,lobby.ready);
        for (let poll=0;poll<25&&!ready;++poll) {
          ready=observed(frames,boundary).find(readyCommand);
          if (!ready) await pause(45);
        }
      }
      assert.ok(ready,'Native post-death Ready did not emit command 104/1');
      send(packet('--respawn',ready[1]));
      const alive = await waitFor(()=>nativeActor(page), state=>state.handle===65537&&state.health===255&&state.flags===0&&
        state.name==='CfGarden'&&!state.dead&&!state.ready, 'Fresh native flower did not appear');
      assert.deepEqual([alive.x,alive.y],[20736,24320]);
      await waitFor(()=>page.evaluate(()=>{
        const canvas=Module.canvas, pixels=canvas.getContext('2d').getImageData(canvas.width/2-23,canvas.height/2-23,46,46).data;
        let count=0;
        for (let i=0;i<pixels.length;i+=4)
          if (pixels[i+3]>240&&pixels[i]>180&&pixels[i+1]>130&&pixels[i+2]<150&&pixels[i]>1.03*pixels[i+1]) count++;
        return count;
      }), count=>count>100, 'Fresh flower was missing from the center canvas');
      t.diagnostic(`Native sequence: Continue ${cont[1]}/76, exit ${status[1]}/56(2), leave ${leave[1]}/62, Ready ${ready[1]}/104(1)`);
      reentered = true;
    },
  }});
  assert.ok(reentered);
  assert.deepEqual(report.errors,[]);
  assert.equal(report.continuedNetworkRequests,0);
});
