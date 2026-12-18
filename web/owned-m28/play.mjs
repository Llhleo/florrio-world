const $=id=>document.getElementById(id);
const arena=$('arena'), ctx=arena.getContext('2d'), stick=$('stick'), status=$('status');
let state,self,joining=false,ready=false,inputBusy=false,stateBusy=false,stopped=false,attack=false,attackPointer=null;
let width,height,scale=1,joy={id:null,x:0,y:0,dx:0,dy:0};
const down=new Set();
const smooth=new Map(), active=new Set();
const directions=['w','a','s','d','arrowup','arrowleft','arrowdown','arrowright',' '];
const mapStyle={
  garden:['Garden','#456d43','#2e533d','#62865b'],desert:['Desert','#987644','#66502c','#aa8b5f'],
  ocean:['Ocean','#3d7386','#2c5262','#6ba4a8'],jungle:['Jungle','#355749','#23433b','#598473'],
  sewers:['Sewers','#435952','#253a35','#5d746b'],ant_hell:['Ant Hell','#725047','#503731','#926b53'],
  factory:['Factory','#4e505c','#333442','#787887'],
};
const mapLook=()=>mapStyle[state?.map]??mapStyle.garden;
const palette=['#87bd73','#a5dae6','#c1b2f3','#e9c76c','#ff8a77','#c4e694','#ef85b9','#d36de8','#f6c75a'];
function resize(){
  width=innerWidth;height=innerHeight;
  const dpr=Math.min(devicePixelRatio||1,2);
  arena.width=Math.round(width*dpr);arena.height=Math.round(height*dpr);ctx.setTransform(dpr,0,0,dpr,0,0);
  scale=Math.min(1.05,Math.max(.52,height/730));
}
addEventListener('resize',resize);resize();

