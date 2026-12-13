// Same-origin companion for the existing admin panel. It serves only the
// combined page and known preview actions; the old browser /admin/api route
// stays directly on the legacy admin proxy. No public listener or credentials.
import http from 'node:http';
import { createHmac, randomBytes, timingSafeEqual } from 'node:crypto';
import { once } from 'node:events';
import { readFile } from 'node:fs/promises';
import { pathToFileURL } from 'node:url';

const authCookie = 'florr_admin_session';
const hex64 = /^[a-f0-9]{64}$/;
const previewInfo = { build:'cf6185d2', scope:'loopback', productionReady:false };
const panelPath = '/admin/';
const prefix = panelPath + 'preview/';
const verifyAction = Buffer.from('{"action":"catalog"}');
const security = {
  'cache-control':'no-store',
  'content-security-policy':"default-src 'none'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; form-action 'none'; base-uri 'none'",
  'cross-origin-resource-policy':'same-origin',
  'x-content-type-options':'nosniff',
  'referrer-policy':'no-referrer',
};

function canonicalOrigin(value) {
  const url = new URL(value);
  if (value !== url.origin || url.hostname.endsWith('.') ||
      (url.protocol !== 'https:' && !(url.protocol === 'http:' && url.hostname === 'localhost' && url.port)))
    throw new Error('Set the exact public HTTPS admin origin (or localhost HTTP only for local tests)');
  return url;
}

function portNumber(port, zero = false) {
  if (!Number.isInteger(port) || ((port !== 0 || !zero) && (port < 1024 || port > 65535)))
    throw new Error('Expected a non-privileged loopback port');
  return port;
}

function previewLink(input, panelOrigin) {
  if (!input) return null;
  const url = new URL(input);
  if (url.protocol !== 'https:' || url.origin === panelOrigin.origin || url.hostname.endsWith('.') ||
      url.username || url.password || url.search || url.hash)
    throw new Error('Preview link must use separate HTTPS origin without credentials or query');
  return url.href;
}

function cookieFrom(header) {
  if (typeof header !== 'string' || header.length > 4096) return null;
  const matches = header.split(';').map(x=>x.trim()).filter(x=>x.startsWith(authCookie + '='));
  if (matches.length !== 1 || !/^florr_admin_session=\d{1,14}\.[a-f0-9]{32}\.[a-f0-9]{64}$/.test(matches[0])) return null;
  return matches[0];
}

// No request-defined endpoint, forwarding headers, URL, redirect, response
// pass-through or origin rewrite. Caller chooses fixed per-target routes.
function requestLoopback(port, { path, method = 'GET', headers = {}, body, max = 2048 }) {
  return new Promise(resolve => {
    let timer, req, completed = false;
    function finish(response) {
      if (completed) return;
      completed = true;
      clearTimeout(timer);
      req?.destroy();
      resolve(response);
    }
    req = http.request({hostname:'127.0.0.1',port,method,path,agent:false,
      headers:{host:'localhost:' + port,...headers}},res => {
      if (res.statusCode !== 200) return finish({code:res.statusCode});
      let bytes = 0;
      const chunks = [];
      res.on('data',chunk => {
        bytes += chunk.length;
        if (bytes > max) return finish(null);
        chunks.push(chunk);
      });
      res.once('error', () => finish(null));
      res.once('aborted', () => finish(null));
      res.once('end', () => finish({code:200,type:res.headers['content-type'],body:Buffer.concat(chunks)}));
    });
    req.once('error', () => finish(null));
    timer = setTimeout(() => finish(null), 1800);
    req.end(body);
  });
}

function readJson(response) {
  if (response?.code !== 200 || !/^application\/json(?:\s*;|$)/i.test(response.type || ''))
    return null;
  try { return JSON.parse(response.body.toString('utf8')); }
  catch { return null; }
}

