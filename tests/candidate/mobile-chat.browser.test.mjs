import assert from 'node:assert/strict';
import test from 'node:test';
import { chromium, devices } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';

const { WORLD_BROWSER: executablePath, WORLD_CANDIDATE_GATEWAY_BINARY: binary, WORLD_CANDIDATE_ASSETS: assets } = process.env;

test('mobile Garden chat sits on the rotated canvas, accepts text and keeps the viewport at 1x', {
  skip: !(assets && binary && executablePath), timeout: 45000,
}, async t => {
  const gateway = await startCandidateLocalGateway({ assets, binary });
  t.after(gateway.close);
  const browser = await chromium.launch({ executablePath, args: [
    '--no-proxy-server', '--disable-quic', '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  ] });
  t.after(() => browser.close());
  const context = await browser.newContext({ ...devices['iPhone 13 Pro Max'], locale: 'en-US', serviceWorkers: 'block',
    viewport: { width: 428, height: 744 } });
  await context.route('**/*', route => new URL(route.request().url()).origin === gateway.url ? route.continue() : route.abort());
  await context.addInitScript(() => {
    // Observe native paint readiness only. Do not add, replace or move any controls.
    window.painted = new Set();
    const fill = CanvasRenderingContext2D.prototype.fillText;
    CanvasRenderingContext2D.prototype.fillText = function (text, ...args) {
      if (['Play as guest', 'Ready', 'Desert', 'Basic'].includes(text)) window.painted.add(text);
      return fill.call(this, text, ...args);
    };
  });
  const page = await context.newPage();
  const errors = [];
  page.on('pageerror', err => errors.push(err.message));
  const waitPaint = async text => {
    const stop = Date.now() + 7500;
    while (!await page.evaluate(label => window.painted.has(label), text)) {
      assert.ok(Date.now() < stop && !errors.length, 'Native client failed to paint ' + text + ': ' + errors.join(', '));
      await new Promise(resolve => setTimeout(resolve, 50));
    }
    await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
  };
  await page.goto(gateway.url);
  await waitPaint('Play as guest');
  // Expected screen points on the selected 428x744 mobile viewport, NOT computed
  // from DOM inputs: a misplaced white input must not make the test pass.
  const canvas = page.locator('#canvas');
  assert.equal(await canvas.getAttribute('data-fake-landscape'), 'true');
  assert.notEqual(await canvas.evaluate(el => getComputedStyle(el).transform), 'none', 'portrait requires the native rotation');
  await page.touchscreen.tap(260, 372);
  await waitPaint('Ready');
  // The native map panel shifts Ready right in the portrait-rotated lobby.
  const hasMapPicker = await page.evaluate(() => window.painted.has('Desert'));
  await page.touchscreen.tap(hasMapPicker ? 230 : 200, 436);
  await waitPaint('Basic');
  const chat = page.locator('#textInputContainer input.textInput');
  await chat.waitFor({ state: 'visible', timeout: 4000 });
  const checkInput = async rotated => {
    const state = await chat.evaluate(el => {
      const css = getComputedStyle(el), rect = el.getBoundingClientRect();
      const canvas = document.querySelector('#canvas');
      return { x: rect.x, y: rect.y, width: rect.width, height: rect.height, font: parseFloat(css.fontSize),
        bg: css.backgroundColor, border: css.borderTopWidth, inputTransform: getComputedStyle(el.parentNode).transform,
        canvasTransform: getComputedStyle(canvas).transform, touch: getComputedStyle(canvas).touchAction,
        scale: visualViewport.scale, scroll: [scrollX, scrollY] };
    });
    assert.equal(state.bg, 'rgba(0, 0, 0, 0)');
    assert.equal(state.border, '0px');
    assert.equal(state.inputTransform, state.canvasTransform);
    assert.equal(state.touch, 'none');
    assert.ok(state.font >= 16, 'tiny text controls can zoom Safari on focus');
    assert.ok(rotated ? (state.width < 20 && state.height > 90 && state.x > 95 && state.x < 115)
      : (state.height < 20 && state.width > 90 && state.y > 300 && state.y < 320), JSON.stringify(state));
    assert.equal(state.scale, 1);
    assert.deepEqual(state.scroll, [0, 0]);
  };
  await checkInput(true);
  await page.touchscreen.tap(112, 128);
  await page.locator('#textInputContainer .textInput:focus').waitFor({ timeout: 3000 });
  await page.keyboard.insertText('中文 ABC');
  assert.equal(await chat.inputValue(), '中文 ABC');
  await checkInput(true);
  await page.setViewportSize({ width: 744, height: 428 });
  await page.locator('#canvas[data-fake-landscape="false"]').waitFor({ timeout: 4000 });
  await checkInput(false);
  assert.equal(await chat.inputValue(), '中文 ABC');
  await page.keyboard.press('Escape');
  await page.touchscreen.tap(390, 209);
  await page.touchscreen.tap(390, 209);
  assert.equal(await canvas.evaluate(el => ['gesturestart', 'gesturechange'].every(type =>
    !el.dispatchEvent(new Event(type, { bubbles: true, cancelable: true })))), true);
  // Dispatch an actual outward two-finger gesture, not just a WebKit event name.
  const cdp = await context.newCDPSession(page);
  const fingers = dx => [{ id: 1, x: 372 - dx, y: 220 }, { id: 2, x: 372 + dx, y: 220 }];
  await cdp.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: fingers(35) });
  for (const dx of [50, 80, 120, 160])
    await cdp.send('Input.dispatchTouchEvent', { type: 'touchMove', touchPoints: fingers(dx) });
  await cdp.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
  await cdp.detach();
  await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
  assert.equal(await page.evaluate(() => window.visualViewport.scale), 1);
  assert.equal(await page.evaluate(() => document.elementFromPoint(372, 220)?.id), 'canvas');
  assert.deepEqual(errors, []);
});
