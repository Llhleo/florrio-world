// Non-deploying parity report. This tool verifies public source snapshots on disk,
// then summarizes metadata only; it does not serve, copy, extract, or publish assets.
import { createHash } from 'node:crypto';
import { readFileSync, statSync } from 'node:fs';
import { isDeepStrictEqual } from 'node:util';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { candidateIdentity } from './native-preview.mjs';
import { modernClient } from './modern35-identity.mjs';
import { readMapReuseInputs, verifyCandidateMapReuse } from './map-reuse.mjs';
const planPath = new URL('../../data/candidates/modern35-sync.json', import.meta.url);
const check = (condition, message) => { if (!condition) throw Error(message); };
const sha = bytes => createHash('sha256').update(bytes).digest('hex');

export function loadModernSyncPlan() {
  const plan = JSON.parse(readFileSync(planPath, 'utf8'));
  check(plan.schema === 'florr.m28/official-client-sync-plan/1' &&
    plan.targetBuild === modernClient.build && plan.baselineBuild === candidateIdentity.build &&
    plan.canActivate === false && plan.profileAndWorldRoundTrip === false &&
    plan.displayCatalog.provesLiveBehavior === false &&
    plan.resources.musicOrEffectsPlaybackVerifiedInGame === false,
    'This evidence does not authorize a new client or claim game parity');
  return plan;
}

// Use tiny explicit display fields, not the raw official catalog. Alt ranks
// currently unsupported for Crystal require independent data before addition.
export function verifyModernDisplayCatalog(catalog, plan = loadModernSyncPlan()) {
  const { crystalShard, scarabs } = plan.displayCatalog;
  const row = (kind, manifest) => {
    const byId = catalog[kind].filter(x => x.id === manifest.id || x.sid === manifest.sid);
    check(byId.length === 1 && byId[0].id === manifest.id && byId[0].sid === manifest.sid,
      'Wrong native catalog identity: ' + manifest.sid);
    return byId[0];
  };
  const field = (section, rarity, name, wanted) => {
    const observed = rarity?.tooltip?.filter(x => x[0] === section + '/Attribute/' + name);
    check(observed?.length === 1 && isDeepStrictEqual(observed[0].slice(1), wanted),
      'Wrong native ' + section + ' tooltip: ' + name);
  };
  const c = row('petals', crystalShard);
  for (let rank = 0; rank < crystalShard.numericRanks; ++rank) {
    const factor = crystalShard.hpAndDamageRankMultiplier ** rank;
    field('Petal', c.rarities[rank], 'Health', [crystalShard.commonHp * factor, crystalShard.bodyType]);
    field('Petal', c.rarities[rank], 'Damage', [crystalShard.commonDamage * factor, crystalShard.damageType]);
  }
  check(c.rarities[0].reloadTime === crystalShard.commonCooldownMs &&
    !c.rarities.slice(crystalShard.numericRanks).some(x => x?.tooltip?.length),
    'Wrong native Crystal cooldown or numeric ranks');
  for (const m of scarabs) {
    const s = row('mobs', m);
    field('Mob', s.rarities[0], 'Health', [m.commonHp, m.bodyType]);
    field('Mob', s.rarities[0], 'Damage', [m.commonDamage, m.damageType]);
    field('Mob', s.rarities[0], 'Armor', [m.commonArmor]);
    const bins = s.drops.filter(d => d.type === crystalShard.id);
    check(bins.length === 1 && bins[0].count === m.crystalDropCount &&
      bins[0].baseChance === m.crystalDropBaseChance, 'Wrong displayed Crystal drop fields: ' + m.sid);
  }
  return { displayRowsVerified: 1 + scarabs.length, liveBehaviorVerified: false };
}

function wellKnownPair(dir, pin) {
  const read = (name, max) => {
    const file = path.join(dir, name), meta = statSync(file);
    check(meta.isFile() && meta.size > 0 && meta.size <= max, 'Invalid ' + name + ' size');
    const bytes = readFileSync(file);
    check(bytes.length === meta.size && sha(bytes) === pin[name.split('.')[1]], name + ' SHA-256 mismatch');
    return bytes;
  };
  read('client.js', 2 * 1024 * 1024);
  return read('client.wasm', 16 * 1024 * 1024);
}
const memoryCap = 32 * 1024 * 1024;

