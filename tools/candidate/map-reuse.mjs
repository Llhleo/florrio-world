// Verify the existing authoritative map package can be reused by the latest
// candidate. This does not assign new wire field/kind numbers or start a host.
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';

const root=new URL('../../',import.meta.url);
const read=file=>readFileSync(new URL(file,root));
const hash=bytes=>createHash('sha256').update(bytes).digest('hex');
const requireEvidence=(ok,why)=>{if (!ok) throw Error(why);};

export function readMapReuseInputs() {
  return {index:JSON.parse(read('data/maps/index.json')),
    terrain:JSON.parse(read('docs/hitbox-cf6185d2-terrain-evidence.json'))};
}

export function auditMapReuse(index,terrain,readFile=read) {
  requireEvidence(index?.schema==='world.map-index/1' && index.snapshot==='2026-12-04',
    'Unknown legacy map index');
  requireEvidence(Array.isArray(terrain?.files) &&
    new Set(terrain.files.map(row=>row.path)).size===terrain.files.length,'Duplicate or missing candidate evidence');
  const staticTerrain=new Map(terrain.files.map(row=>[row.path,row]));
  for (const name of ['tileset','tileset_diagonal']) {
    const tile=staticTerrain.get('tiles/'+name+'.tsj'), d=tile?.tileDiff;
    requireEvidence(tile?.sameJson===true ||
      (d && d.nonImageChangedIds?.length===0 && d.collisionObjectChangedIds?.length===0 && d.otherKeys?.length===0),
    'Tileset geometry was not verified for '+name);
  }
  const enabled=new Set(index.enabledMaps);
  const defined=new Set(index.maps.filter(map=>map.enabled).map(map=>map.mapId));
  requireEvidence(enabled.size===index.enabledMaps.length && defined.size===enabled.size &&
    [...enabled].every(map=>defined.has(map)),'Enabled map list mismatch');
  const routes=new Map(index.routes.map(route=>[route.id,new Set(route.tags.dungeon.split(','))]));
  const maps=[], seen=new Set();
  for (const entry of index.maps.filter(map=>map.enabled)) {
    const {mapId}=entry;
    requireEvidence(typeof mapId==='string' && /^[a-z][a-z0-9_]*$/.test(mapId) && !seen.has(mapId),
      'Invalid or duplicate enabled map');
    seen.add(mapId);
    const asset='maps/'+mapId+'.tmj';
    requireEvidence(staticTerrain.get(asset)?.sameJson===true,'Unverified candidate geometry for '+mapId);
    requireEvidence(entry.compiled==='world/'+mapId+'.compiled.json' &&
      entry.source==='reference/2026-12-04/embedded/'+asset,'Unsafe map package reference for '+mapId);
    requireEvidence(routes.get(entry.routeGroup)?.has(mapId),'Missing source route for '+mapId);
    const compiled=readFile('data/maps/'+entry.compiled);
    requireEvidence(compiled.length===entry.bytes && hash(compiled)===entry.sha256,
      'Mismatched compiled identity for '+mapId);
    requireEvidence(hash(readFile(entry.source))===entry.sourceSha256,'Mismatched source identity for '+mapId);
    const runtime=JSON.parse(compiled);
    requireEvidence(runtime.mapId===mapId && runtime.source?.sha256===entry.sourceSha256,
      'Mismatched world binding for '+mapId);
    maps.push({id:mapId,asset,route:entry.routeGroup,compiledSha256:entry.sha256});
  }
  const transfers=index.staticWarps.filter(w=>w.enabled);
  for (const w of transfers) {
    requireEvidence(w.status==='resolved' && enabled.has(w.sourceMap) && enabled.has(w.targetMap) &&
      Number.isInteger(w.sourceId) && Number.isInteger(w.targetId),'Invalid active transfer');
  }
  requireEvidence(seen.has('garden'),'Garden is not present');
  return {maps, garden:maps.find(m=>m.id==='garden'), playableTransfers:transfers.length,
    unresolvedDynamicMaps:index.dynamicMaps.filter(map=>!map.implemented).map(map=>map.mapId),
    candidateWireIdsVerified:false,provesPlayerCanEnter:false};
}

export function verifyCandidateMapReuse() {
  const {index,terrain}=readMapReuseInputs();
  return auditMapReuse(index,terrain);
}

if (process.argv[1] && pathToFileURL(process.argv[1]).href===import.meta.url)
  console.log(JSON.stringify(verifyCandidateMapReuse(),null,2));
