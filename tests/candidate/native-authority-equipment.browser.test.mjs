// A real drag onto an occupied slot, not the empty-slot Fossil wire replay.
// Only the private stdio fixture can stage the low-health mob and loose item.
import assert from 'node:assert/strict';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { runNativeAuthorityRespawnFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory=process.env.WORLD_CANDIDATE_ASSETS, executablePath=process.env.WORLD_BROWSER;
const authorityBinary=process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const sourceRoot=process.env.WORLD_CANDIDATE_AUTHORITY_ROOT ?? fileURLToPath(new URL('../../',import.meta.url));

test('native pickup, occupied-slot replacement, real Iris orbit, matchup and Gallery', {
  skip:!directory||!executablePath||!authorityBinary,timeout:45000,
},async()=>{
  const proof=await runNativeAuthorityRespawnFixture({directory,executablePath,authorityBinary,sourceRoot,
    async onEncounter(page,tick) {
      const until=async(predicate,description,limit=45)=>{
        for (let i=0;i<limit;i++) {
          await tick();
          const value=await page.evaluate(predicate);
          if (value) return value;
        }
        assert.fail('Native authority did not render '+description);
      };
      const settle=()=>page.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
      await until(()=>new DataView(Module.HEAPU8.buffer).getUint32(5134072+72*4,true)===1,'one acquired Rare Iris');
      for (let i=0;i<8;i++) await tick();
      await page.keyboard.press('z');
      for (let i=0;i<9;i++) await tick();
      const tile=await until(()=>{
        const p=window.__nativeSceneLabels.Iris;
        return p && p.x>150 && p.x<350 && p.y>550 && performance.now()-p.at<300 && p;
      },'the inventory tile');
      await settle();
      await page.mouse.move(tile.x,tile.y-14);
      await settle();
      await page.mouse.down();
      await settle();
      await page.mouse.move(506,801,{steps:4});
      await settle();
      await page.mouse.up();
      await tick();await tick();
      await settle();
      await until(()=>{
        const h=Module.HEAPU8, d=new DataView(h.buffer), u32=p=>d.getUint32(p,true);
        const view=u32(u32(4575808)), actor=u32(view+96), flower=u32(actor+76);
        return flower && h[flower+24]===7;
      },'a committed replacement in slot 1');
      const inventory=await page.evaluate(()=>window.__nativeSceneLabels.Inventory);
      await page.mouse.click(390,inventory.y,{delay:70});
      await page.mouse.move(640,450);
      // Detect the purple Iris in an annulus around the centered flower,
      // never in the HUD, inventory, map, or the player body itself.
      const iris=await until(()=>{
        const canvas=Module.canvas, w=200;
        const data=canvas.getContext('2d').getImageData(canvas.width/2-100,canvas.height/2-100,w,w).data;
        let pixels=0;
        for (let i=0;i<data.length;i+=4) {
          const radius=(i/4%w-100)**2+(Math.floor(i/4/w)-100)**2;
          if (radius>27*27 && radius<90*90 && data[i]>155 && data[i+1]<155 && data[i+2]>170) ++pixels;
        }
        return pixels>20 && pixels;
      },'the purple orbiting Iris after its recharge',130);
      await page.mouse.move(506,801);
      await until(()=>['Iris','0.5x','0.7x','1.3x'].every(key=>{
        const p=window.__nativeSceneLabels[key];
        return p && p.y<770 && performance.now()-p.at<300;
      }),'the equipped Iris matchup panel');
      await page.mouse.move(165,26);
      await settle();
      await page.mouse.click(165,26,{delay:90});
      await settle();
      for (let i=0;i<6;i++) await tick();
      await page.mouse.move(46,136);
      await settle();
      await until(()=>{
        const p=window.__nativeSceneLabels.Ladybug;
        return p && p.x<150 && p.y>150 && p.y<350 && performance.now()-p.at<300;
      },'the earned Ladybug Gallery entry');
      return iris;
    }});
  assert.ok(proof.encounter>20);
  assert.deepEqual(proof.errors,[]);
  assert.equal(proof.continuedNetworkRequests,0);
  assert.deepEqual(proof.greetingKinds,['anonymous']);
});
