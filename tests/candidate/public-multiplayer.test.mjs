import assert from 'node:assert/strict';
import { createHash, randomBytes } from 'node:crypto';
import { once } from 'node:events';
import { chmod, mkdir, mkdtemp, readdir, rm } from 'node:fs/promises';
import http from 'node:http';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import test from 'node:test';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';
import { createPrivateBetaEdge } from '../../tools/candidate/private-beta.mjs';

const assets=process.env.WORLD_CANDIDATE_ASSETS,binary=process.env.WORLD_CANDIDATE_GATEWAY_BINARY;
const host='m28.xn--0iv.gay',origin='https://'+host;
const guestIdentity=()=>{
  const token='cf6-'+randomBytes(32).toString('hex');
  return {token,digest:createHash('sha256').update(token).digest('hex')};
};

async function fixture(directory,digest,DatabaseSync) {
  await mkdir(directory,{mode:0o700});
  const file=join(directory,'cf6185d2-preview.sqlite3');
  const db=new DatabaseSync(file);
  try {
    db.exec('PRAGMA application_id=1128679504; PRAGMA user_version=1;'+
      'CREATE TABLE cf_preview_guest(slot INTEGER PRIMARY KEY,digest TEXT NOT NULL,actor BLOB)');
    db.prepare('INSERT INTO cf_preview_guest(slot,digest) VALUES(1,?)').run(digest);
  } finally { db.close(); }
  await chmod(file,0o600);
}

function upgrade(port) {
  return new Promise((resolve,reject)=>{
    // The edge and the authority always listen on loopback; no external
    // traffic or real guest identity is used by this test.
    const req=http.get({host:'127.0.0.1',port,path:'/world/socket/world-map-0',agent:false,
      headers:{Host:host,Origin:origin,Connection:'Upgrade',Upgrade:'websocket',
        'Sec-WebSocket-Version':'13','Sec-WebSocket-Key':randomBytes(16).toString('base64')}});
    req.once('error',reject);
    req.once('response',res=>{res.resume();resolve({status:res.statusCode});});
    req.once('upgrade',(res,socket)=>resolve({status:res.statusCode,socket}));
    req.setTimeout(5000,()=>req.destroy(new Error('Loopback admission timed out')));
  });
}

// Send one standard masked binary greeting and wait for the candidate's
// identity reply. An HTTP 101 on its own is not evidence of a guest login.
async function hello(socket,token='') {
  const body=Buffer.concat([Buffer.from([48]),Buffer.from(
    ['1-dbd70a553b6bda0a9a40426b3809296750122561',token,
      'cf6185d2dc13ee53eb001bc77cf608c2106c6e61',''].join('\0'))]);
  const mask=randomBytes(4);
  const header=body.length<126 ? Buffer.from([0x82,0x80|body.length]) : Buffer.from([0x82,0xfe,0,body.length]);
  for(let i=0;i<body.length;i++) body[i]^=mask[i%4];
  const result=new Promise((resolve,reject)=>{
    const done=value=>{socket.setTimeout(0);resolve(value);};
    socket.once('data',data=>done((data[0]&15)===2));
    socket.once('close',()=>done(false));
    socket.once('error',reject);
    socket.setTimeout(5000,()=>socket.destroy(new Error('No identity reply')));
  });
  socket.write(Buffer.concat([header,mask,body]));
  return result;
}

test('public worker: existing identities, 128+ guest stores, 50 concurrent handshakes, authenticated pause', {
  skip:!assets||!binary,timeout:90000,
},async t=>{
  const {DatabaseSync}=await import('node:sqlite');
  const data=await mkdtemp(join(tmpdir(),'public-guests-'));
  const saveDirectory=join(data,'owner'),guestDirectory=join(data,'guests');
  const owner=guestIdentity(),guests=Array.from({length:128},guestIdentity);
  await fixture(saveDirectory,owner.digest,DatabaseSync);
  await mkdir(guestDirectory,{mode:0o700});
  for(const {digest} of guests) await fixture(join(guestDirectory,digest),digest,DatabaseSync);
  const adminToken=randomBytes(32).toString('hex');
  let gateway,edge;
  const sockets=[];
  const stop=async()=>{
    for (const socket of sockets.splice(0)) socket.destroy();
    await edge?.close();
    await gateway?.close();
  };
  t.after(async()=>{await stop();await rm(data,{recursive:true,force:true});});
  const start=async()=>{
    gateway=await startCandidateLocalGateway({assets,binary,saveDirectory,guestDirectory,
      adminToken,betaOrigin:origin,publicAccess:true,privateHttpsStartup:true});
    edge=await createPrivateBetaEdge({origin,gateway:gateway.url,publicAccess:true,multiplayer:true});
  };
  const connect=async (token,ok=true)=>{
    const {status,socket}=await upgrade(edge.port);
    assert.equal(status,101);
    sockets.push(socket);
    assert.equal(await hello(socket,token),ok);
    return socket;
  };
  await start();
  const root=await (await fetch(gateway.url)).text();
  assert.match(root,/<canvas id="canvas"/);
  assert.match(root,/Loading…/);
  assert.doesNotMatch(root,/beta|localhost preview|试玩|<form/i);
  await connect(owner.token);
  await connect(guests[0].token);
  await connect(owner.token,false); // active owner stays connected
  await connect(guestIdentity().token,false); // unknown tokens cannot claim an account
  for(let i=0;i<48;i++) await connect();
  const live=sockets.filter(s=>!s.destroyed);
  assert.equal(live.length,50);
  assert.equal((await readdir(guestDirectory)).length,176);
  const admin='/internal/admin/admissions';
  const headers={Authorization:'Bearer '+adminToken};
  const set=action=>fetch(gateway.url+admin+'/'+action,{method:'POST',headers});
  assert.equal((await fetch(gateway.url+admin)).status,403);
  assert.equal((await set('close')).status,200);
  assert.equal((await upgrade(edge.port)).status,503);
  assert.ok(live.every(socket=>!socket.destroyed));
  assert.equal((await set('open')).status,200);
  // Evict old offline guests without consuming another registration or
  // accidentally reusing a live game account ID.
  for(const socket of live.slice(1,24)) socket.destroy();
  await connect(guests[1].token);
  await connect(guests[0].token);
  assert.equal((await readdir(guestDirectory)).length,176);
  await stop();
  await start();
  await connect(owner.token);
  await connect(guests[0].token);
  assert.equal((await readdir(guestDirectory)).length,176);
});