async function authorize(legacyPort, cookie) {
  if (!cookie) return 'denied';
  const res = await requestLoopback(legacyPort, {
    method:'POST', path:'/api', max:128 * 1024, body:verifyAction,
    headers:{'content-type':'application/json','content-length':String(verifyAction.length),
      origin:'http://localhost:' + legacyPort, cookie},
  });
  if (res?.code === 401) return 'denied';
  const item = readJson(res);
  return typeof item?.epoch === 'string' && hex64.test(item.epoch) &&
    ['maps','petals','mobs','rarities'].every(field=>Array.isArray(item[field])) ? 'verified' : 'unavailable';
}

async function health(candidatePort) {
  const response = await requestLoopback(candidatePort,{path:'/healthz'});
  if (!response) return {state:'unavailable',limit:null};
  const item = readJson(response);
  if (item?.ok !== true || typeof item.singleGuest!=='boolean' ||
      !Object.entries(previewInfo).every(([field,value])=>item[field] === value))
    return {state:'mismatch',limit:null};
  return {state:'verified',limit:item.singleGuest ? 1 : item.publicMultiplayer===true ? null : 8};
}

async function admissions(candidatePort, token, operation) {
  const check = operation === undefined;
  const method = check ? 'GET' : 'POST';
  const item = readJson(await requestLoopback(candidatePort,{
    path:'/internal/admin/admissions' + (check ? '' : operation ? '/open' : '/close'),
    method,
    headers:{ authorization:'Bearer ' + token, ...(check ? {} : {'content-length':'0'}) },
  }));
  if (item?.ok !== true || typeof item.admissionsOpen !== 'boolean' || (!check && item.admissionsOpen !== operation))
    return null;
  return item.admissionsOpen;
}

// Only stable public IDs cross this boundary. No cookie, guest token or
// path from the browser is forwarded to the game worker.
const publicId = /^preview-[a-f0-9]{24}$/;
const actionBodyLimit = 3800;
const bulkLimit = 100;
async function readAction(req,control=false) {
  const declared = req.headers['content-length'];
  if (req.headersDistinct['content-length']?.length !== 1 || !/^[1-9]\d{0,3}$/.test(declared) ||
      Number(declared)>actionBodyLimit || req.headers['content-type']!=='application/json') return null;
  let count=0;
  const parts=[];
  try {
    req.setTimeout(2400,()=>req.destroy());
    for await (const part of req) {
      count+=part.length;
      if (count>actionBodyLimit) return null;
      parts.push(part);
    }
    if (count!==Number(declared)) return null;
    const data=JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(Buffer.concat(parts)));
    if(control) return validControl(data)?data:null;
    const {ids,fillTalents,...other}=data;
    if (Object.keys(other).length || !Array.isArray(ids) || !ids.length || ids.length>bulkLimit ||
        ids.some(id=>typeof id!=='string'||!publicId.test(id)) || new Set(ids).size!==ids.length ||
        typeof fillTalents!=='boolean') return null;
    return {ids,fillTalents};
  } catch { return null; }
  finally { req.setTimeout(0); }
}
async function playerAction(port,token,unlock,after) {
  const item=readJson(await requestLoopback(port,{
    path:'/internal/admin/players'+(unlock ? '/unlock' : ''),
    method:unlock?'POST':'GET', max:32768,
    headers:{authorization:'Bearer '+token,...(unlock?{'content-length':'0',
      'x-florr-player-ids':unlock.ids.join(','),'x-florr-fill-talents':unlock.fillTalents?'1':'0'}:after?{'x-florr-roster-after':after}:{})},
  }));
  if (!unlock) {
    if (!Array.isArray(item?.players) || item.players.length>129) return null;
    const seen=new Set();
    const result=[];
    for (const p of item.players) {
      if (!p || typeof p.id!=='string' || !publicId.test(p.id) || seen.has(p.id) ||
          typeof p.name!=='string' || !/^[A-Za-z0-9_-]{3,13}$/.test(p.name) ||
          !Number.isInteger(p.level) || p.level<1 || p.level>200 ||
          typeof p.online!=='boolean' || !['ready','queued','unlocked'].includes(p.state)) return null;
      seen.add(p.id);
      result.push({id:p.id,name:p.name,level:p.level,online:p.online,state:p.state});
    }
    const next=item.next??null;
    if (next!==null&&(!validId(next)||(after && next<=after))) return null;
    if (result.some(p=>(after&&p.id<=after)||(next&&p.id>next))) return null;
    return {players:result,next};
  }
  if (!Array.isArray(item?.results) || item.results.length!==unlock.ids.length) return null;
  const results=[];
  for (const [i,row] of item.results.entries()) {
    if (row?.id!==unlock.ids[i] || !['queued','notFound','unavailable'].includes(row.state)) return null;
    results.push({id:row.id,state:row.state});
  }
  return {results};
}

