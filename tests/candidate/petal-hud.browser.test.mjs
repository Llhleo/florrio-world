import assert from 'node:assert/strict';
import test from 'node:test';
import { chromium } from 'playwright-core';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { installNativeUiObserver, readNativeUi } from '../../tools/client/native-ui.mjs';

const assets=process.env.WORLD_CANDIDATE_ASSETS;
const binary=process.env.WORLD_CANDIDATE_GATEWAY_BINARY;
const chrome=process.env.WORLD_BROWSER;

test('pinned CF renderer reads active petal HUD rows without reserving an alternate row',
  {skip:!(assets && binary && chrome),timeout:45000}, async t=>{
    const gateway=await startCandidateLocalGateway({assets,binary});
    t.after(()=>gateway.close());
    const browser=await chromium.launch({executablePath:chrome,args:['--no-proxy-server','--disable-quic',
      '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1']});
    t.after(()=>browser.close());
    const context=await browser.newContext({viewport:{width:1024,height:720},serviceWorkers:'block'});
    await context.route('**/*',route=>new URL(route.request().url()).origin===gateway.url ?
      route.continue():route.abort());
    await context.addInitScript(installNativeUiObserver);
    await context.addInitScript(()=>{if(location.protocol==='http:') localStorage.setItem('florrio_tutorial','complete');});
    const page=await context.newPage();
    const errors=[];
    page.on('pageerror',error=>errors.push(error.message));
    const pick=async wanted=>{
      const until=Date.now()+15000;
      do {
        const text=(await readNativeUi(page)).find(item=>wanted.includes(item.text));
        if(text) return text;
        await page.waitForTimeout(75);
      } while(Date.now()<until);
      assert.fail('Missing labels: '+wanted.join(', '));
    };
    await page.goto(gateway.url);
    const join=await pick(['Play as guest','Ready']);
    await page.mouse.click(join.x,join.y);
    if(join.text!=='Ready'){
      const ready=await pick(['Ready']);
      await page.waitForTimeout(250);
      await page.mouse.click(ready.x,ready.y);
    }
    await pick(['Lvl 1']);
    await page.waitForTimeout(450);
    const nativeSlots=await page.evaluate(()=>{
      const d=new DataView(Module.HEAPU8.buffer);
      const ptr=p=>d.getUint32(p,true);
      // f4586 reads these same globals, then compares the active-row index.
      const count=ptr(4575224), slots=ptr(4575232);
      if(count>20) throw Error('Unexpected native slot list count: '+count);
      return Array.from({length:count},(_,i)=>{
        const p=ptr(slots+i*4);
        return {slot:d.getUint8(p+147),health:d.getUint8(p+148),recharge:d.getUint16(p+144,true)};
      }).sort((a,b)=>a.slot-b.slot);
    });
    assert.deepEqual(nativeSlots.map(row=>row.slot),[0,1,2,3,4]);
    assert.ok(nativeSlots.every(row=>row.health>0 && row.recharge>0));
    const speed=await page.evaluate(()=>{
      const d=new DataView(Module.HEAPU8.buffer);
      const ptr=p=>d.getUint32(p,true);
      const actor=ptr(ptr(ptr(4575808))+96),flower=actor&&ptr(actor+76);
      return flower ? d.getFloat32(flower+192,true):null;
    });
    assert.equal(speed,2.5,'native flower dial receives the actual base rotation rate');
    assert.deepEqual(errors,[]);
  });
