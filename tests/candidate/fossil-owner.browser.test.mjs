import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { installNativeUiObserver, readNativeUi } from '../../tools/client/native-ui.mjs';

const inputs = {assets:process.env.WORLD_CANDIDATE_ASSETS, binary:process.env.WORLD_CANDIDATE_GATEWAY_BINARY};

// A real candidate gateway and disposable v1 SQLite owner. No seeded client
// inventory, injected game commands, public socket or production credentials.
test('preview owner can search for Fossil, replace a worn Basic and restart wearing it', {
  skip:!(inputs.assets && inputs.binary && process.env.WORLD_BROWSER), timeout:120000,
}, async t => {
  const saveDirectory = await mkdtemp(path.join(tmpdir(), 'cf-fossil-test-'));
  const db = path.join(saveDirectory, 'cf6185d2-preview.sqlite3');
  let gateway;
  t.after(async () => {
    await gateway?.close();
    await rm(saveDirectory, {recursive:true, force:true});
  });
  gateway = await startCandidateLocalGateway({...inputs, saveDirectory});
  const {url} = gateway;
  const browser = await chromium.launch({executablePath:process.env.WORLD_BROWSER, args:[
    '--no-proxy-server', '--disable-quic', '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  ]});
  t.after(() => browser.close());
  const context = await browser.newContext({serviceWorkers:'block', locale:'en-US',
    viewport:{width:1280, height:900}, deviceScaleFactor:1});
  await context.route('**/*', route => new URL(route.request().url()).origin === url ? route.continue() : route.abort());
  await context.addInitScript(installNativeUiObserver);
  await context.addInitScript(() => {
    if (location.origin.startsWith('http')) localStorage.setItem('florrio_tutorial','complete');
  });
  const page = await context.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  const wait = ms => page.waitForTimeout(ms);
  const until = async (fn, note, timeout=15000) => {
    const end = Date.now()+timeout;
    do {
      assert.deepEqual(errors, []);
      const value = await fn();
      if (value) return value;
      await wait(70);
    } while (Date.now() < end);
    throw new Error(note + '; visible: ' + (await readNativeUi(page)).slice(-12).map(l=>l.text));
  };
  const visible = async (...texts) => (await readNativeUi(page)).find(l => texts.includes(l.text));
  const painted = (...texts) => until(() => visible(...texts), 'Missing label: '+texts.join(' or '), 25000);
  const click = async text => {
    await painted(text);
    await wait(450);
    const {x,y} = await painted(text);
    await page.mouse.move(x,y);
    await wait(100);
    await page.mouse.click(x,y,{delay:100});
    await wait(450);
  };
  const start = async (level, ready='Ready') => {
    await painted(ready);
    await wait(700);
    for (let i=0;i<3 && !await visible(level);++i) {
      if (await visible(ready)) await click(ready);
      await wait(500);
    }
    await painted(level);
    await page.mouse.move(640,450);
  };
  const stop = async () => {await page.goto('about:blank'); await gateway.close();};
  const resume = async (zh=false) => {
    gateway = await startCandidateLocalGateway({...inputs,saveDirectory,port:Number(new URL(url).port)});
    await page.goto(url);
    const [guest,skip,ready,level] = zh ? ['以游客身份游玩','跳过','开始','200级'] :
      ['Play as guest','Skip','Ready','Lvl 200'];
    if ((await painted(guest,skip,ready)).text===guest) await click(guest);
    if ((await painted(skip,ready)).text===skip) await click(skip);
    await start(level,ready);
  };
  // Inspect only the native account, followed flower and slot component.
  const slot = type => until(() => page.evaluate(expected => {
    const heap=window.Module.HEAPU8, d=new DataView(heap.buffer), ptr=p=>d.getUint32(p,true);
    const actor=ptr(ptr(ptr(4575808))+96), flower=actor && ptr(actor+76);
    return flower && heap[flower+24]===expected &&
      Array.from({length:9},(_,i)=>ptr(5134072+(1190+i)*4)).every(n=>n===20) && ptr(5134072+1199*4)===0;
  },type),'Fossil native inventory and loadout disagree');

  await page.goto(url);
  if ((await painted('Play as guest','OK')).text==='Play as guest') await click('Play as guest');
  await painted('OK');
  const name = page.locator('input.textInput[maxlength="13"]');
  await name.click();
  await name.fill('Fossil_11');
  await click('OK');
  await start('Lvl 1');
  await painted('Basic');
  await stop();
  const op=(script,...args)=>execFileSync('python3',['tools/candidate/'+script+'.py',db,...args],{encoding:'utf8'});
  const owner=['--nickname','Fossil_11','--apply'];
  op('set_owner_test_level',...owner);
  op('grant_owner_equipment','data/catalog/catalog.json','--apply');
  assert.match(op('grant_owner_fossil','--nickname','Fossil_11'),/topped_up=9 .*applied=0/);
  assert.match(op('grant_owner_fossil',...owner),/topped_up=9 .*applied=1/);
  assert.match(op('grant_owner_fossil',...owner),/topped_up=0 .*applied=1/);
  await resume();
  await slot(1);
  await page.keyboard.press('z');
  await painted('Inventory');
  await wait(650);
  const search=page.locator('input.textInput[maxlength="20"]:visible');
  await search.click();
  await search.fill('Dust');
  await painted('Dust');
  await wait(800);
  const superHeading = await painted('Super');
  await page.mouse.move(superHeading.x,superHeading.y+40);
  await until(async () => (await readNativeUi(page)).find(row => row.text.trim()==='11.8k'),
    'Native Super Dust damage tooltip did not show 11.8k');
  await search.fill('Fossil');
  await painted('Fossil');
  await wait(800);
  // With one result per row under the Eternal header, drag its real tile to
  // the occupied primary slot. Confirm that the native count drops by one.
  const header=await painted('Eternal');
  await page.mouse.move(header.x,header.y+40);
  await wait(400);
  await page.mouse.down();
  await wait(150);
  await page.mouse.move(506,801,{steps:8});
  await wait(120);
  await page.mouse.up();
  await slot(119);
  await painted('x19');
  await page.evaluate(()=>localStorage.setItem('florrio_lang','zh_CN'));
  await stop();
  await resume(true);
  await slot(119);
  const worn=await painted('化石');
  assert.ok(worn.x>477 && worn.x<536 && worn.y>771 && worn.y<832);
  await page.keyboard.press('z');
  await painted('背包');
  await wait(650);
  await search.click();
  await search.fill('化石');
  await wait(800);
  await painted('x19');
  assert.deepEqual(errors,[]);
});
