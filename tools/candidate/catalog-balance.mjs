// Numeric display audit only. It neither changes the runtime balance catalog
// nor claims that a client tooltip proves authoritative damage/armor rules.
const categories=['petals','mobs'];
const primary = new Map([
  ['Health',1],['HealthRange',2],['Armor',1],['Damage',1],
  ['Poison',2],['PoisonDamage',1],['PoisonDuration',1],
]);
const scalar=['reloadTime','numCopies','exp'];

function index(rows, category) {
  if (!Array.isArray(rows)) throw Error('Missing ' + category + ' catalog');
  const ids=new Map();
  for (const row of rows) {
    if (!Number.isInteger(row?.id) || row.id < 1 || typeof row.sid !== 'string' || !/^[a-z0-9_-]+$/.test(row.sid) ||
        !Array.isArray(row.rarities) || ids.has(row.id))
      throw Error('Invalid catalog row: ' + category);
    ids.set(row.id,row);
  }
  return ids;
}

function statistics(rows, category, privateCatalog) {
  const ranks=new Map(), prefix=category === 'petals' ? 'Petal/Attribute/' : 'Mob/Attribute/';
  for (const [position,item] of rows.entries()) {
    if (item == null) continue;
    const rarity=privateCatalog ? item.rarity : position;
    if (!Number.isInteger(rarity) || rarity < 0 || rarity > 9 || ranks.has(rarity))
      throw Error('Invalid or duplicate rarity');
    const data=privateCatalog ? item.raw : item;
    if (data == null) continue;
    const stats=new Map();
    const register = (name, result) => {
      if (stats.has(name)) throw Error('Duplicate tooltip/stat: ' + name);
      stats.set(name,result);
    };
    if (data.tooltip !== undefined && !Array.isArray(data.tooltip)) throw Error('Invalid tooltip');
    for (const tuple of data.tooltip ?? []) {
      if (!Array.isArray(tuple)) throw Error('Invalid tooltip row');
      const [key,...payload]=tuple;
      if (typeof key !== 'string' || !key.startsWith(prefix)) continue;
      const name=key.slice(prefix.length);
      if (!primary.has(name)) continue;
      // Type strings in a tooltip are labels, not magnitudes. Preserve
      // unknown structures as null instead of picking arbitrary numbers.
      const values=payload.filter(v=>typeof v === 'number');
      const ok=values.length===primary.get(name) && values.every(Number.isFinite)
        && payload.every(v=>typeof v==='string' || typeof v==='number');
      register(name,ok ? values : null);
    }
    for (const key of scalar) {
      if (Object.hasOwn(data,key)) register(key,Number.isFinite(data[key]) ? [data[key]] : null);
    }
    ranks.set(rarity,stats);
  }
  return ranks;
}

export function compareCatalogBalance(privateCatalog, officialCatalog) {
  const report={added:[],notInOfficialExport:[],numericDifferences:[],ambiguousOrMissing:[],
    equalNumericFields:0,isServerParityProof:false};
  for (const category of categories) {
    const before=index(privateCatalog[category],category), after=index(officialCatalog[category],category);
    for (const id of [...new Set([...before.keys(),...after.keys()])].sort((a,b)=>a-b)) {
      const old=before.get(id), current=after.get(id);
      if (old && current && old.sid !== current.sid) throw Error('Stable ID / SID identity conflict at '+category+' '+id);
      const row={category,id,sid:(old ?? current).sid};
      if (!old) { report.added.push(row); continue; }
      if (!current) { report.notInOfficialExport.push(row); continue; }
      const oldRanks=statistics(old.rarities,category,true), newRanks=statistics(current.rarities,category,false);
      for (const rarity of [...new Set([...oldRanks.keys(),...newRanks.keys()])].sort((a,b)=>a-b)) {
        const prior=oldRanks.get(rarity) ?? new Map(), next=newRanks.get(rarity) ?? new Map();
        for (const key of [...new Set([...prior.keys(),...next.keys()])].sort()) {
          const from=prior.get(key), to=next.get(key), field={...row,rarity,key};
          if (!from || !to) {
            report.ambiguousOrMissing.push({...field,side:!from && !to ? 'both' : !from ? 'private' : 'official'});
          } else if (from.some((value,i)=>value !== to[i])) {
            report.numericDifferences.push({...field,private:from,official:to});
          } else ++report.equalNumericFields;
        }
      }
    }
  }
  return report;
}

// Self-contained callback for browser.evaluate. Only the two public catalog
// functions are called; no inventory, account or world data is inspected.
export function readNativeCatalogRows(module) {
  if (!module || typeof module._Util_GetPetals !== 'function' ||
      typeof module._Util_GetMobs !== 'function' || !module.HEAPU8)
    throw Error('Native catalog exports unavailable');
  const out={};
  for (const [key,method] of [['petals','_Util_GetPetals'],['mobs','_Util_GetMobs']]) {
    const ptr=module[method](), memory=module.HEAPU8;
    if (!Number.isInteger(ptr) || ptr <= 0 || ptr >= memory.length) throw Error('Invalid catalog output pointer');
    const buf=memory.subarray(ptr,Math.min(memory.length,ptr+4*1024*1024)), end=buf.indexOf(0);
    if (end <= 0) throw Error('Native catalog export missing NUL terminator');
    out[key]=new TextDecoder('utf-8',{fatal:true}).decode(buf.subarray(0,end)).trim().split('\n').map(line=>JSON.parse(line));
  }
  return out;
}


// Only known one-to-one petal fields. Keep the actual source catalog
// immutable; fail the entire result if an alias or old field drifted.
export function applyVerifiedDisplayDeltas(privateCatalog, deltas) {
  const copy=structuredClone(privateCatalog), petals=index(copy.petals,'petals'), seen=new Set();
  const replace=(obj,key,from,to)=>{
    if (obj?.[key] !== from) throw Error('Mismatched previous value for '+key);
    obj[key]=to;
  };
  for (const delta of deltas) {
    if (delta?.category !== 'petals' ||
        !(delta.key === 'Damage' || delta.key === 'reloadTime' && delta.sid === 'shovel') ||
        ![delta.private,delta.official].every(v=>Array.isArray(v) && v.length === 1 &&
          Number.isFinite(v[0]) && v[0] >= 0))
      throw Error('Unsupported numeric overlay field');
    const row=petals.get(delta.id);
    const match=row?.rarities?.find(entry=>entry.rarity === delta.rarity);
    const key=[delta.id,delta.rarity,delta.key].join('/');
    if (!match || row.sid !== delta.sid || seen.has(key)) throw Error('Unknown or duplicate numeric overlay row');
    seen.add(key);
    const [from]=delta.private,[to]=delta.official;
    const data=match.derived,raw=match.raw;
    if (delta.key === 'Damage') {
      const lines=raw?.tooltip?.filter(line=>line[0] === 'Petal/Attribute/Damage');
      if (lines?.length !== 1 || lines[0].length !== 2) throw Error('Unsupported source damage tooltip');
      replace(lines[0],1,from,to);
      replace(data,'damage',from,to);
      replace(data?.attributes,'damage',from,to);
      replace(data?.body,'contact_damage',from,to);
    } else {
      replace(raw,'reloadTime',from,to);
      replace(data,'reloadMs',from,to);
    }
  }
  return copy;
}