// Project only a closed, typed command set. The new worker never sees admin
// cookies, browser paths, old-server account numbers, or private account tokens.
const integer=(x,min=0,max=0xffffffff)=>Number.isInteger(x)&&x>=min&&x<=max;
const mapId=x=>typeof x==='string' && /^[a-z0-9_-]{1,64}$/i.test(x);
const validId=x=>typeof x==='string' && publicId.test(x);
const digest=x=>typeof x==='string' && hex64.test(x);
const validWorld=x=>typeof x==='string' && /^[1-9]\d{0,19}$/.test(x);
const coord=x=>Number.isFinite(x)&&Math.abs(x)<=1e7;
const rank=x=>integer(x,0,9);
const text=x=>typeof x==='string'&&x.length<=160&&!/[\u0000-\u001f\u007f]/u.test(x);
function validControl(c) {
  if(!c||Array.isArray(c)||typeof c!=='object'||typeof c.action!=='string') return false;
  if(c.action==='catalog') return Object.keys(c).length===1;
  if(!digest(c.epoch)) return false;
  const fields=(...keys)=>Object.keys(c).length===keys.length+2 && keys.every(k=>Object.hasOwn(c,k));
  switch(c.action){
    case 'inventory': return fields('id') && validId(c.id);
    case 'clear-slot': return fields('id','revision','slot') && validId(c.id) &&
      digest(c.revision) && integer(c.slot,0,19);
    case 'set-item': {
      const item=['id','revision','type','rarity','count'];
      return (fields(...item) || (fields(...item,'slot') && integer(c.slot,0,19))) &&
        validId(c.id) && digest(c.revision) && integer(c.type,1,119) && rank(c.rarity) && integer(c.count,0,2097151);
    }
    case 'set-talent-limit': return fields('value','expected') && integer(c.value,399,993) && integer(c.expected,399,993);
    case 'set-drop-multiplier': return fields('value','expected') && integer(c.value,1,2097151) && integer(c.expected,1,2097151);
    case 'set-high-zone-density': return fields('value','expected') && integer(c.value,50,400) && integer(c.expected,50,400);
    case 'broadcast-notice':
      return fields('message','color') && typeof c.color==='string' && /^#[0-9a-f]{6}$/i.test(c.color) &&
        typeof c.message==='string' && c.message.trim().length>0 && Buffer.byteLength(c.message)<=240 &&
        !/[\p{Cc}\p{Cs}\u2028-\u202e\u2066-\u2069]/u.test(c.message);
    case 'list-mobs': return fields('map') && mapId(c.map);
    case 'spawn-mob':
      return (fields('map','type','rarity') || (fields('map','type','rarity','x','y') && coord(c.x) && coord(c.y))) &&
        mapId(c.map) && integer(c.type,1,65535) && rank(c.rarity);
    case 'remove-mobs':
      return fields('map','world','mobs') && mapId(c.map) && validWorld(c.world) &&
        Array.isArray(c.mobs) && c.mobs.length>0 && c.mobs.length<=100 &&
        c.mobs.every(pair=>Array.isArray(pair)&&pair.length===2&&integer(pair[0])&&integer(pair[1],1)) &&
        new Set(c.mobs.map(pair=>pair.join(':'))).size===c.mobs.length;
    default: return false;
  }
}

