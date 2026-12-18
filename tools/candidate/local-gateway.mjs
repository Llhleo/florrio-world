// This launcher never references the deployed host.
import { spawn } from 'node:child_process';
import { createHash } from 'node:crypto';
import { once } from 'node:events';
import { lstat, mkdtemp, readFile, rm, stat, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { createInterface } from 'node:readline';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { discoveryResponse } from '../client/discovery.mjs';
import { adaptNativePreview, candidateIdentity, mapCandidateGuestUrl, verifyCandidateAssets } from './native-preview.mjs';
import { buildCandidateCatalog } from './runtime-catalog.mjs';
import { adaptCandidateTalentBudget } from './native-talent-budget.mjs';
import { adaptCandidateDustDamage } from './native-dust-damage.mjs';

const root = fileURLToPath(new URL('../../', import.meta.url));
const shell = `<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no,viewport-fit=cover">
<title>Florr candidate • localhost</title>
<style>
:root{--sat:env(safe-area-inset-top);--sar:env(safe-area-inset-right);--sab:env(safe-area-inset-bottom);--sal:env(safe-area-inset-left)}
html,body{margin:0;overflow:hidden;overscroll-behavior:none;background:#25272a;color:white;-webkit-text-size-adjust:100%}
body{position:fixed;inset:0}
#canvas,#textInputContainer{position:fixed;inset:0;width:100vw;height:100vh;width:100dvw;height:100dvh}
#canvas[data-fake-landscape=true],#textInputContainer[data-fake-landscape=true]{
  width:100vh;height:100vw;width:100dvh;height:100dvw;transform:translate(100vw,0) rotate(90deg);
  transform:translate(100dvw,0) rotate(90deg);transform-origin:0 0}
#canvas{touch-action:none;-webkit-touch-callout:none;-webkit-user-select:none;user-select:none}
#textInputContainer{pointer-events:none}
#textInputContainer .textInput{position:absolute!important;pointer-events:auto;touch-action:manipulation;
  appearance:none;-webkit-appearance:none;background:transparent;box-shadow:none;border:0;outline:none;
  padding:0;margin:0;box-sizing:content-box;font-family:Game,"Microsoft YaHei",sans-serif;font-weight:700}
@media (pointer:coarse){#textInputContainer .textInput{font-size:16px!important;line-height:1}}
#status-container{position:absolute;z-index:1;inset:1rem auto auto 1rem;font:14px system-ui;pointer-events:none}</style>
<div id="preroll"></div><div id="xsolla-container" hidden><div id="xsolla-container2"><div id="xsolla-close"></div></div></div>
<div id="status-container"><span id="loading">Loading localhost preview…</span><span id="unsupported" hidden>Unsupported</span><span id="errorDialog" hidden>Local preview failed</span></div>
<canvas id="canvas"></canvas><div id="textInputContainer"></div>
<script src="/bootstrap.js"></script><script src="/client.js"></script></html>`;
const bootstrap = (betaOrigin) => `'use strict';
// Cancel browser drag and pinch defaults, not the game's touch handlers
// or taps and single-finger selection inside the native text controls.
for (const type of ['gesturestart', 'gesturechange', 'touchmove']) {
  document.addEventListener(type, event => {
    if (event.cancelable && (type !== 'touchmove' || event.target === window.Module?.canvas || event.touches.length > 1))
      event.preventDefault();
  }, { capture: true, passive: false });
}
const mapLocal = (${mapCandidateGuestUrl.toString()});
window.__candidateGate = (value, transport) => mapLocal(location.origin, value, transport, ${betaOrigin ? JSON.stringify(betaOrigin) : 'undefined'});
window.cp6 = {}; window.baseHref = '/'; window.versionHash = '${candidateIdentity.build}';
window.Module = { canvas: document.querySelector('#canvas'), locateFile: name => '/' + name,
  onRuntimeInitialized() { document.querySelector('#loading').hidden = true; },
  onAbort() {
    document.querySelector('#loading').hidden = true;
    document.querySelector('#errorDialog').hidden = false;
  } };
`;

async function readBounded(directory, name, limit) {
  const file = path.join(directory, name);
  const info = await stat(file);
  if (!info.isFile() || info.size < 1 || info.size > limit) throw new Error('Invalid candidate browser asset');
  const bytes = await readFile(file);
  if (bytes.length !== info.size) throw new Error('Candidate browser assets changed during preparation');
  return bytes;
}

async function stageAssets(source, directory, betaOrigin, privateHttpsStartup, durableOwner, publicAccess) {
  const [js, wasm, catalog, deltas] = await Promise.all([
    readBounded(source, 'client.js', 2 * 1024 * 1024),
    readBounded(source, 'client.wasm', 16 * 1024 * 1024),
    readBounded(root, 'data/catalog/catalog.json', 4 * 1024 * 1024),
    readBounded(root, 'data/candidates/cf6185d2-display-deltas.json', 65536),
  ]);
  verifyCandidateAssets(js, wasm);
  const routes = [
    ['latency.json', '/world/discovery/endpoint/latency/findEach/'],
    ['server-map-0.json', '/world/discovery/server/world-map-0'],
    ...Array.from({ length: 10 }, (_, n) => ['map-' + n + '.json',
      '/world/discovery/endpoint/florrio-map-' + n + '-green/findEach/']),
  ];
  await Promise.all([
    // Private server input; intentionally not in the gateway's asset routes.
    ['candidate-catalog.json', buildCandidateCatalog(catalog, deltas)],
    // Keep the existing native canvas, viewport, fonts and input nodes.
    // No invitation form or separate start overlay in public multiplayer.
    ['preview.html', publicAccess ? shell.replace('Florr candidate • localhost','Florr')
      .replace('Loading localhost preview…','Loading…').replace('Local preview failed','Loading failed')
      : betaOrigin ? shell.replace('• localhost','• private beta')
      .replace('Loading localhost preview…','Loading private beta…') : shell],
    ['bootstrap.js', bootstrap(betaOrigin)],
    ['client.js', adaptNativePreview(js, { privateHttpsStartup }).source],
    ['client.wasm', durableOwner ? adaptCandidateTalentBudget(wasm) : adaptCandidateDustDamage(wasm)],
    ...routes.map(([name, url]) => [name, JSON.stringify(discoveryResponse(url).body)]),
  ].map(([name, bytes]) => writeFile(path.join(directory, name), bytes, { mode: 0o600, flag: 'wx' })));
}

async function checkExecutablePin(file, expected) {
  if (typeof expected !== 'string' || !/^[a-f0-9]{64}$/.test(expected))
    throw new Error('Invalid candidate server executable pin');
  const status=await lstat(file);
  if (!status.isFile() || status.nlink!==1 || status.size<1 || status.size>128*1024*1024)
    throw new Error('Candidate server executable must be one bounded regular file');
  const bytes=await readFile(file);
  if (bytes.length!==status.size || createHash('sha256').update(bytes).digest('hex')!==expected)
    throw new Error('Candidate server executable SHA-256 mismatch');
}

export async function startCandidateLocalGateway({ assets, binary, binarySha256, port = 0, adminToken, saveDirectory, guestDirectory, betaOrigin, privateHttpsStartup=false,
  startupTimeoutMs=8000, publicAccess=process.env.FLORR_PUBLIC_MULTIPLAYER==='1' } = {}) {
  if (typeof publicAccess!=='boolean' || (publicAccess && (!guestDirectory || !betaOrigin)))
    throw new Error('Public multiplayer needs a dedicated guest directory and HTTPS origin');
  if (privateHttpsStartup && !betaOrigin) throw new Error('Private HTTPS startup requires a private beta origin');
  if (!assets || !binary) throw new Error('Candidate browser assets and gateway executable are required');
  if (!Number.isInteger(port) || port < 0 || port > 65535) throw new Error('Port must be in 0..65535');
  if (!Number.isInteger(startupTimeoutMs) || startupTimeoutMs<1000 || startupTimeoutMs>60000)
    throw new Error('Gateway startup timeout must be in 1000..60000 ms');
  if (adminToken !== undefined && (typeof adminToken !== 'string' || !/^[a-f0-9]{64}$/.test(adminToken)))
    throw new Error('Invalid candidate admin token format');
  const env = { ...process.env };
  delete env.FLORR_CANDIDATE_ADMIN_TOKEN;
  delete env.FLORR_PUBLIC_MULTIPLAYER;
  if (publicAccess) env.FLORR_PUBLIC_MULTIPLAYER='1';
  if (adminToken) env.FLORR_CANDIDATE_ADMIN_TOKEN = adminToken;
  if (saveDirectory !== undefined && (typeof saveDirectory !== 'string' || !saveDirectory))
    throw new Error('Invalid private preview save directory');
  if (guestDirectory !== undefined && (typeof guestDirectory !== "string" || !guestDirectory || !saveDirectory))
    throw new Error("Multiplayer needs separate owner and guest directories");
  if (betaOrigin !== undefined &&
      (new URL(betaOrigin).protocol !== 'https:' || new URL(betaOrigin).origin !== betaOrigin))
    throw new Error('Expected one canonical HTTPS beta origin');
  const executable=path.resolve(binary);
  // Optional rehearsal pin for a dedicated release directory. It does not
  // authorize a new public address and is not protection against concurrent
  // privileged changes to the release tree.
  if (binarySha256!==undefined) await checkExecutablePin(executable,binarySha256);
  const stage = await mkdtemp(path.join(tmpdir(), 'florr-candidate-loopback-'));
  let worker, exited, closed, lines;
  const close = () => closed ??= (async () => {
    lines?.close();
    if (worker && worker.exitCode === null && worker.signalCode === null) worker.kill();
    await exited;
    await rm(stage, { recursive: true, force: true });
  })();
  try {
    await stageAssets(assets, stage, betaOrigin, privateHttpsStartup, Boolean(saveDirectory), publicAccess);
    const args = [root, stage, String(port)];
    if (saveDirectory) args.push(path.resolve(saveDirectory));
    if (guestDirectory) args.push(path.resolve(guestDirectory));
    if (binarySha256!==undefined) await checkExecutablePin(executable,binarySha256);
    worker = spawn(executable, args, {
      stdio: ['ignore', 'pipe', 'pipe'], windowsHide: true, env,
    });
    exited = new Promise(resolve => {
      worker.once('close', resolve);
      worker.once('error', resolve);
    });
    let details = '';
    worker.stderr.on('data', data => { if (details.length < 1024) details += data.toString().slice(0, 1024); });
    lines = createInterface({ input: worker.stdout });
    const url = await Promise.race([
      once(lines, 'line', { signal: AbortSignal.timeout(startupTimeoutMs) }).then(([line]) => line),
      exited.then(() => { throw new Error('Gateway exited during startup: ' + details.trim()); }),
    ]);
    if (!/^http:\/\/localhost:[1-9][0-9]{0,4}$/.test(url) || (port && new URL(url).port !== String(port))) {
      throw new Error('Gateway did not open the requested loopback origin');
    }
    exited.then(close, close);
    return { url, close, exited, pid: worker.pid };
  } catch (error) {
    await close();
    throw error;
  }
}

if (process.argv[1] && pathToFileURL(process.argv[1]).href === import.meta.url) {
  const usage = 'node tools/candidate/local-gateway.mjs --assets DIR --binary FILE [--port 17897] [--save-dir DIR]\n'
    + 'Disposable, single-player Garden preview on localhost only. Do not expose or deploy.';
  try {
    const { values } = parseArgs({ options: {
      assets: { type: 'string' }, binary: { type: 'string' },
      'save-dir': { type: 'string' }, port: { type: 'string', default: '17897' }, help: { type: 'boolean', short: 'h' },
    } });
    if (values.help) {
      console.log(usage);
    } else {
      if (!/^(?:0|[1-9][0-9]{0,4})$/.test(values.port)) throw new Error('Invalid port');
      const gateway = await startCandidateLocalGateway({ ...values, port: Number(values.port),
        saveDirectory: values['save-dir'], adminToken: process.env.FLORR_CANDIDATE_ADMIN_TOKEN || undefined });
      console.log(gateway.url);
      process.once('SIGTERM', gateway.close);
      process.once('SIGINT', gateway.close);
      await gateway.exited;
    }
  } catch (error) {
    console.error(error.message + '\n' + usage);
    process.exitCode = 1;
  }
}
