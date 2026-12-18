// Local-only host for user-owned m28-owned-v1. No official client/session
// bridge, external calls, settings import, saves, or production route.
import { createServer } from 'node:http';
import { spawn } from 'node:child_process';
import { randomBytes } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { createInterface } from 'node:readline';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
const root=fileURLToPath(new URL('../../',import.meta.url));
const media=new Map([
  ['/',['text/html; charset=utf-8','index.html']],
  ['/play.mjs',['text/javascript; charset=utf-8','play.mjs']],
  ['/play.css',['text/css; charset=utf-8','play.css']],
].map(([route,[type,file]])=>[route,[type,readFileSync(path.join(root,'web/owned-m28',file))]]));
const maxPlayers=8, idleLimit=20000;
const keysOk=(body,want)=>body && Object.getPrototypeOf(body)===Object.prototype &&
  Object.keys(body).length===want.length && want.every(k=>Object.hasOwn(body,k));
function payload(req) {
  if(req.headers['content-type']!=='application/json') return Promise.reject(Error('Expected JSON'));
  return new Promise((resolve,reject)=>{
    const chunks=[]; let length=0;
    req.on('data',chunk=>{
      length+=chunk.length;
      if(length>192) reject(Error('Input too long'));
      else chunks.push(chunk);
    });
    req.on('error',reject);
    req.on('end',()=>{
      if(length>192) return;
      try {resolve(JSON.parse(Buffer.concat(chunks).toString('utf8')));}
      catch(e){reject(e);}
    });
  });
}

// The client's map field is never accepted as an authority decision.
export function projectOwnedZone(snapshot,id) {
  const zone=snapshot.zones.find(m=>m.players.some(p=>p.id===id));
  return {v:1,tick:snapshot.tick,self:id,map:zone?.map??null,
    players:zone?.players??[],entities:zone?.entities??[],
    walls:zone?.walls??[],portals:zone?.portals??[]};
}

