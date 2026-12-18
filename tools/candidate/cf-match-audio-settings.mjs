import { readNativeUi } from '../client/native-ui.mjs';

// Original drawn text and real mouse events only. No setting bytes, gain
// values, client memory or defaults are written by this inspection.
export async function inspectCfMatchAudioSettings(page) {
  const waits=async(predicate,why)=>{
    const end=Date.now()+6000;
    while(Date.now()<end) {
      const actual=await readNativeUi(page,450);
      const result=predicate(actual);
      if(result)return result;
      await page.waitForTimeout(55);
    }
    throw Error(why+': '+(await readNativeUi(page)).map(r=>r.text).slice(-18));
  };
  const choose=(name)=>waits(a=>a.find(r=>r.text===name&&r.x>=0&&r.y>=0),'Missing native in-match '+name);
  await page.mouse.click(26,26);
  await choose('Settings');
  await waits(a=>a.find(r=>r.text==='Game'&&r.x>65),'Settings panel did not open');
  const tabs=['Game','Graphics','Controls','Credits'];
  const visible=await waits(a=>tabs.every(t=>a.some(r=>r.text===t))&&a,'Native settings tabs not painted');
  const observed=new Set(visible.map(r=>r.text));
  for(const [tab,label] of [['Controls','Keyboard movement'],['Graphics','Show damage numbers'],
                            ['Credits','Made by Matheus Valadares'],['Game','Automatic']]) {
    const next=await choose(tab);
    await page.mouse.click(next.x,next.y);
    await choose(label);
    for(const item of await readNativeUi(page))observed.add(item.text);
  }
  await page.keyboard.press('Escape');
  await page.waitForTimeout(600);
  if((await readNativeUi(page)).some(r=>r.text==='Settings'))await page.mouse.click(1254,26);
  await waits(a=>!a.some(r=>r.text==='Settings'),'Settings panel did not close before combat');
  return {tabs:tabs.filter(t=>observed.has(t)),
    audioTab:observed.has('Audio'),
    volume:observed.has('Sound volume')||observed.has('Volume'),
    damageNumbers:observed.has('Show damage numbers')};
}
