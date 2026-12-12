// Native and candidate-only. No official socket, real player, or seed stock.
import assert from 'node:assert/strict';
import test from 'node:test';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { setTimeout as pause } from 'node:timers/promises';
import { runNativeBrowserFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory = process.env.WORLD_CANDIDATE_ASSETS;
const executablePath = process.env.WORLD_BROWSER;
const observeWithExecutable = process.env.WORLD_CANDIDATE_BOOTSTRAP_BINARY;
const binary = process.env.WORLD_CANDIDATE_FOSSIL_BINARY;
const root = fileURLToPath(new URL('../../', import.meta.url));
const options = { encoding: 'utf8', timeout: 5000, maxBuffer: 128 * 1024 };
const decode = x => { assert.match(x, /^(?:[a-f0-9]{2})+$/); return Buffer.from(x, 'hex'); };
function run(args, frames = []) {
  return execFileSync(binary, [root, ...args.map(String)], { ...options, input: frames.join('\n') + '\n' })
    .trim().split(/\r?\n/);
}
async function awaitValue(read, passes, description) {
  let state;
  for (let n = 0; n < 70; ++n) {
    state = await read();
    if (passes(state)) return state;
    await pause(35);
  }
  assert.fail(description + ': ' + JSON.stringify(state));
}
function proofState(page, handle) {
  return page.evaluate(handle => {
    const h = Module.HEAPU8, m = new DataView(h.buffer);
    const u32 = p => m.getUint32(p, true);
    const world = 4574888, chunk = u32(world + 1512);
    const player = chunk + 408, drop = chunk + (handle & 32767) * 408;
    const loot = u32(drop + 88), flower = u32(player + 76);
    return {
      tick: u32(world + 1352),
      quantity: u32(5134072 + 1190 * 4),
      hasDrop: u32(drop + 28) === handle && !!loot,
      dropId: loot ? h[loot + 20] : null,
      slot: flower ? h[flower + 24] : null,
    };
  }, handle);
}

test('real native world pickup yields the first Fossil, then inventory drag equips its candidate descriptor', {
  skip: !directory || !executablePath || !observeWithExecutable || !binary,
  timeout: 45000,
}, async () => {
  let boot, moved, moveFrames;
  function replay(frames, pickup, boundary = 0) {
    return JSON.parse(run(['--replay', moveFrames.length, Number(pickup), boundary], frames)[0]);
  }
  const report = await runNativeBrowserFixture({
    directory, executablePath, guest: true,
    guestBootstrap: {
      expectedStage: 'movement', observeWithExecutable, fossilConformance: true,
      createFrames() { boot = run(['--start', 5]); return boot.map(decode); },
      onReady(sequence) {
        const next = run(['--start', sequence]);
        assert.deepEqual(next.slice(0,4), boot.slice(0,4));
        return decode(next[4]);
      },
      onMotion(frames) {
        moveFrames = frames;
        moved = replay(frames, false);
        assert.equal(moved.initialCount, 0);
        return {...moved, frame:decode(moved.frame)};
      },
      async afterMovement({page, frames, send}) {
        const state = () => proofState(page, moved.handle);
        await awaitValue(state, s => s.tick === 4 && s.quantity === 0 && s.hasDrop &&
          s.dropId === 119 && s.slot === 0, 'Native scene did not draw the first Fossil drop');
        const pickup = replay(moveFrames, true);
        assert.equal(pickup.frame, moved.frame);
        assert.equal(pickup.obtainedCount, 1);
        send(decode(pickup.profileUpdate));
        send(decode(pickup.collected));
        await awaitValue(state, s => s.tick === 5 && s.quantity === 1 && !s.hasDrop && s.slot === 0,
          'Committed Fossil not in native inventory');
        await awaitValue(frames, wire => {
          const rows = execFileSync(observeWithExecutable, ['--observe'], {
            ...options, input: wire.slice(0,48).join('\n') + '\n',
          });
          return rows.split(/\r?\n/).includes('receipt 1 5');
        }, 'Missing pickup acknowledgement');

        await page.keyboard.press('z');
        const fossilLabel = () => page.evaluate(() => {
          const tile = window.__nativeSceneLabels.fossil;
          return tile && performance.now() - tile.at < 300 ? {x:tile.x,y:tile.y} : null;
        });
        const tile = await awaitValue(fossilLabel, p => p && p.x > 227 && p.x < 250 && p.y >= 851 && p.y < 861,
          'Native Inventory did not display the acquired Fossil');
        const before = frames().length;
        const settlePointer = () => page.evaluate(() => new Promise(resolve =>
          requestAnimationFrame(() => requestAnimationFrame(resolve))));
        await page.mouse.move(tile.x,tile.y - 14);
        await settlePointer();
        await page.mouse.down();
        await settlePointer();
        await page.mouse.move(506,801,{steps:3});
        await settlePointer();
        await page.mouse.up();
        let seen = before, equipped;
        await awaitValue(() => {
          const wire = frames();
          if (wire.length > seen) {
            seen = wire.length;
            equipped = replay(wire, true, before);
          }
          return {count:seen, accepted:!!equipped?.equipped};
        }, s => s.accepted, 'Native Fossil inventory drag was not accepted');
        assert.equal(equipped.obtainedCount, 1);
        assert.ok(equipped.equipSequence > moved.sequence);
        send(decode(equipped.equipped));

        await awaitValue(state, s => s.tick === 6 && s.quantity === 1 && s.slot === 119,
          'Native equipment component did not apply the Fossil');
        // Equipped icons have no inline caption. Hover the authoritative
        // slot to prove the original client draws the Fossil tooltip.
        await page.mouse.move(840, 761);
        await settlePointer();
        await page.mouse.move(506, 801);
        await awaitValue(fossilLabel, p => p && ((p.x >= 380 && p.x <= 535 && p.y >= 480 && p.y < 770) ||
            (p.x >= 477 && p.x <= 535 && p.y >= 771 && p.y <= 831)),
          'Native equipped slot did not render its Fossil tooltip');
      },
    },
  });
  assert.equal(report.continuedNetworkRequests, 0);
  assert.equal(report.rejectedExternal, 0);
  assert.deepEqual(report.errors, []);
  assert.deepEqual(report.denied, []);
});
