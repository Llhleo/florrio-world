// Compare the checked-in private catalog to real original JS/WASM outputs in
// an isolated browser. Output numbers are explicit panel evidence only.
import { readFileSync } from 'node:fs';
import { runNativeBrowserFixture } from './native-browser-fixture.mjs';
import { applyVerifiedDisplayDeltas, compareCatalogBalance } from './catalog-balance.mjs';

const [directory,executablePath,mode,...rest] = process.argv.slice(2);
if (!directory || !executablePath || mode && mode !== '--preview-catalog' || rest.length)
  throw Error('Usage: node tools/candidate/catalog-balance-report.mjs /path/to/cf6185d2 /path/to/chromium [--preview-catalog]');
const local=JSON.parse(readFileSync(new URL('../../data/catalog/catalog.json',import.meta.url),'utf8'));
let balance, preview;
const observation = await runNativeBrowserFixture({
  directory,executablePath,guest:false,
  onNativeCatalog(rows) {
    balance = {...compareCatalogBalance(local,rows),
      privateClient:local.clientBuild, nativeCounts:{petals:rows.petals.length,mobs:rows.mobs.length}};
    const applicable=balance.numericDifferences.filter(x=>x.category==='petals' &&
      (x.key==='Damage' || x.key==='reloadTime' && x.sid==='shovel'));
    preview = applyVerifiedDisplayDeltas(local,applicable);
    balance.preview = { applied:applicable.length, remaining:compareCatalogBalance(preview,rows).numericDifferences.length };
    preview.candidateDisplayEvidence = { mode:'explicit-client-panel-values-only', build:'cf6185d2', changes:applicable.length };
  },
});
if (!balance || observation.continuedNetworkRequests !== 0 || observation.errors.length)
  throw Error('Incomplete isolated exact-client balance evidence');
console.log(JSON.stringify(mode ? preview : {officialClient:observation.build, ...balance},null,2));
