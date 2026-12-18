// QA-only instrumentation. The original routing and destination are
// unchanged; tap the source of each real-time destination connection after
// the client's output gain. Offline fingerprint/decode probes are not sound.
export function installNativeAudioObserver() {
  const live=globalThis.AudioContext||globalThis.webkitAudioContext;
  const state=Object.create(null);
  const taps=new Map(), tapped=new WeakMap(), media=new WeakSet();
  let phase='title';
  const counters=()=>state[phase]??=( {
    gestures:0, activeGesture:false, created:0, resumes:0, decodes:0,
    playbackStarts:0, mediaStarts:0, outputLinks:0, pipeFaults:0,
    blocks:0, samples:0, sumSquares:0, peak:0, above60dBFS:0,
  });
  const nativeConnect=AudioNode.prototype.connect, nativeDisconnect=AudioNode.prototype.disconnect;
  for(const key of ['AudioContext','webkitAudioContext']) if(globalThis[key]) {
    const Base=globalThis[key];
    globalThis[key]=new Proxy(Base,{
      construct(target,args,newTarget) {
        const instance=Reflect.construct(target,args,newTarget);
        ++counters().created;
        return instance;
      },
    });
  }
  const isLive=context=>!!live && context instanceof live;
  function wrap(proto,key,counter,predicate){
    const original=proto?.[key];
    if(typeof original!=='function')return;
    proto[key]=function(...args){
      if(predicate(this))++counters()[counter];
      return Reflect.apply(original,this,args);
    };
  }
  wrap(live?.prototype,'resume','resumes',isLive);
  wrap(BaseAudioContext.prototype,'decodeAudioData','decodes',isLive);
  for(const kind of [AudioBufferSourceNode,OscillatorNode,globalThis.ConstantSourceNode]) {
    if(!kind)continue;
    // AudioBufferSourceNode, OscillatorNode and ConstantSourceNode can share
    // a base implementation. Assign one observer per concrete prototype.
    wrap(kind.prototype,'start','playbackStarts',node=>isLive(node.context));
  }
  wrap(HTMLMediaElement.prototype,'play','mediaStarts',()=>true);
  const observeMedia=element=>{
    if(!element || !('paused' in element) || media.has(element))return;
    media.add(element);
    ++counters().mediaStarts; // The event also covers native autoplay.
  };
  document.addEventListener('playing',e=>observeMedia(e.target),true);
  if(globalThis.Audio) {
    const NativeAudio=globalThis.Audio;
    globalThis.Audio=new Proxy(NativeAudio,{
      construct(target,args,newTarget) {
        const element=Reflect.construct(target,args,newTarget);
        element.addEventListener('playing',()=>observeMedia(element));
        return element;
      },
    });
  }
  AudioNode.prototype.connect=function(destination,...ports) {
    const connected=Reflect.apply(nativeConnect,this,[destination,...ports]);
    const context=this.context;
    if(!isLive(context)||destination!==context.destination)return connected;
    ++counters().outputLinks;
    try {
      let tap=taps.get(context);
      if(!tap) {
        if(taps.size>=8)throw Error('too many audio contexts');
        const analyzer=context.createAnalyser();analyzer.fftSize=1024;
        tap={analyzer,data:new Float32Array(analyzer.fftSize)};
        taps.set(context,tap);
      }
      const port=ports[0]??0;
      const portsSeen=tapped.get(this)??new Set();
      if(!portsSeen.has(port)) {
        Reflect.apply(nativeConnect,this,[tap.analyzer,port,0]);
        portsSeen.add(port);
        tapped.set(this,portsSeen);
      }
    } catch {++counters().pipeFaults;}
    return connected;
  };
  AudioNode.prototype.disconnect=function(...args) {
    const done=Reflect.apply(nativeDisconnect,this,args);
    const context=this.context;
    const portsSeen=tapped.get(this);
    if(!portsSeen)return done;
    if(!args.length)portsSeen.clear(); // Chromium removed both links.
    else if(typeof args[0]==='number')portsSeen.delete(args[0]);
    else if(isLive(context)&&args[0]===context.destination) {
      const analyzer=taps.get(context)?.analyzer;
      for(const port of args.length>=2?[args[1]]:[...portsSeen]) {
        if(!portsSeen.has(port)||!analyzer)continue;
        try {Reflect.apply(nativeDisconnect,this,[analyzer,port,0]); portsSeen.delete(port);}
        catch {++counters().pipeFaults;}
      }
    }
    return done;
  };
  for(const type of ['pointerdown','keydown'])document.addEventListener(type,event=>{
    if(!event.isTrusted)return;
    ++counters().gestures;
    counters().activeGesture ||= navigator.userActivation.isActive;
  },true);
  setInterval(()=>{
    for(const [context,tap] of taps) {
      if(context.state!=='running')continue;
      tap.analyzer.getFloatTimeDomainData(tap.data);
      const c=counters();
      ++c.blocks;
      for(const sample of tap.data) {
        if(!Number.isFinite(sample)){++c.pipeFaults;continue;}
        ++c.samples;
        const absolute=Math.abs(sample);
        c.peak=Math.max(c.peak,absolute);c.sumSquares+=sample*sample;
        if(absolute>=.001)++c.above60dBFS; // amplitude at or above -60 dBFS
      }
    }
  },16);
  window.__cfMatchAudio={
    setPhase(name){phase=name;counters();},
    report(){return Object.fromEntries(Object.entries(state).map(([name,c])=>{
      const {sumSquares,...reported}=c;
      return [name,{...reported,rms:c.samples?Math.sqrt(sumSquares/c.samples):null}];
    }));},
  };
}