const request=async(url,body)=>{
  const controller=new AbortController();
  const timer=setTimeout(()=>controller.abort(),4000);
  try{
    const response=await fetch(url,{cache:'no-store',...body===undefined?{}:{method:'POST',
      headers:{'Content-Type':'application/json'},body:JSON.stringify(body)},signal:controller.signal});
    const data=await response.json();
    if(!response.ok)throw Error(data.error||'请求失败');
    return data;
  }finally{clearTimeout(timer);}
};
function resetInput(){down.clear();attack=false;attackPointer=null;joy={id:null,x:0,y:0,dx:0,dy:0};positionStick();}
function positionStick(){
  stick.style.setProperty('--dx',joy.dx+'px');stick.style.setProperty('--dy',joy.dy+'px');
}
function me(){return state?.players.find(p=>p.id===self);}
function activePlayer(){
  const player=me();
  return ready&&player?.phase==='alive'?player:null;
}
function viewStatus() {
  const p=me();
  if(!p) return;
  $('gate').hidden=p.phase==='alive';
  $('health').hidden=false;$('controls').hidden=p.phase!=='alive';
  $('player').textContent='Bloom_'+p.id;
  $('hp').max=Math.max(p.maxHp??100,1);$('hp').value=Math.max(p.hp??0,0);
  status.textContent=p.phase==='alive'?mapLook()[0]+' · '+state.players.filter(q=>q.phase==='alive').length+' 人'+
    (p.charging?' · 传送充能中':''):
    p.phase==='dead'?'已倒下 · 可重生':'生成中';
  status.dataset.phase=p.phase;status.dataset.map=state.map;
  status.dataset.tick=String(state.tick);
  if(p.phase==='alive'){status.dataset.x=String(p.x);status.dataset.y=String(p.y);}
  $('ready').textContent=p.phase==='dead'?'重生':'访客进入';
}
async function pull(){
  if(!ready||stopped||document.hidden||stateBusy)return;
  stateBusy=true;
  try{
    const previous=state?.map;
    state=await request('/api/state');
    if(previous&&previous!==state.map) {smooth.clear(); resetInput();}
    viewStatus();
  }
  catch(e){status.textContent='连接中断 · '+e.message;if(e.message==='Join the local room first'){
    ready=false;state=undefined;$('gate').hidden=false;$('controls').hidden=true;$('notice').textContent='本地房间已超时，请重新进入。';
  }}finally{stateBusy=false;}
}
function vector(){
  const x=Number(down.has('d')||down.has('arrowright'))-Number(down.has('a')||down.has('arrowleft'))+joy.dx/30;
  const y=Number(down.has('s')||down.has('arrowdown'))-Number(down.has('w')||down.has('arrowup'))+joy.dy/30;
  return {angle:Math.atan2(y,x),distance:Math.min(1,Math.hypot(x,y))*260,flags:attack||down.has(' ')?1:0};
}
async function input(){
  if(!activePlayer()||stopped||document.hidden||inputBusy)return;
  inputBusy=true;
  try {await request('/api/input',vector());} catch {} finally {inputBusy=false;}
}
$('ready').addEventListener('click',async()=>{
  if(joining||activePlayer())return;
  joining=true;$('ready').disabled=true;
  try{
    if(me()?.phase==='dead') await request('/api/respawn',{});
    else {const joined=await request('/api/join',{});self=joined.id;ready=true;}
    await pull();
  }catch(e){$('notice').textContent=e.message;}finally{joining=false;$('ready').disabled=false;}
});
setInterval(pull,72);setInterval(input,58);
addEventListener('keydown',event=>{
  const k=event.key.toLowerCase();
  if(activePlayer()&&directions.includes(k)){event.preventDefault();down.add(k);}
});
addEventListener('keyup',e=>down.delete(e.key.toLowerCase()));
addEventListener('blur',resetInput);
addEventListener('pagehide',()=>{stopped=true;resetInput();});
addEventListener('pageshow',()=>{stopped=false;});
document.addEventListener('visibilitychange',resetInput);
stick.addEventListener('pointerdown',e=>{
  if(joy.id!==null)return;
  stick.setPointerCapture(e.pointerId);joy={id:e.pointerId,x:e.clientX,y:e.clientY,dx:0,dy:0};
});
stick.addEventListener('pointermove',e=>{
  if(e.pointerId!==joy.id)return;
  const x=e.clientX-joy.x,y=e.clientY-joy.y,s=Math.min(1,30/(Math.hypot(x,y)||1));
  joy.dx=x*s;joy.dy=y*s;positionStick();
});
for(const type of ['pointerup','pointercancel','lostpointercapture']) stick.addEventListener(type,e=>{
  if(e.pointerId===joy.id){joy={id:null,x:0,y:0,dx:0,dy:0};positionStick();}
});
const action=$('action');
action.addEventListener('pointerdown',e=>{
  if(attackPointer!==null)return;
  attackPointer=e.pointerId;attack=true;action.setPointerCapture(e.pointerId);
});
for(const type of ['pointerup','pointercancel','lostpointercapture']) action.addEventListener(type,e=>{
  if(e.pointerId===attackPointer){attackPointer=null;attack=false;}
});

const disc=(x,y,r,color,stroke)=>{ctx.beginPath();ctx.arc(x,y,r,0,Math.PI*2);ctx.fillStyle=color;ctx.fill();
  if(stroke){ctx.lineWidth=2.5;ctx.strokeStyle=stroke;ctx.stroke();}};
