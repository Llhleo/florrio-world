import assert from 'node:assert/strict';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { runNativeAuthorityRespawnFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory=process.env.WORLD_CANDIDATE_ASSETS, executablePath=process.env.WORLD_BROWSER;
const authorityBinary=process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const sourceRoot=process.env.WORLD_CANDIDATE_AUTHORITY_ROOT ?? fileURLToPath(new URL('../../',import.meta.url));

test('Magic Leaf mana reaches the pinned client and draws its native blue bar', {
  skip:!directory||!executablePath||!authorityBinary, timeout:45000,
},async()=>{
  const proof=await runNativeAuthorityRespawnFixture({
    directory,executablePath,authorityBinary,sourceRoot,manaEncounter:true,
    async onEncounter(page,tick) {
      for (let i=0;i<60;i++) {
        await tick();
        const value=await page.evaluate(()=>{
          const heap=Module.HEAPU8, view=new DataView(heap.buffer);
          const ptr=p=>view.getUint32(p,true);
          const nativeView=ptr(ptr(4575808)), body=nativeView && ptr(nativeView+96);
          const flower=body && ptr(body+76);
          if (!flower) return null;
          const canvas=Module.canvas, w=120, h=120;
          const pixels=canvas.getContext('2d').getImageData(
            (canvas.width-w)/2,(canvas.height-h)/2,w,h).data;
          let stripe=0;
          for (let y=60;y<h;y++) {
            let run=0;
            for (let x=0;x<w;x++) {
              const i=(y*w+x)*4;
              if (pixels[i]>=50 && pixels[i]<=100 && pixels[i+1]>=185 &&
                  pixels[i+2]>=200 && pixels[i+2]>pixels[i+1] && pixels[i+3]>240)
                stripe=Math.max(stripe,++run);
              else run=0;
            }
          }
          return {mana:heap[flower+144],stripe};
        });
        if (value?.mana>=6 && value.stripe>=4) return value;
      }
      assert.fail('No native mana byte and blue bar after Magic Leaf began regenerating');
    },
  });
  assert.deepEqual(proof.errors,[]);
  assert.equal(proof.continuedNetworkRequests,0);
});