function controlResponse(c,raw) {
  if(!raw || typeof raw!=='object') return null;
  if(['stale','cooldown','invalid','unavailable','occupied','online','queued','notFound','ownership','locked'].includes(raw.error))
    return {error:raw.error};
  const check=ok=>{if(!ok) throw Error('Invalid candidate response');};
  const definition=({id,name,sid,rarities})=>{
    check(integer(id,1,65535) && text(name) && text(sid) && Array.isArray(rarities) &&
       rarities.length<=10 && rarities.every(rank));
    return {id,name,sid,rarities};
  };
  const mob=({slot,generation,type,rarity,x,y,source,sid,name,area,bx,by})=>{
    check(integer(slot) && integer(generation,1) && integer(type,0,65535) && rank(rarity) && coord(x) && coord(y) &&
      ['admin','natural','other'].includes(source) && text(sid) && text(name) && text(area) && coord(bx) && coord(by));
    return {slot,generation,type,rarity,x,y,source,sid,name,area,bx,by};
  };
  try{
    switch(c.action){
      case 'catalog': {
        const {epoch,drop,tp,highZoneDensityPercent,maps,worlds,rarities,mobs,petals}=raw;
        // During a rolling upgrade an older gateway may omit this control.
        check(digest(epoch)&&integer(drop,1,2097151)&&integer(tp,399,993)&&
          (highZoneDensityPercent===undefined||integer(highZoneDensityPercent,50,400))&&
          Array.isArray(maps)&&maps.length<=256&&maps.every(mapId)&&
          Array.isArray(worlds)&&worlds.length<=maps.length&&
          Array.isArray(rarities)&&rarities.length<=10&&rarities.every(text) &&
          Array.isArray(mobs)&&mobs.length<=500&&Array.isArray(petals)&&petals.length<=500);
        return {epoch,drop,tp,highZoneDensityPercent,maps,rarities,mobs:mobs.map(definition),petals:petals.map(definition),
          worlds:worlds.map(w=>{
            check(maps.includes(w.map)&&integer(w.super)&&integer(w.entities)&&Number.isSafeInteger(w.tick)&&w.tick>=0);
            return {map:w.map,super:w.super,tick:w.tick,entities:w.entities};
          })};
      }
      case 'inventory': {
        const {id,revision,online,slots,equipped,items}=raw;
        check(id===c.id&&digest(revision)&&typeof online==='boolean'&&integer(slots,1,10)&&
          Array.isArray(equipped)&&equipped.length<=20&&Array.isArray(items)&&items.length<=1200);
        check(equipped.every(t=>Array.isArray(t)&&t.length===3&&integer(t[0],0,19)&&integer(t[1],1,119)&&rank(t[2])));
        check(items.every(t=>Array.isArray(t)&&t.length===3&&integer(t[0],1,119)&&rank(t[1])&&integer(t[2],1,2097151)));
        return {id,revision,online,slots,equipped,items};
      }
      case 'set-item':
      case 'clear-slot': return raw.ok===true ? {ok:true} : null;
      case 'set-high-zone-density':
      case 'set-drop-multiplier':
      case 'set-talent-limit': return raw.value===c.value ? {value:c.value} : null;
      case 'list-mobs':
        check((raw.world===null||validWorld(raw.world))&&Array.isArray(raw.mobs)&&raw.mobs.length<=20000);
        return {world:raw.world,mobs:raw.mobs.map(mob)};
      case 'spawn-mob': return {mob:mob(raw.mob)};
      case 'remove-mobs': return integer(raw.removed,0,c.mobs.length) ? {removed:raw.removed} : null;
      case 'broadcast-notice': return integer(raw.recipients) ? {recipients:raw.recipients} : null;
    }
  }catch{return null;}
  return null;
}
async function controlAction(port,token,c) {
  // The worker accepts empty bodies only; escape Unicode into bounded ASCII
  // JSON rather than copying arbitrary text to a loopback request header.
  const payload=JSON.stringify(c).replace(/[^\x20-\x7e]/g,ch=>'\\u'+ch.charCodeAt(0).toString(16).padStart(4,'0'));
  if(payload.length>3400) return {error:'invalid'};
  return controlResponse(c,readJson(await requestLoopback(port,{
    method:'POST',path:'/internal/admin/control',max:c.action==='list-mobs'?6*1024*1024:128*1024,
    headers:{authorization:'Bearer '+token,'content-length':'0','x-florr-control':payload},
  })));
}