function pos(key,x,y){
  active.add(key);
  let point=smooth.get(key);
  if(!point){point={x,y};smooth.set(key,point);}
  point.x+=(x-point.x)*.32;point.y+=(y-point.y)*.32;return point;
}
function stemField(camera){
  ctx.fillStyle=mapLook()[1];ctx.fillRect(0,0,width,height);
  const grid=50*scale, offsetX=((-camera.x*scale+width/2)%grid+grid)%grid,offsetY=((-camera.y*scale+height/2)%grid+grid)%grid;
  ctx.lineWidth=1;ctx.strokeStyle='#a4bc7235';ctx.beginPath();
  for(let x=offsetX;x<width;x+=grid){ctx.moveTo(x,0);ctx.lineTo(x,height);}
  for(let y=offsetY;y<height;y+=grid){ctx.moveTo(0,y);ctx.lineTo(width,y);}
  ctx.stroke();
  const v=ctx.createRadialGradient(width*.5,height*.54,height*.14,width*.5,height*.54,Math.max(width,height)*.77);
  v.addColorStop(0,'#d3e9a627');v.addColorStop(1,'#142d2d80');ctx.fillStyle=v;ctx.fillRect(0,0,width,height);
}
function paint(){
  active.clear();
  const p=me();
  const camera=p?.phase==='alive'?pos('camera',p.x,p.y):{x:0,y:0};
  stemField(camera);
  ctx.fillStyle=mapLook()[2];ctx.strokeStyle=mapLook()[3];ctx.lineWidth=2;
  for(const wall of state?.walls??[]){
    ctx.beginPath();
    for(let i=0;i<wall.length;i+=2){
      const x=(wall[i]-camera.x)*scale+width/2,y=(wall[i+1]-camera.y)*scale+height/2;
      if(i===0)ctx.moveTo(x,y);else ctx.lineTo(x,y);
    }
    ctx.closePath();ctx.fill();ctx.stroke();
  }
  for(const portal of state?.portals??[]){
    const x=(portal.x-camera.x)*scale+width/2,y=(portal.y-camera.y)*scale+height/2;
    if(x< -100||y< -100||x>width+100||y>height+100)continue;
    const r=96*scale;
    disc(x,y,r,'#e8ef8a38','#e5e898a8');
    ctx.font='600 13px system-ui';ctx.textAlign='center';ctx.fillStyle='#fbf7d5';
    ctx.fillText('→ '+(mapStyle[portal.to]?.[0]??portal.to),x,y+4);
  }
  const entities=state?.entities??[];
  for(const e of entities){
    const q=pos(e.key,e.x,e.y);
    const x=(q.x-camera.x)*scale+width/2,y=(q.y-camera.y)*scale+height/2;
    const r=Math.max(3,Math.min(110,e.r*scale));
    if(x< -r*2||y< -r*2||x>width+r*2||y>height+r*2)continue;
    const shade=palette[e.rank]??palette[0];
    if(e.kind==='player'){
      for(let i=0;i<6;i++){
        const a=i*Math.PI/3;
        disc(x+Math.cos(a)*r*.78,y+Math.sin(a)*r*.78,r*.50,e.owner===self?'#f1d988':'#c7e6a1','#456849');
      }
      disc(x,y,r*.72,'#efbf68','#604633');
      disc(x-r*.23,y-r*.11,Math.max(1,r*.09),'#503e28');disc(x+r*.23,y-r*.11,Math.max(1,r*.09),'#503e28');
      ctx.font='600 13px system-ui';ctx.textAlign='center';ctx.fillStyle='#fff7df';ctx.fillText('Bloom_'+e.owner,x,y+r+15);
    }else if(e.kind==='petal'){
      disc(x,y,r,'#fbefd1','#776a55');disc(x,y,r*.43,shade);
    }else if(e.kind==='mob'){
      disc(x,y,r,'#b7684f','#59392d');disc(x-r*.2,y-r*.1,r*.55,'#d78a63');
      disc(x-r*.22,y+r*.17,r*.12,'#492f2b');disc(x+r*.28,y-r*.17,r*.14,'#492f2b');
      ctx.fillStyle='#252e21';ctx.fillRect(x-r,y+r+4,r*2,5);ctx.fillStyle=shade;
      ctx.fillRect(x-r,y+r+4,r*2*Math.min(1,Math.max(0,e.hp/Math.max(1,e.maxHp))),5);
    }else if(e.kind==='drop'){disc(x,y,r,shade,'#e7d995');}
    else disc(x,y,r,'#e99873','#f5c48b');
  }
  for(const key of smooth.keys())if(!active.has(key))smooth.delete(key);
  requestAnimationFrame(paint);
}
requestAnimationFrame(paint);