export async function startOwnedM28({binary,port=0}={}) {
  if(!binary||!Number.isInteger(port)||port<0||port>65535) throw Error('Expected authority executable and optional TCP port');
  // No user-provided map, catalog, DB or path can enter through HTTP.
  const worker=spawn(path.resolve(binary),[path.join(root,'data/maps/garden.compiled.json'),
    path.join(root,'data/catalog/catalog.json'),path.join(root,'data/maps/index.json')],{stdio:['pipe','pipe','inherit']});
  worker.stdin.on('error',()=>{});
  const readers=createInterface({input:worker.stdout});
  const sessions=new Map();
  let cached={v:1,tick:0,zones:[]};
  let up=false, ready=false, awaiting=false, issueId=1, lastSnapshot=0, timer, server;
  const closed=new Promise(resolve=>worker.once('close',resolve));
  const close=async()=>{
    clearInterval(timer);
    readers.close();
    if(server?.listening) await new Promise(resolve=>{server.close(resolve);server.closeAllConnections();});
    worker.stdin.destroy();
    if(worker.exitCode===null&&worker.signalCode===null) worker.kill();
    await closed;
  };
  try {
    await new Promise((resolve,reject)=>{
      const deadline=setTimeout(()=>reject(Error('Owned authority startup timeout')),25000);
      const failed=()=>{clearTimeout(deadline);reject(Error('Owned authority exited before initialization'));};
      worker.once('error',failed);
      worker.once('close',failed);
      readers.on('line',row=>{
        try {
          if(row.length>512*1024) throw Error('Authority state exceeds local limit');
          const frame=JSON.parse(row);
          if(frame.v!==1) throw Error('Unexpected authority protocol version');
          if(!ready) {
            if(frame.ready!==true) throw Error('Invalid authority startup');
            clearTimeout(deadline); up=ready=true; lastSnapshot=Date.now(); resolve(); return;
          }
          if(!Number.isSafeInteger(frame.tick)||frame.tick<=cached.tick||
             !Array.isArray(frame.zones)||frame.zones.length>maxPlayers||
             frame.zones.some(z=>!(/^[a-z_]+$/.test(z.map))||
               !Array.isArray(z.players)||z.players.length>maxPlayers||
               !Array.isArray(z.entities)||z.entities.length>140||
               !Array.isArray(z.walls)||z.walls.length>48||
               !Array.isArray(z.portals)||z.portals.length>32))
            throw Error('Invalid authority state');
          awaiting=false;cached=frame;lastSnapshot=Date.now();
        } catch(error) {up=false;worker.kill();if(!ready){clearTimeout(deadline);reject(error);}}
      });
    });
    worker.once('close',()=>{up=false;});
    const send=line=>{if(up)worker.stdin.write(line+'\n');};
    timer=setInterval(()=>{
      const now=Date.now();
      if(!up || now-lastSnapshot>4000) {up=false;return;}
      for(const [token,s] of sessions) {
        if(now-s.seen>idleLimit) {sessions.delete(token);send('leave '+s.id);continue;}
        if(s.controls && now-s.lastInput>600){s.controls=false;send('input '+s.id+' 0 0 0');}
      }
      // A slow native worker never builds a backlog of pending simulation ticks.
      if(!awaiting){awaiting=true;send('tick');}
    },50);
    server=createServer(async(req,res)=>{
      const json=(status,value)=>res.writeHead(status,{'Content-Type':'application/json','Cache-Control':'no-store',
        'X-Content-Type-Options':'nosniff'}).end(JSON.stringify(value));
      const host='127.0.0.1:'+server.address().port;
      if(req.headers.host!==host) return json(421,{error:'Loopback only'});
      const origin='http://'+host;
      const route=req.url;
      if(req.method==='GET'&&media.has(route)) {
        const [type,bytes]=media.get(route);
        return res.writeHead(200,{'Content-Type':type,'Cache-Control':'no-store','X-Content-Type-Options':'nosniff',
          'Content-Security-Policy':"default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'"}).end(bytes);
      }
      if(route==='/api/health'&&req.method==='GET') return json(up?200:503,{protocol:'m28-owned-v1',ready:up,save:'ephemeral'});
      if(!up) return json(503,{error:'Local authority unavailable'});
      const token=/(?:^|; )m28_owned=([0-9a-f]{48})(?:;|$)/.exec(req.headers.cookie??'')?.[1];
      let session=sessions.get(token);
      if(route==='/api/state'&&req.method==='GET') {
        if(!session)return json(401,{error:'Join the local room first'});
        session.seen=Date.now();
        return json(200,projectOwnedZone(cached,session.id));
      }
      if(req.method!=='POST'||!['/api/join','/api/input','/api/respawn'].includes(route)) return json(404,{error:'Not found'});
      if(req.headers.origin!==origin) return json(403,{error:'Wrong origin'});
      try {
        const body=await payload(req), now=Date.now();
        if(route==='/api/join'&&keysOk(body,[])) {
          if(!session) {
            if(sessions.size>=maxPlayers) return json(409,{error:'Local room full'});
            if(issueId>1e9) return json(503,{error:'Local room id limit'});
            const newToken=randomBytes(24).toString('hex');
            session={id:issueId++,seen:now,lastInput:0,controls:false};
            sessions.set(newToken,session);
            send('join '+session.id);
            res.setHeader('Set-Cookie','m28_owned='+newToken+'; Path=/api; HttpOnly; SameSite=Strict');
          }
          return json(200,{id:session.id,protocol:'m28-owned-v1'});
        }
        if(!session) return json(401,{error:'Join the local room first'});
        if(route==='/api/input'&&keysOk(body,['angle','distance','flags'])&&
           Number.isFinite(body.angle)&&Math.abs(body.angle)<=Math.PI&&
           Number.isFinite(body.distance)&&body.distance>=0&&body.distance<=512&&
           Number.isInteger(body.flags)&&body.flags>=0&&body.flags<=3) {
          if(now-session.lastInput<26) return json(429,{error:'Input rate limited'});
          session.seen=session.lastInput=now;session.controls=true;
          send('input '+session.id+' '+body.angle+' '+body.distance+' '+body.flags);
          return json(200,{accepted:true});
        }
        if(route==='/api/respawn'&&keysOk(body,[])) {
          if(!projectOwnedZone(cached,session.id).players.some(p=>p.id===session.id&&p.phase==='dead'))return json(409,{error:'Not dead'});
          session.seen=now;send('respawn '+session.id);return json(200,{accepted:true});
        }
        return json(400,{error:'Invalid request'});
      } catch {return json(400,{error:'Invalid bounded JSON'});}
    });
    server.requestTimeout=5000;server.headersTimeout=3000;server.maxConnections=48;
    await new Promise((resolve,reject)=>{server.once('error',reject);server.listen(port,'127.0.0.1',resolve);});
    return {url:'http://127.0.0.1:'+server.address().port,close};
  } catch(error) {await close();throw error;}
}

if(process.argv[1]&&pathToFileURL(path.resolve(process.argv[1])).href===import.meta.url) {
  try {
    const [, , binary, port, ...extra]=process.argv;
    if(!binary||extra.length) throw Error('Usage: node tools/owned-m28/serve.mjs BUILT_AUTHORITY [PORT]');
    const host=await startOwnedM28({binary,port:port===undefined?0:Number(port)});
    console.log('Owned m28 local lab: '+host.url);
    const stop=()=>{void host.close();};
    process.once('SIGINT',stop);process.once('SIGTERM',stop);
  } catch(error) {console.error(error.message);process.exitCode=1;}
}