function decorate(raw, section) {
  const selector = /\bid\s*=\s*["']workspace["']/i;
  const nav = /\bid\s*=\s*["']workspace-nav["']/i;
  if (!selector.test(raw) || !nav.test(raw) || raw.includes('admin-instance-switch') ||
      raw.split('<main>').length !== 2 || raw.split('</main>').length !== 2) return null;
  const attach = '<link rel="stylesheet" href="server-switch.css"><script defer src="server-switch.js"></script>';
  const index = raw.indexOf('<main>');
  return raw.slice(0,index) + attach + section + raw.slice(index);
}

export async function startCombinedAdmin({ origin, legacyPort, candidatePort, adminToken, candidateUrl, port = 0 } = {}) {
  const external = canonicalOrigin(origin);
  const publicCandidateUrl = previewLink(candidateUrl,external);
  for (const v of [legacyPort,candidatePort]) portNumber(v);
  portNumber(port,true);
  if (legacyPort === candidatePort || port === legacyPort || port === candidatePort)
    throw new Error('Legacy, candidate and companion must have separate ports');
  if (adminToken !== undefined && (typeof adminToken !== 'string' || !hex64.test(adminToken)))
    throw new Error('Invalid candidate admission token format');
  const csrfKey = randomBytes(32);
  const csrf = cookie => createHmac('sha256',csrfKey).update(cookie).digest('hex');
  function validCsrf(cookie, value) {
    return typeof value === 'string' && hex64.test(value) && timingSafeEqual(Buffer.from(value),Buffer.from(csrf(cookie)));
  }
  const [section,css,js] = await Promise.all(['admin-preview-section.html','admin-server-switch.css','admin-server-switch.js']
    .map(file=>readFile(new URL('../../web/' + file,import.meta.url),'utf8')));
  const assets = new Map([
    [panelPath + 'server-switch.css',['text/css; charset=utf-8',css]],
    [panelPath + 'server-switch.js',['text/javascript; charset=utf-8',js]],
  ]);
  const actions = new Map([[prefix + 'admissions/open',true],[prefix + 'admissions/close',false]]);
  const server = http.createServer({maxHeaderSize:8192,requestTimeout:5000,headersTimeout:5000}, async (req,res) => {
    const send = (code,body = '',type = 'text/plain; charset=utf-8') => {
      res.writeHead(code,{...security,'content-type':type,'content-length':Buffer.byteLength(body)});
      res.end(req.method === 'HEAD' ? undefined : body);
    };
    const json = (code,value) => send(code,JSON.stringify(value),'application/json; charset=utf-8');
    const site = req.headers['sec-fetch-site'];
    const sentOrigin = req.headers.origin;
    // Following a link from chat is allowed to reach the inert login page.
    // Account status and mutations retain the same-origin fetch policy.
    const panelNavigation=req.url === panelPath && ['GET','HEAD'].includes(req.method);
    if (req.headersDistinct.host?.length !== 1 || req.headers.host !== external.host ||
        (sentOrigin !== undefined && sentOrigin !== origin) || req.headersDistinct.origin?.length > 1 ||
        (!panelNavigation && site !== undefined && site !== 'same-origin' && site !== 'none')) return send(403);
    if (panelNavigation) {
      const result = await requestLoopback(legacyPort,{path:'/',max:512 * 1024});
      const page = result?.code === 200 && /^text\/html(?:\s*;|$)/i.test(result.type || '') &&
        decorate(result.body.toString('utf8'),section);
      return page ? send(200,page,'text/html; charset=utf-8')
        : send(503,'管理入口无法组合，请检查旧版面板连接。');
    }
    if (assets.has(req.url) && ['GET','HEAD'].includes(req.method)) {
      const [type,body] = assets.get(req.url);
      return send(200,body,type);
    }
    const status = req.method === 'GET' && req.url === prefix + 'status';
    const roster=req.method==='GET' && req.url===prefix+'players';
    const unlock=req.method==='POST' && req.url===prefix+'players/unlock';
    const control=req.method==='POST' && req.url===prefix+'control';
    const mutate=req.method==='POST' && (actions.has(req.url)||unlock||control);
    if (!(status || roster || mutate)) return send(404);
    if (req.headers['transfer-encoding'] ||
        (!unlock && !control && req.headers['content-length'] !== undefined && req.headers['content-length'] !== '0'))
      return send(400);
    const cookie = cookieFrom(req.headers.cookie);
    if (!cookie) return json(401,{state:'denied'});
    if (mutate && (sentOrigin !== origin || site === 'none' || !validCsrf(cookie,req.headers['x-florr-instance-csrf'])))
      return send(403);
    const authorized = await authorize(legacyPort,cookie);
    if (authorized !== 'verified') return json(authorized === 'denied' ? 401 : 503,{state:authorized});
    if (roster || unlock) {
      if (!adminToken) return json(503,{state:'unavailable'});
      const after=roster ? req.headers['x-florr-roster-after'] : undefined;
      if (after!==undefined && !validId(after)) return json(400,{state:'invalid'});
      const selection=unlock ? await readAction(req) : undefined;
      if (unlock && !selection) return json(400,{state:'invalid'});
      const data=await playerAction(candidatePort,adminToken,selection,after);
      return data ? json(200,roster ? {...data,csrf:csrf(cookie)} : data) : json(503,{state:'unavailable'});
    }
    const {state:live,limit} = await health(candidatePort);
    if (mutate) {
      if (live !== 'verified' || !adminToken) return json(503,{state:'unavailable'});
      if (control) {
        const command=await readAction(req,true);
        if(!command) return json(400,{error:'invalid'});
        const result=await controlAction(candidatePort,adminToken,command);
        if(!result) return json(503,{error:'unavailable'});
        return json(!result.error?200:result.error==='invalid'?400:result.error==='cooldown'?429:
          result.error==='unavailable'?503:409,result);
      }
      const open = await admissions(candidatePort,adminToken,actions.get(req.url));
      return open === null ? json(503,{state:'unavailable'}) : json(200,{state:'available',open});
    }
    const open = live === 'verified' && adminToken ? await admissions(candidatePort,adminToken) : null;
    return json(200,{state:live,build:previewInfo.build,limit,url:live === 'verified' ? publicCandidateUrl : null,
      admission: open === null ? {state:adminToken ? 'unavailable' : 'unconfigured'}
        : {state:'available',open,csrf:csrf(cookie)}});
  });
  server.maxConnections = 24;
  server.listen(port,'127.0.0.1');
  await once(server,'listening');
  const bound = server.address().port;
  return { loopbackPort:bound, close:() => new Promise(resolve => {
    server.close(resolve);
    server.closeAllConnections();
  }) };
}

if (process.argv[1] && pathToFileURL(process.argv[1]).href === import.meta.url) {
  try {
    const service = await startCombinedAdmin({
      origin:process.env.WORLD_COMBINED_ADMIN_ORIGIN,
      legacyPort:Number(process.env.WORLD_COMBINED_ADMIN_LEGACY_PORT),
      candidatePort:Number(process.env.WORLD_COMBINED_ADMIN_CANDIDATE_PORT),
      port:Number(process.env.WORLD_COMBINED_ADMIN_PORT ?? 17980),
      candidateUrl:process.env.WORLD_COMBINED_ADMIN_CANDIDATE_URL,
      adminToken:process.env.FLORR_CANDIDATE_ADMIN_TOKEN,
    });
    console.log('Combined admin companion bound to loopback port ' + service.loopbackPort);
    process.once('SIGINT',service.close);
    process.once('SIGTERM',service.close);
  } catch (error) {
    console.error(error.message);
    process.exitCode = 1;
  }
}
