import assert from 'node:assert/strict';
import test from 'node:test';
import { mkdtemp, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';

test('only a bounded cold-start timeout reaches the candidate gateway worker', async () => {
  for (const startupTimeoutMs of [0, 999, 60001, NaN, 3000.5, null]) {
    await assert.rejects(
      startCandidateLocalGateway({ assets: 'unused', binary: 'unused', startupTimeoutMs }),
      /Gateway startup timeout must be in 1000\.\.60000 ms/,
    );
  }
});

test('a wrong server binary pin fails before reading browser assets or spawning', async t => {
  const dir=await mkdtemp(join(tmpdir(),'m28-binary-pin-red-'));
  t.after(()=>rm(dir,{recursive:true,force:true}));
  const file=join(dir,'never-execute');
  await writeFile(file,'a deliberately different build',{mode:0o600});
  await assert.rejects(startCandidateLocalGateway({assets:join(dir,'must-not-read'),
    binary:file,binarySha256:'f'.repeat(64),publicAccess:false}),
    /Candidate server executable SHA-256 mismatch/);
});
