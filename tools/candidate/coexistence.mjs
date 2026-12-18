// Plans the two-service topology only. It does not bind sockets, start
// systemd, open a SQLite database, change DNS, or alter any existing files.
import { isIPv4 } from 'node:net';
import { lstatSync, readFileSync, realpathSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { inspectCandidate } from '../client/candidate-preflight.mjs';

function normalizedAbsolute(input, label) {
  if (typeof input !== 'string' || !path.posix.isAbsolute(input) || input === '/' ||
      input !== path.posix.normalize(input) || input.endsWith('/') ||
      /[\u0000-\u001f\u007f]/.test(input)) {
    throw new Error(label + ': require a normalized, absolute non-root path');
  }
  return input;
}

function canonicalOrigin(input, label) {
  if (typeof input !== 'string') throw new Error(label + ': an HTTPS origin is required');
  const url = new URL(input);
  if (url.protocol !== 'https:' || input !== url.origin || url.hostname.endsWith('.') ||
      url.username || url.password || url.pathname !== '/' || url.search || url.hash) {
    throw new Error(label + ': require one canonical HTTPS origin without a path, credentials, or suffix');
  }
  const ip = isIPv4(url.hostname);
  const dns = url.hostname.length <= 253 && url.hostname.includes('.') &&
    url.hostname.split('.').every(label => /^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?$/.test(label));
  if ((!dns && !ip) || (label === 'preview' && ip))
    throw new Error(label + ': require a valid DNS hostname for preview or an existing legacy IPv4 address');
  return url;
}

// Mirrors the current frozen host policy. Verify this choice again with the
// candidate native Passkey bridge before enabling an external preview.
function legacyRelyingParty(hostname) {
  return hostname === 'florr.io' || hostname.endsWith('.florr.io') ? 'florr.io' : hostname;
}

function disjoint(a, b) {
  return a !== b && !a.startsWith(b + '/') && !b.startsWith(a + '/');
}

function validateInstance(input, label) {
  if (!input || typeof input !== 'object' || Array.isArray(input)) throw new Error(label + ': missing instance');
  const origin = canonicalOrigin(input.publicOrigin, label);
  if (!Number.isInteger(input.loopbackPort) || input.loopbackPort < 1024 || input.loopbackPort > 65535)
    throw new Error(label + ': require non-privileged loopback port');
  if (typeof input.service !== 'string' || !/^[a-zA-Z0-9_-]+\.service$/.test(input.service))
    throw new Error(label + ': invalid service name');
  const releaseDir = normalizedAbsolute(input.releaseDir, label + ' releaseDir');
  const stateDir = normalizedAbsolute(input.stateDir, label + ' stateDir');
  const database = normalizedAbsolute(input.database, label + ' database');
  if (path.posix.dirname(database) !== stateDir || !/^[A-Za-z0-9_-]+\.sqlite3?$/.test(path.posix.basename(database)))
    throw new Error(label + ': SQLite database must be a direct child of its dedicated state directory');
  if (input.bind !== undefined && input.bind !== '127.0.0.1')
    throw new Error(label + ': a loopback bind is required');
  if (input.exposeAdmin !== undefined && input.exposeAdmin !== false)
    throw new Error(label + ': this topology never exposes administrative routes');
  return { publicOrigin:origin.origin, bind:'127.0.0.1', loopbackPort:input.loopbackPort,
    releaseDir, stateDir, database, service:input.service, exposeAdmin:false };
}

export function planCoexistence(input) {
  const legacy = validateInstance(input?.legacy, 'legacy');
  const preview = validateInstance(input?.preview, 'preview');
  // Ports alone separate localStorage and WS origins, but cookies and
  // WebAuthn relying parties must not be shared with the stable hostname.
  const legacyHost = new URL(legacy.publicOrigin).hostname;
  const previewHost = new URL(preview.publicOrigin).hostname;
  if (legacyHost === previewHost)
    throw new Error('Preview must use its own hostname, not another port or path on the stable hostname');
  if (legacyRelyingParty(legacyHost) === legacyRelyingParty(previewHost))
    throw new Error('Preview would share the current Passkey relying party');
  if (legacy.loopbackPort === preview.loopbackPort || legacy.service === preview.service)
    throw new Error('Preview must use a different listener and service');
  const directories = [legacy.releaseDir, legacy.stateDir, preview.releaseDir, preview.stateDir];
  for (const [index,dir] of directories.entries()) {
    if (directories.slice(index+1).some(other => !disjoint(dir,other)))
      throw new Error('Release and state directories must be fully separate');
  }
  const gate = inspectCandidate();
  return { legacy, preview, targetClient:gate.candidateBuild, previewStartAllowed:false,
    activationBlockers:gate.activationBlockers,
    namedStorageIdentitiesVerified:false,
  };
}

// Resolve the actual directory trees instead of trusting textual path
// separation. Never query or modify either SQLite database.
export function checkExistingStateSeparation(plan) {
  // Revalidate even if a caller loaded the plan from a JSON file.
  plan = planCoexistence(plan);
  const directories = new Set();
  for (const dir of [plan.legacy.releaseDir,plan.legacy.stateDir,plan.preview.releaseDir,plan.preview.stateDir]) {
    const st = lstatSync(dir,{bigint:true});
    if (realpathSync(dir) !== dir || !st.isDirectory())
      throw new Error('Release and state directories must be real canonical directories');
    const inode = `${st.dev}:${st.ino}`;
    if (directories.has(inode)) throw new Error('Shared release or state directory inode');
    directories.add(inode);
  }
  function identity(file, optional) {
    let st;
    try { st = lstatSync(file, { bigint:true }); }
    catch (error) { if (optional && error.code === 'ENOENT') return null; throw error; }
    if (!st.isFile() || st.nlink !== 1n || realpathSync(file) !== file)
      throw new Error('Unsafe SQLite storage: symlink, alias, or non-file');
    return [st.dev, st.ino];
  }
  const files = new Set();
  for (const [instance,optional] of [[plan.legacy,false],[plan.preview,true]]) {
    for (const suffix of ['', '-wal', '-shm', '-journal']) {
      const file = identity(instance.database + suffix, optional || suffix !== '');
      if (!file) continue;
      const inode = file.join(':');
      if (files.has(inode)) throw new Error('Shared SQLite inode');
      files.add(inode);
    }
  }
  return { ...plan, namedStorageIdentitiesVerified:true };
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  try {
    const [config, check, ...rest] = process.argv.slice(2);
    if (!config || (check && check !== '--verify-files') || rest.length)
      throw new Error('Usage: node tools/candidate/coexistence.mjs CONFIG.json [--verify-files]');
    const plan = planCoexistence(JSON.parse(readFileSync(config,'utf8')));
    console.log(JSON.stringify(check ? checkExistingStateSeparation(plan) : plan,null,2));
  } catch (error) {
    console.error(error.message);
    process.exitCode = 1;
  }
}