// Reconstruct only statically initialized memory (no Wasm code execution).
// Passive byte strings are intentionally not treated as resident resources.
function dataMemory(wasm) {
  check(wasm.subarray(0, 8).equals(Buffer.from('0061736d01000000','hex')), 'Not WebAssembly v1');
  let at=8, bound=wasm.length;
  const octet=()=>{ check(at<bound,'Truncated Wasm data'); return wasm[at++]; };
  const leb=(signed=false)=>{
    let value=0;
    for(let shift=0;shift<35;shift+=7) {
      const byte=octet();
      value+=(byte&127)*2**shift;
      if(byte<128) return signed && (byte&64) ? value-2**(shift+7) : value;
    }
    throw Error('Invalid Wasm LEB128');
  };
  while(at<wasm.length) {
    const id=octet(), len=leb(), end=at+len;
    check(end<=wasm.length,'Truncated Wasm section');
    if(id!==11) { at=end; continue; }
    bound=end;
    const records=leb(), segments=[];
    let used=0;
    check(records<10000,'Unexpected Wasm data segment count');
    for(let i=0;i<records;i++) {
      const flags=leb();
      check(flags<=2,'Invalid data flags');
      if(flags===2) check(leb()===0,'Expected the first Wasm memory');
      let offset=null;
      if(flags!==1) {
        check(octet()===0x41,'Unexpected memory initializer');
        offset=leb(true);
        check(offset>=0 && octet()===0x0b,'Invalid memory initializer');
      }
      const size=leb(), from=at;
      at+=size;
      check(at<=bound,'Truncated Wasm segment');
      if(offset===null) continue;
      used=Math.max(used,offset+size);
      check(used<=memoryCap,'Wasm data exceeds audit memory limit');
      segments.push({offset,from,until:at});
    }
    check(at===bound,'Unexpected Wasm data section tail');
    const out=Buffer.alloc(used);
    for(const r of segments) wasm.copy(out,r.offset,r.from,r.until);
    return out;
  }
  throw Error('Wasm data section absent');
}
function readTable(wasm) {
  const mem=dataMemory(wasm);
  const name=Buffer.from('i18n/base.txt\0'), nameAt=mem.indexOf(name), ref=Buffer.alloc(8);
  check(nameAt>0 && mem.indexOf(name,nameAt+1)===-1,'Missing/ambiguous resource anchor');
  ref.writeUInt32LE(nameAt); ref.writeUInt32LE(name.length-1,4);
  const anchor=mem.indexOf(ref);
  check(anchor>0 && mem.indexOf(ref,anchor+1)===-1,'Missing/ambiguous resource record');
  const read=at=>{
    if(at<0||at+16>mem.length) return null;
    const n=mem.readUInt32LE(at), l=mem.readUInt32LE(at+4);
    const p=mem.readUInt32LE(at+8), s=mem.readUInt32LE(at+12);
    if(n===0||l===0||l>150||n+l>=mem.length||mem[n+l]!==0||p===0||s===0||p+s>mem.length) return null;
    const file=mem.subarray(n,n+l).toString('latin1');
    return /^[a-z0-9_./-]+\.[a-z0-9]+$/i.test(file)&&!file.split('/').includes('..') ?
      [file,mem.subarray(p,p+s)] : null;
  };
  let start=anchor;
  while(read(start-16)) start-=16;
  const table=new Map();
  for(let at=start; ; at+=16) {
    const row=read(at);
    if(!row) break;
    check(!table.has(row[0]) && table.size<1000,'Duplicate or oversized resource table');
    table.set(...row);
  }
  return table;
}
// The compatible client has generic audio APIs even when no in-game media
// are embedded. Examine the pinned file table rather than searching strings.
export function inspectCfNativeAudioAssets(directory) {
  const resources=readTable(wellKnownPair(directory,candidateIdentity));
  const ui=resources.get('i18n/en_US/ui.txt')?.toString('utf8')??'';
  return {
    embeddedAudio:[...resources.keys()].filter(name=>/^audio\//i.test(name)||
      /\.(?:mp3|wav|ogg|opus|flac|aac|m4a|webm)$/i.test(name)).length,
    audioSetting:ui.split('\n').some(line=>/^UI\/Settings\/(?:Audio|SoundVolume|VolumePercent)(?:\/|=)/.test(line)),
  };
}

