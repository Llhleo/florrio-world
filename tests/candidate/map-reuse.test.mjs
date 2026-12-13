import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { auditMapReuse, readMapReuseInputs, verifyCandidateMapReuse } from '../../tools/candidate/map-reuse.mjs';

test('map reuse preserves all playable authoritative geometry and active transfers', () => {
  const report=verifyCandidateMapReuse();
  assert.equal(report.maps.length,9);
  assert.equal(report.maps.find(map=>map.id==="hel")?.route,"map-5");
  assert.ok(!report.maps.some(map=>map.id==="br/hel"));
  assert.equal(report.playableTransfers,21);
  assert.equal(report.garden.route,'map-0');
  assert.equal(report.garden.asset,'maps/garden.tmj');
  assert.equal(report.candidateWireIdsVerified,false);
  assert.equal(report.provesPlayerCanEnter,false);
});
test('a changed map binary or mismatched candidate terrain fails before producing a reuse plan', () => {
  const {index,terrain}=readMapReuseInputs();
  const changed=structuredClone(terrain);
  changed.files.find(f=>f.path==='maps/garden.tmj').sameJson=false;
  const load=file=>readFileSync(new URL('../../'+file,import.meta.url));
  assert.throws(()=>auditMapReuse(index,changed,load),/candidate geometry for garden/);
  const loadBad=file=>file.endsWith('/garden.compiled.json') ? Buffer.from('{}') : load(file);
  assert.throws(()=>auditMapReuse(index,terrain,loadBad),/compiled identity for garden/);
});
test('active transfers cannot point into disabled or missing map state', () => {
  const {index,terrain}=readMapReuseInputs();
  const altered=structuredClone(index);
  altered.staticWarps.find(w=>w.enabled).targetMap='pyramid';
  assert.throws(()=>auditMapReuse(altered,terrain,file=>readFileSync(new URL('../../'+file,import.meta.url))),/active transfer/);
});
