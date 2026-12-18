import test from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtemp,writeFile,rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { loadPyramidSamples } from '../../tools/candidate/modern35-pyramid.mjs';
import { shapes,physicsFixture } from '../../tools/candidate/pyramid-physics-fixture.mjs';
const cf=process.env.WORLD_CANDIDATE_ASSETS,modern=process.env.WORLD_MODERN35_ASSETS;
const executable=process.env.WORLD_PYRAMID_RESUME_BINARY;
const root=fileURLToPath(new URL('../../',import.meta.url));
test('Private two-member Pyramid: real local saves, live/dead cold reconnect and wrong seed rollback', {
  skip:!cf||!modern||!executable,timeout:150000,
},async t=>{
  const dir=await mkdtemp(join(tmpdir(),'m28-seed-membership-'));
  const desired=[77,1];
  const tables=shapes(cf,modern),maps=[];
  try {
    const [pre,now]=loadPyramidSamples(cf,modern,desired,(seed,walls)=>{
      const {map}=physicsFixture(walls,tables);
      map.pyramidSeed=seed;
      map.respawnAreas=[{x:15872,y:31616,width:1024,height:1024,center:[16384,32128]}];
      maps.push(map);
    });
    assert.deepEqual(pre.map(x=>x.walls),now.map(x=>x.walls));
    assert.deepEqual(maps.map(x=>x.pyramidSeed),desired);
    const paths=maps.map(x=>join(dir,'disposable-'+x.pyramidSeed+'.json'));
    await Promise.all(paths.map((p,i)=>writeFile(p,JSON.stringify(maps[i]),{mode:0o600,flag:'wx'})));
    const run=spawnSync(executable,[root,...paths],{encoding:'utf8',timeout:110000,maxBuffer:4096});
    assert.ifError(run.error);assert.equal(run.status,0,run.stderr);
    assert.match(run.stdout,/Two seeded members, unique living reconnect, SQLite live\/dead restart/);
    t.diagnostic(run.stdout.trim());
  } finally {await rm(dir,{recursive:true,force:true});}
});
