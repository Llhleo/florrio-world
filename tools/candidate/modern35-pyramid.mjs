// Offline QA / map migration only. No web or game connection, credentials,
// disk writes or production listener. Runtime exports below are limited to the
// two pure map functions of the exact audited files; nothing is served.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync, statSync } from 'node:fs';
import { join } from 'node:path';
import { candidateIdentity } from './native-preview.mjs';
import { modernClient } from './modern35-identity.mjs';

const configurations = [
  { pin:candidateIdentity, make:588, mapKind:812, copy:'Ka' },
  { pin:modernClient, make:578, mapKind:827, copy:'Ma' },
];
export const pyramidSeeds = [0,1,42,77,314159,0xffffffff];
const sha = b=>createHash('sha256').update(b).digest('hex');
const stockPool = [[77,10],[79,1],[67,1]], pharaohPool=[[78,1]];

// This adapter is restricted to comparable, fully generated Pyramid templates.
// Refuse an unknown shape instead of silently altering any other map or spawn rate.
// Input is not mutated. No Golden Scarab replacement/weight is inferred.
export function migrateOrdinaryPyramidPools(map,regions) {
  assert.equal(map,'pyramid');
  assert.ok(Array.isArray(regions) && regions.length>=2 && regions.length<=128);
  let bosses=0;
  const result=regions.map(r=>{
    assert.ok(Number.isFinite(r.capacity) && r.capacity>0 && Number.isFinite(r.difficulty));
    let pool;
    if (r.force===255 && r.max===255) {
      assert.deepEqual(r.pool,stockPool);
      pool=[...r.pool,[85,1]];
    } else {
      assert.equal(r.force,7); assert.equal(r.max,255); assert.equal(r.capacity,1);
      assert.deepEqual(r.pool,pharaohPool);
      ++bosses; pool=r.pool;
    }
    return {...r,pool:pool.map(pair=>[...pair])};
  });
  assert.equal(bosses,1);
  return result;
}

function readCount(buf,cursor) {
  let value=0;
  for(let n=0;n<5;n++) {
    assert.ok(cursor.i<buf.length);
    const b=buf[cursor.i++]; value+=(b&127)*2**(7*n);
    if (b<128) return value;
  }
  throw Error('Invalid Wasm length');
}
function count(n) {
  const b=[]; do { const next=n%128; n=Math.floor(n/128); b.push(next+(n?128:0)); } while(n); return Buffer.from(b);
}
function instrumentPinnedMap(wasm,cfg) {
  assert.equal(sha(wasm),cfg.pin.wasm);
  const out=[wasm.subarray(0,8)]; let changed=false;
  for(let c={i:8};c.i<wasm.length;) {
    const start=c.i,id=wasm[c.i++], length=readCount(wasm,c),end=c.i+length;
    assert.ok(end<=wasm.length);
    if (id===7) {
      assert.equal(changed,false); changed=true;
      const n=readCount(wasm,c);
      const additions=[];
      for(const [name,index] of [['auditPyramid',cfg.make],['auditMapKind',cfg.mapKind]]) {
        const b=Buffer.from(name);additions.push(count(b.length),b,Buffer.of(0),count(index));
      }
      const exports=Buffer.concat([count(n+2),wasm.subarray(c.i,end),...additions]);
      out.push(Buffer.of(7),count(exports.length),exports);
    } else out.push(wasm.subarray(start,end)); // Other sections (including code and data) remain untouched.
    c.i=end;
  }
  assert.ok(changed);
  return new WebAssembly.Module(Buffer.concat(out));
}

function input(path,limit) {
  const f=statSync(path);
  assert.ok(f.isFile()&&f.size>0&&f.size<=limit);
  return readFileSync(path);
}

function sample(module,cfg,seed,wallObserver) {
  assert.ok(Number.isInteger(seed)&&seed>=0&&seed<=0xffffffff);
  let x;
  const imports={a:{}};
  for(const i of WebAssembly.Module.imports(module)) {
    assert.equal(i.kind,'function'); assert.equal(i.module,'a');
    imports.a[i.name]=i.name===cfg.copy
      ? (dst,src,n)=>{ new Uint8Array(x.Of.buffer).copyWithin(dst,src,src+n); }
      : ()=>{throw Error('Unexpected import in offline Pyramid generator');};
  }
  x=new WebAssembly.Instance(module,imports).exports;
  const dv=()=>new DataView(x.Of.buffer), u32=a=>dv().getUint32(a,true);
  const mem=()=>new Uint8Array(x.Of.buffer);
  const text=x.Qf(7),name=x.Qf(8),request=x.Qf(16);
  mem().set(Buffer.from('pyramid'),text); dv().setUint32(name,text,true); dv().setUint32(name+4,7,true);
  assert.equal(x.auditMapKind(name),20);
  mem().fill(0,request,request+16); dv().setUint16(request,20,true); dv().setUint32(request+4,seed,true);
  x.auditPyramid(request);
  const wrapper=u32(request+12),ast=wrapper+12;
  assert.ok(wrapper>0);
  assert.equal(u32(wrapper+128),63); assert.equal(u32(wrapper+132),63);
  assert.equal(u32(ast+88),2);
  const layers=u32(ast+96);
  const layer=offset=>{
    const p=layers+offset; assert.equal(u32(p),63);assert.equal(u32(p+4),63);
    const data=u32(p+8),size=63*63*4; assert.ok(data>0&&data+size<=mem().length);
    const buf=Buffer.from(x.Of.buffer,data,size);
    let nonempty=0;for(let k=0;k<size;k+=4) if(buf.readUInt32LE(k)) ++nonempty;
    // Offline physics fixture only; hand over only this bounded wall layer.
    if(offset===24 && wallObserver) wallObserver(seed,Buffer.from(buf));
    return {sha:sha(buf),nonempty};
  };
  const total=u32(wrapper+396),rp=u32(wrapper+404);
  assert.ok(total>=2 && total<=128 && rp>0);
  const regions=Array.from({length:total},(_,i)=>{
    const base=u32(rp+4*i), choices=u32(base+68), cp=u32(base+76);
    assert.ok(base>0 && cp>0 && choices>0 && choices<=16);
    const pool=Array.from({length:choices},(_,j)=>[dv().getUint8(cp+16*j),dv().getFloat64(cp+16*j+8,true)]);
    return {triangles:u32(base+4),area:dv().getFloat64(base+40,true),capacity:dv().getFloat32(base+56,true),
      difficulty:dv().getFloat32(base+60,true),force:dv().getUint8(base+104),max:dv().getUint8(base+105),pool};
  });
  return {seed,floor:layer(0),walls:layer(24),regions};
}

export function loadPyramidSamples(baseAssets,modernAssets,seeds=pyramidSeeds,modernWallObserver) {
  assert.ok(Array.isArray(seeds)&&seeds.length>0&&seeds.length<=16);
  return configurations.map((cfg,i)=>{
    const dir=i?modernAssets:baseAssets;
    assert.equal(sha(input(join(dir,'client.js'),2<<20)),cfg.pin.js);
    const module=instrumentPinnedMap(input(join(dir,'client.wasm'),16<<20),cfg);
    return seeds.map(seed=>sample(module,cfg,seed,i ? modernWallObserver : null));
  });
}
