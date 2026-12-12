// Test real form submission and the unmodified original-client session; temporary DB only.
import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { mkdtemp, rm } from 'node:fs/promises';
import path from 'node:path';
import { tmpdir } from 'node:os';
import { DatabaseSync } from 'node:sqlite';
import { startWorldHost } from './serve.mjs';
import { launchBrowser, installObserver } from './browser.mjs';
const dir = await mkdtemp(path.join(tmpdir(), 'florr-account-ui-'));
const database = path.join(dir, 'guests.sqlite');
let host, browser;
try {
  host = await startWorldHost({ database, passwordAccounts: true, guestEntry: true });
  browser = await launchBrowser();
  const context = await browser.newContext();
  await context.addInitScript(installObserver);
  const page = await context.newPage();
  const origin = new URL(host.url).origin;
  const credentials = { username: 'BrowserPetal', password: randomBytes(24).toString('hex') };
  const pageUrls = [], external = [];
  context.on('request', request => {
    const url = new URL(request.url());
    pageUrls.push(url.href);
    if (['http:', 'https:'].includes(url.protocol) && url.origin !== origin) external.push(url.origin);
  });
  async function waitForNativeLabel(page, label) {
    const deadline = Date.now() + 25000;
    do {
      if (await page.evaluate(value => window.__worldProbe.labels.includes(value), label)) return;
      await new Promise(resolve => setTimeout(resolve, 60));
    } while (Date.now() < deadline);
    const details = await page.evaluate(() => ({
      labels: window.__worldProbe.labels.slice(-25).filter(s => !/[a-f0-9]{32}/.test(s)),
      runtime: Boolean(window.Module?.calledRun),
      sockets: window.__worldProbe.connections,
      error: document.getElementById('errorDialog')?.style.display
    }));
    throw new Error('Native label unavailable: ' + label + ' / ' + JSON.stringify(details));
  }
  async function submit(page) {
    const replies = [];
    const capture = response => {
      if (new URL(response.url()).pathname.startsWith('/world/accounts/')) replies.push(response.status());
    };
    page.on('response', capture);
    // Populate actual DOM controls; no application state, local storage, network
    // handlers or native client hooks are mocked. Submit by clicking the real button.
    await page.evaluate(fields => {
      for (const [id, value] of Object.entries(fields)) {
        const input = document.getElementById(id);
        input.value = value;
        input.dispatchEvent(new Event('input', { bubbles: true }));
      }
    }, credentials);
    await page.locator('#submit').click();
    try { await page.locator('#result:not([hidden])').waitFor({ timeout: 7000 }); }
    catch {
      const details = await page.evaluate(() => ({
        formError: document.querySelector('#form-error').textContent,
        usernameValid: document.querySelector('#username').validity.valid,
        passwordValid: document.querySelector('#password').validity.valid,
        secureContext: window.isSecureContext,
      }));
      throw new Error('Form submission failed: ' + JSON.stringify({ ...details, replies }));
    } finally { page.off('response', capture); }
  }
  await page.goto(origin + '/register');
  await submit(page);
  assert.equal(await page.evaluate(() => localStorage.getItem('cp6_player_id')), null);
  await page.locator('#enter-game').click();
  await page.waitForURL(origin + '/');
  await waitForNativeLabel(page, 'Ready');
  const token = await page.evaluate(() => localStorage.getItem('cp6_player_id'));
  assert.match(token, /^[0-9a-f]{64}$/);
  const db = new DatabaseSync(database, { readOnly: true });
  try {
    assert.equal(db.prepare('SELECT name FROM profiles WHERE account=?').get(token).name, credentials.username);
    assert.equal(db.prepare('SELECT COUNT(*) AS n FROM guests').get().n, 1);
  } finally { db.close(); }
  assert.equal(pageUrls.some(url => url.includes(token) || url.includes(credentials.password)), false);
  assert.deepEqual(external, []);

  // A real fresh guest still follows the native flow; an independent login must
  // NOT switch this browser to the registered player, even on explicit entry.
  const other = await browser.newContext();
  await other.addInitScript(installObserver);
  const guest = await other.newPage();
  await guest.goto(host.url);
  await waitForNativeLabel(guest, 'This pretty little flower is called...');
  const oldToken = await guest.evaluate(() => localStorage.getItem('cp6_player_id'));
  assert.match(oldToken, /^[0-9a-f]{64}$/);
  assert.notEqual(oldToken, token);
  await guest.goto(origin + '/register');
  await guest.locator('#token-tab').click();
  await submit(guest);
  await guest.locator('#enter-game').click();
  await guest.locator('#entry-status').filter({ hasText: '已保留' }).waitFor();
  assert.equal(await guest.evaluate(() => localStorage.getItem('cp6_player_id')), oldToken);
  console.log('Registration → native Ready; guest → native naming; different guest identity preserved.');
} finally { await browser?.close(); await host?.close(); await rm(dir, { recursive: true, force: true }); }