// A gear preset selecting its associated tree is distinct from switching a tree
// in the talent menu. An announcement proves the former is intended, not that
// either our candidate or the original server processed a particular input.
export function verifyModern35LoadoutEvidence({modernAssets,baseAssets}) {
  const file='i18n/en_US/changelog.txt';
  const dateForLink=table=>{
    const lines=table.get(file)?.toString('utf8').split(/\r?\n/);
    check(lines,'Missing English changelog');
    let date;
    for(const line of lines){
      if(/^[A-Z][a-z]+ \d{1,2}(?:st|nd|rd|th) \d{4}$/.test(line)) date=line;
      if(/^\s*- /.test(line) && /each petal loadout is linked to a talent loadout/i.test(line) &&
         /selected when you load it/i.test(line)) return date;
    }
    return null;
  };
  const baseline=dateForLink(readTable(wellKnownPair(baseAssets,candidateIdentity)));
  const target=dateForLink(readTable(wellKnownPair(modernAssets,modernClient)));
  check(baseline===null && target==='December 7th 2026','Linked loadout changelog entry/date mismatch');
  return {baseline:candidateIdentity.build,target:modernClient.build,announcement:'2026-12-07',
    selectsAssociatedTreeOnGearLoad:true,nativePairSwitchVerified:false,serverParityVerified:false};
}

export function verifyModernResourceSync({modernAssets,baseAssets}, plan = loadModernSyncPlan()) {
  const before=readTable(wellKnownPair(baseAssets,candidateIdentity));
  const after=readTable(wellKnownPair(modernAssets,modernClient));
  const p=plan.resources;
  check(before.size===p.baselineEntries && after.size===p.targetEntries,'Incorrect total embedded resources');
  const added=[], changed=[]; let unchanged=0, maps=0;
  for(const [file,bytes] of before) {
    check(after.has(file),'Native resource disappeared: '+file);
    if(!bytes.equals(after.get(file))) changed.push(file);
    else { ++unchanged; if(file.endsWith('.tmj')) ++maps; }
  }
  check(unchanged===p.unchangedCommonEntries && maps===p.mapsUnchanged &&
    changed.length===p.changedCommonEntries &&
    changed.filter(f=>f.startsWith('i18n/')&&f.endsWith('.txt')).length===67 &&
    changed.includes('svgo.mjs'),'Wrong common resource diff');
  for(const [file,bytes] of after) if(!before.has(file)) {
    check(file.startsWith('audio/') && file.endsWith('.mp3') &&
      (bytes.subarray(0,3).toString()==='ID3'||(bytes[0]===0xff&&(bytes[1]&0xe0)===0xe0)),
      'Unexpected new media record: '+file);
    added.push(bytes.length);
  }
  const mediaBytes=added.reduce((a,b)=>a+b,0);
  check(added.length===p.mp3Count && mediaBytes===p.mp3Bytes,'Wrong number or total bytes of official sounds');
  const shard=plan.displayCatalog.crystalShard;
  const names=after.get('i18n/en_US/petals.txt')?.toString('utf8').split('\n')??[];
  check(names.includes('Petals/'+shard.sid+'/FullName='+shard.name),'Wrong localized Crystal Shard name');
  const keyPrefix='UI/Settings/Audio/';
  for(const locale of p.audioSettingsLocales) {
    const name='i18n/'+locale+'/ui.txt';
    const sections=table=>{
      const text=table.get(name)?.toString('utf8')??'';
      return text.split('\n').map(row=>row.split('=',1)[0]).filter(k=>k.startsWith(keyPrefix))
        .map(k=>k.slice(keyPrefix.length)).sort();
    };
    const modernText=after.get(name)?.toString('utf8')??'';
    const controls=['UI/Settings/Audio', 'UI/Settings/SoundVolume', 'UI/Settings/VolumePercent'];
    check(sections(before).length===0 && isDeepStrictEqual(sections(after),p.audioSettingsGroups) &&
      controls.every(key => modernText.includes('\n'+key+'=')),
      'Incomplete native audio settings labels: '+locale);
  }
  return { build:plan.targetBuild, verifiedAssets:true, addedMp3:added.length, mediaBytes,
    audioLocales:p.audioSettingsLocales.length, audioGroups:p.audioSettingsGroups.length,
    unchangedMaps:maps, changedCommonResources:changed.length, canActivate:false };
}

