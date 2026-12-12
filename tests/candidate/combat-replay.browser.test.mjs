// Synthetic offline guest only. No live server, storage, sockets or frame logs.
import assert from 'node:assert/strict';
import test from 'node:test';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { setTimeout as pause } from 'node:timers/promises';
import { runNativeBrowserFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory = process.env.WORLD_CANDIDATE_ASSETS;
const executablePath = process.env.WORLD_BROWSER;
const observeWithExecutable = process.env.WORLD_CANDIDATE_BOOTSTRAP_BINARY;
const authority = process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const combat = process.env.WORLD_CANDIDATE_COMBAT_BINARY;
const root = process.env.WORLD_CANDIDATE_AUTHORITY_ROOT ?? fileURLToPath(new URL('../../', import.meta.url));
const options = { timeout: 5000, encoding: 'utf8', maxBuffer: 128 * 1024 };

function decode(line) {
  assert.match(line, /^(?:[0-9a-f]{2})+$/);
  return Buffer.from(line, 'hex');
}

// These are read-only probes of the SHA-checked candidate in a disposable
// page. An ACK alone cannot prove the client applied a health update.
async function observeCombat(page, motion, tick, hp, petal = motion.petal) {
  const attacking = tick === 5;
  const equipped = tick === 4 || tick === 7;
  for (let attempt = 0; attempt < 60; ++attempt) {
    const state = await page.evaluate(({ target, petal, spent }) => {
      const h = Module.HEAPU8, memory = new DataView(h.buffer);
      const ptr = p => memory.getUint32(p, true);
      const base = 4574888, chunk = ptr(base + 1512);
      const entity = handle => chunk + (handle & 32767) * 408;
      const player = entity(32769), mob = entity(target), body = entity(petal);
      const flower = ptr(player + 76), enemy = ptr(mob + 100);
      const hp = ptr(mob + 84), basic = ptr(body + 72), transform = ptr(player + 68);
      if (!chunk || !flower || !enemy || !hp || !transform) return null;
      // The fixture sets a single Ladybug just right of the camera center.
      // This crop excludes the HUD. A renderer pointer alone is insufficient.
      const canvas = Module.canvas;
      const pixels = canvas.getContext('2d').getImageData(canvas.width / 2 + 62,
        canvas.height / 2 - 30, 145, 115).data;
      let red = 0;
      for (let i = 0; i < pixels.length; i += 4)
        if (pixels[i + 3] > 240 && pixels[i] > 160 && pixels[i] > pixels[i + 1] * 1.7 &&
            pixels[i] > pixels[i + 2] * 1.7) ++red;
      return {
        tick: ptr(base + 1352), attack: !!(ptr(flower + 16) & 1),
        ladybug: ptr(mob + 28) === target && h[enemy + 13] === 3 && !!ptr(enemy + 32),
        hp: h[hp + 12], red,
        spentGone: ptr(entity(spent) + 28) !== spent,
        x: memory.getFloat32(transform + 40, true), y: memory.getFloat32(transform + 36, true),
        basic: ptr(body + 28) === petal && !!basic && h[basic + 12] === 1 && !!ptr(basic + 24),
      };
    }, { target: motion.target, petal, spent: motion.petal });
    if (state?.tick === tick && state.hp === hp && state.attack === attacking &&
        state.basic === equipped && state.spentGone === (tick !== 4) && state.ladybug && state.red > 20) return state;
    if (attempt === 59) assert.fail('Missing client combat state: ' + JSON.stringify(state));
    await pause(40);
  }
}

test('native mouse attack hits a Garden Ladybug only with the attack bit; the client shows damage, stop and recharge', {
  skip: !directory || !executablePath || !observeWithExecutable || !authority || !combat,
  timeout: 45000,
}, async () => {
  let boot, moveCount, motion, verified = false;
  function start(sequence) {
    const frames = execFileSync(authority, [root, '--start', String(sequence)], options).trim().split(/\r?\n/);
    assert.equal(frames.length, 5);
    return frames;
  }
  function replay(frames, trigger = 0, release = 0) {
    const input = [...boot, ...frames].join('\n') + '\n';
    return JSON.parse(execFileSync(combat, [root, String(moveCount), String(trigger), String(release)], { ...options, input }));
  }
  async function waitForRecord(frames, seen, read, description) {
    for (let attempt = 0; attempt < 60; ++attempt) {
      const prefix = frames();
      if (prefix.length > seen) {
        seen = prefix.length;
        const record = read(prefix);
        if (record) return record;
      }
      await pause(40);
    }
    assert.fail('Missing native ' + description);
  }
  function waitForReceipt(frames, tick) {
    return waitForRecord(frames, 0, prefix => {
      const input = prefix.join('\n') + '\n';
      const rows = execFileSync(observeWithExecutable, ['--observe'], { ...options, input });
      return rows.trim().split(/\r?\n/).includes('receipt 1 ' + tick);
    }, 'receipt of tick ' + tick);
  }
  const report = await runNativeBrowserFixture({
    directory, executablePath, guest: true,
    guestBootstrap: {
      expectedStage: 'movement', observeWithExecutable,
      createFrames() { boot = start(5); return boot.map(decode); },
      onReady(sequence) {
        const next = start(sequence);
        assert.deepEqual(next.slice(0, 4), boot.slice(0, 4));
        boot = next;
        return decode(boot[4]);
      },
      onMotion(frames) {
        moveCount = frames.length;
        motion = replay(frames);
        assert.equal(motion.hp, 100);
        assert.equal(motion.attack, undefined);
        assert.ok(motion.petal > 32771 && motion.target > 32771 && motion.target !== motion.petal);
        return { ...motion, frame: decode(motion.frame) };
      },
      async afterMovement({ page, frames, send }) {
        await observeCombat(page, motion, 4, 255);
        await page.evaluate(()=>{
          window.candidateCombatPaints={};
          const draw=CanvasRenderingContext2D.prototype.fillText;
          CanvasRenderingContext2D.prototype.fillText=function(text,...args){
            if (/^\d[\d.,]*$/.test(text) && this.globalAlpha>0.05)
              window.candidateCombatPaints[text]=this.fillStyle;
            return draw.call(this,text,...args);
          };
        });
        let attack, active, release;
        const trigger = frames().length;
        await page.mouse.down({ button: 'left' });
        try {
          attack = await waitForRecord(frames, trigger, prefix => {
            const result = replay(prefix, trigger);
            assert.equal(result.frame, motion.frame, 'Replay diverged before the click');
            return result.attack;
          }, 'attack following the mouse press');
          assert.ok(attack.sequence > motion.sequence);
          assert.equal(attack.neutralHp, motion.hp);
          assert.ok(attack.hp > 0 && attack.hp < motion.hp);
          send(decode(attack.frame));
          active = await observeCombat(page, motion, 5, Math.round(255 * attack.hp / motion.hp));
          for (let attempt=0;attempt<30;++attempt) {
            if (await page.evaluate(()=>window.candidateCombatPaints[9]==='#ff5555')) break;
            await pause(40);
          }
          assert.ok(await page.evaluate(()=>window.candidateCombatPaints[9]==='#ff5555'),
            'Pinned native canvas did not paint the red 9');
          await waitForReceipt(frames, 5);
        } finally {
          release = frames().length;
          await page.mouse.up({ button: 'left' });
        }
        const { width, height } = page.viewportSize();
        await page.mouse.move(width / 2, height / 2);
        const stop = await waitForRecord(frames, release, prefix => {
          const result = replay(prefix, trigger, release);
          assert.equal(result.attack?.frame, attack.frame, 'Replay diverged before release');
          return result.stop && {...result.stop,terminal:result.terminal};
        }, 'stationary control following release');
        assert.ok(stop.sequence > attack.sequence && stop.reloadTicks > 1);
        assert.notEqual(stop.petal, motion.petal);
        send(decode(stop.frame));
        const stopped = await observeCombat(page, motion, 6, active.hp);
        await waitForReceipt(frames, 6);
        send(decode(stop.recharged));
        const restored = await observeCombat(page, motion, 7, active.hp, stop.petal);
        await waitForReceipt(frames, 7);
        assert.deepEqual([stopped.x, stopped.y], [active.x, active.y]);
        assert.deepEqual([restored.x, restored.y], [active.x, active.y]);
        await pause(350); // Native text merges matching kinds within 200 ms.
        send(decode(stop.terminal.frame));
        await waitForReceipt(frames, 8);
        assert.ok(stop.terminal.amount>attack.hp);
        const painted=amount=>window.candidateCombatPaints[amount]==='#ff5555';
        for (let attempt=0;attempt<30;++attempt) {
          if (await page.evaluate(painted,stop.terminal.amount)) break;
          await pause(40);
        }
        assert.ok(await page.evaluate(painted,stop.terminal.amount),
          'Pinned native canvas did not paint the settled terminal amount '+stop.terminal.amount);
        send(decode(stop.terminal.next));
        await waitForReceipt(frames, 9);
        verified = true;
      },
    },
  });
  assert.ok(verified, 'The native fixture did not exercise the combat gate');
  assert.deepEqual(report.errors, []);
  assert.equal(report.continuedNetworkRequests, 0);
  assert.equal(report.rejectedExternal, 0);
  assert.deepEqual(report.denied, []);
});
