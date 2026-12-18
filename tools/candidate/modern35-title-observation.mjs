// Passive observation of the unmodified stock runtime's output. Only a handful
// of title UI labels are retained; no user inputs, storage or network payloads.
export function observeStockTitle() {
  const keys=new Set(['Settings','Game','Graphics','Controls','Credits','Audio','Sound volume',
    'Automatic','Keyboard movement','Made by Matheus Valadares','Quality','Show damage numbers']);
  const labels=Object.create(null);
  const calls={liveDecode:0,liveGraphConnections:0,liveBufferStarts:0,mediaPlay:0};
  window.titleAudit={labels,calls};
  const original=CanvasRenderingContext2D.prototype.fillText;
  CanvasRenderingContext2D.prototype.fillText=function(text,x,y,...rest) {
    const result=Reflect.apply(original,this,[text,x,y,...rest]);
    if(this.canvas.id==='canvas' && keys.has(text)) {
      const p=new DOMPoint(x,y).matrixTransform(this.getTransform());
      labels[text]={x:p.x,y:p.y};
    }
    return result;
  };
  const count=(prototype,method,key,realTimeOnly=true)=>{
    const original=prototype[method];
    prototype[method]=function(...args){
      const result=Reflect.apply(original,this,args);
      if(!realTimeOnly || this instanceof AudioContext || this.context instanceof AudioContext) ++calls[key];
      return result;
    };
  };
  count(BaseAudioContext.prototype,'decodeAudioData','liveDecode');
  count(AudioNode.prototype,'connect','liveGraphConnections');
  count(AudioBufferSourceNode.prototype,'start','liveBufferStarts');
  count(HTMLMediaElement.prototype,'play','mediaPlay',false);
}

// Scope: default desktop viewport and a disposable local guest, BEFORE a real
// authenticated world. No synthetic account/world response is supplied.
export async function inspectConnectingMenu(page) {
  // Poll outside the page so this test never needs CSP unsafe-eval.
  const wait=async(predicate,arg)=>{
    const until=Date.now()+8000;
    while(Date.now()<until) {
      if(await page.evaluate(predicate,arg))return;
      await page.waitForTimeout(50);
    }
    throw Error('Expected native menu state was not painted');
  };
  await wait(()=>window.sawConnecting===true);
  // Upper-left gear in the pinned 1280×900 client.
  await page.mouse.click(26,26);
  // Wait for the sliding panel to finish moving before locating its tabs.
  await wait(()=>window.titleAudit.labels.Game?.x>65);
  const tabs=['Game','Graphics','Controls','Credits'];
  for(const [tab,content] of [['Controls','Keyboard movement'],['Credits','Made by Matheus Valadares'],['Game','Automatic']]) {
    const loc=await page.evaluate(t=>window.titleAudit.labels[t],tab);
    await page.mouse.click(loc.x,loc.y-3);
    await wait(t=>Object.hasOwn(window.titleAudit.labels,t),content);
  }
  return page.evaluate(tabs=>({
    tabs:tabs.filter(t=>Object.hasOwn(window.titleAudit.labels,t)),
    audioTabPainted:Object.hasOwn(window.titleAudit.labels,'Audio'),
    controlsPainted:Object.hasOwn(window.titleAudit.labels,'Keyboard movement'),
    creditsPainted:Object.hasOwn(window.titleAudit.labels,'Made by Matheus Valadares'),
    ...window.titleAudit.calls,
    inGamePlaybackVerified:false,
  }),tabs);
}