// Bridge the legacy compiled world back to the same public map data in
// both pinned clients. Exact resource equality here never assigns an ID
// on the game wire or enables an inactive/dynamic destination.
export function comparePinnedMapGeometry(enabled,before,after,readSource) {
  return enabled.map(({id,asset,route,compiledSha256})=>{
    const legacy=before.get(asset), current=after.get(asset);
    check(legacy && current, 'A pinned client map absent: '+id);
    check(legacy.equals(current), 'A pinned client map changed: '+id);
    check(isDeepStrictEqual(JSON.parse(current),JSON.parse(readSource(asset))),
      'A pinned client map differs from authoritative map source: '+id);
    return {id,route,compiledSha256,modernAssetSha256:sha(current)};
  });
}

// Tiled tileset art paths may change without changing tile dimensions,
// collision objects, or any gameplay-relevant fields. Ignore only that key
// on individual tile records, not arbitrary nested objects or metadata.
export function checkTilesetGeometry(pinnedBytes,worldBytes) {
  const clean=bytes=>{
    const document=JSON.parse(bytes);
    if (document.type==='tileset' && !Object.hasOwn(document,'tiles')) return document;
    check(Array.isArray(document.tiles),'Expected a Tiled terrain tileset');
    return {...document,tiles:document.tiles.map(({image,...geometry})=>geometry)};
  };
  check(isDeepStrictEqual(clean(pinnedBytes),clean(worldBytes)),
    'Pinned tileset differs from authoritative tileset geometry');
}

export function auditModern35MapCompatibility({modernAssets,baseAssets}) {
  const before=readTable(wellKnownPair(baseAssets,candidateIdentity));
  const after=readTable(wellKnownPair(modernAssets,modernClient));
  const reuse=verifyCandidateMapReuse();
  const {index}=readMapReuseInputs();
  const enabled=comparePinnedMapGeometry(reuse.maps,before,after,asset=>
    readFileSync(new URL('../../reference/2026-12-04/embedded/'+asset,import.meta.url)));
  const tilesets=['tiles/tileset.tsj','tiles/tileset_diagonal.tsj'];
  for (const asset of tilesets) {
    const prior=before.get(asset), current=after.get(asset);
    check(prior && current && prior.equals(current),'Pinned tileset asset changed: '+asset);
    checkTilesetGeometry(current,readFileSync(new URL('../../reference/2026-12-04/embedded/'+asset,import.meta.url)));
  }
  const crystal=index.maps.find(m=>m.mapId==='crystal_room');
  const crystalAsset='maps/crystal_room.tmj', prior=before.get(crystalAsset), current=after.get(crystalAsset);
  check(prior && current && prior.equals(current) && crystal?.enabled===false,
    'Crystal Room public asset or disabled candidate state changed');
  return {build:modernClient.build,enabled,knownStaticTransferCount:reuse.playableTransfers, tilesetsVerified:tilesets.length,
    crystalRoom:{authoredAssetPresent:true,enabledInCandidate:false},
    unresolvedDynamicMaps:reuse.unresolvedDynamicMaps,officialGameplayVerified:false,canActivate:false};
}

