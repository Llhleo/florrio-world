import assert from 'node:assert/strict';
import test from 'node:test';
import { startCandidateLocalGateway } from '../../tools/candidate/local-gateway.mjs';

test('only a bounded cold-start timeout reaches the candidate gateway worker', async () => {
  for (const startupTimeoutMs of [0, 999, 60001, NaN, 3000.5, null]) {
    await assert.rejects(
      startCandidateLocalGateway({ assets: 'unused', binary: 'unused', startupTimeoutMs }),
      /Gateway startup timeout must be in 1000\.\.60000 ms/,
    );
  }
});