// Offline Web Audio conformance. All MP3 bytes stay inside this function
// and an isolated temporary browser process. Only counts/lengths come back.
// This tests the platform decoder, not the game's dispatch, mixer or controls.
export async function auditModernAudioDecode({modernAssets,executablePath}) {
  const plan=loadModernSyncPlan();
  const sounds=[...readTable(wellKnownPair(modernAssets,modernClient))]
    .filter(([name])=>/^audio\/[A-Za-z0-9_/-]+\.mp3$/.test(name));
  const byteCount=sounds.reduce((sum,[,bytes])=>sum+bytes.length,0);
  check(sounds.length===plan.resources.mp3Count&&byteCount===plan.resources.mp3Bytes&&byteCount<1024*1024,
    'Unexpected bounded set of modern sound payloads');
  const {chromium}=await import('playwright-core');
  const browser=await chromium.launch({executablePath,args:['--no-proxy-server','--disable-quic',
    '--disable-background-networking','--host-resolver-rules=MAP * ~NOTFOUND']});
  try {
    const context=await browser.newContext({serviceWorkers:'block'});
    let blockedRequests=0;
    await context.route('**/*',r=>{++blockedRequests;return r.abort();});
    await context.routeWebSocket('**/*',socket=>{++blockedRequests;return socket.close();});
    const page=await context.newPage();
    const decoded=await page.evaluate(async clips=>{
      // A native Chromium OfflineAudioContext decoding without any device
      // output or microphone; no official page, script, account or service.
      const sampleRate=48000;
      const ctx=new OfflineAudioContext(1,1,sampleRate);
      let ok=0, nonSilent=0, minFrames=Infinity, maxFrames=0, totalFrames=0, peakChannels=0;
      const failures=[];
      for(const [index,clip] of clips.entries()){
        try {
          const payload=Uint8Array.from(atob(clip),ch=>ch.charCodeAt(0));
          const data=await ctx.decodeAudioData(payload.buffer);
          if(data.length<1||data.length>sampleRate*10||data.sampleRate!==sampleRate||
              data.numberOfChannels<1||data.numberOfChannels>2) {failures.push(index);continue;}
          let finite=true, positive=false;
          for(let c=0;c<data.numberOfChannels;c++)for(const sample of data.getChannelData(c)){
            finite&&=Number.isFinite(sample);
            positive||=Math.abs(sample)>1e-5;
          }
          if(!finite){failures.push(index);continue;}
          ++ok;nonSilent+=Number(positive);
          minFrames=Math.min(minFrames,data.length);
          maxFrames=Math.max(maxFrames,data.length);
          totalFrames+=data.length;
          peakChannels=Math.max(peakChannels,data.numberOfChannels);
        } catch {failures.push(index);}
      }
      return {ok,nonSilent,minFrames:Number.isFinite(minFrames)?minFrames:0,maxFrames,totalFrames,peakChannels,sampleRate,
        failedCount:failures.length};
    },sounds.map(([,bytes])=>bytes.toString('base64')));
    return {build:modernClient.build,embeddedMp3:sounds.length,byteCount,...decoded,
      inGamePlaybackVerified:false,blockedRequests,canActivate:false};
  } finally {await browser.close();}
}

if(process.argv[1] && pathToFileURL(path.resolve(process.argv[1])).href === import.meta.url) {
  try {
    const [modernAssets,baseAssets,mode,...extras]=process.argv.slice(2);
    check(modernAssets && baseAssets && !extras.length && (!mode || mode==='--maps'),
      'Usage: node tools/candidate/modern35-sync.mjs MODERN_ASSET_DIR CF_ASSET_DIR [--maps]');
    const plan=loadModernSyncPlan();
    console.log(JSON.stringify(mode==='--maps'?auditModern35MapCompatibility({modernAssets,baseAssets}):
      {plan, resourceAudit:verifyModernResourceSync({modernAssets,baseAssets},plan)},null,2));
  } catch(error) { console.error(error.message); process.exitCode=1; }
}
