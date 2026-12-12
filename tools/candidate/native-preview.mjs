// Candidate-only, never imported by production. Works from caller-supplied,
// independently verified browser files and returns a derived JS string in memory.
import { createHash } from 'node:crypto';

export const candidateIdentity = Object.freeze({
  build: 'cf6185d2dc13ee53eb001bc77cf608c2106c6e61',
  js: '917c05fed8de8c35186c6ffbcdd60cc45e9a578a770cd2cd6f79bae982d1548e',
  wasm: 'bdb01c53285ef8b3cf8b70556845f896b289772119faecc5dd513df77a838959',
});
const hash = bytes => createHash('sha256').update(bytes).digest('hex');

export function verifyCandidateAssets(js, wasm) {
  if (hash(js) !== candidateIdentity.js) throw new Error('Candidate JS SHA-256 mismatch');
  if (hash(wasm) !== candidateIdentity.wasm) throw new Error('Candidate WASM SHA-256 mismatch');
  return candidateIdentity.build;
}

export function adaptNativePreview(js, { privateHttpsStartup=false } = {}) {
  if (hash(js) !== candidateIdentity.js) throw new Error('Candidate JS SHA-256 mismatch');
  let source = js.toString('utf8');
  const edits = [
    { before: 'var n=y(h),q=a+112,t=y(q);', after: "var n=window.__candidateGate(y(h),'http'),q=a+112,t=y(q);" },
    { before: '4533218:a=>{a=y(a);var b=new WebSocket(a);',
      after: "4533218:a=>{a=window.__candidateGate(y(a),'socket');var b=new WebSocket(a);" },
  ];
  if (privateHttpsStartup) {
    // Match upstream's documented startup mode without touching the
    // actual-host account callback, the WASM or browser origin semantics.
    edits.push({ before: '4527063:()=>R(location.hostname)', after: '4527063:()=>R("localhost")' });
  }
  for (const edit of edits) {
    const offset = source.indexOf(edit.before);
    if (offset < 0 || source.indexOf(edit.before, offset + edit.before.length) >= 0)
      throw new Error('Expected exactly one native candidate guest bridge');
    source = source.slice(0, offset) + edit.after + source.slice(offset + edit.before.length);
  }
  return { source, edits };
}

// Self-contained so the isolated harness can also install the exact function
// in the page. No original URL leaves the page. No credential, profile or
// arbitrary private-network endpoint is accepted.
export function mapCandidateGuestUrl(origin, value, transport, betaOrigin) {
  const local = new URL(origin);
  const safeComponents = local.pathname === '/' && !local.search && !local.hash &&
    !local.username && !local.password && origin === local.origin;
  const permitted = betaOrigin === undefined ? local.protocol === 'http:' && local.hostname === 'localhost'
    : local.protocol === 'https:' && local.origin === betaOrigin;
  if (!safeComponents || !permitted) throw new Error('Guest origin is not the configured preview origin');
  const url = new URL(value);
  if (url.username || url.password || url.hash || url.search) throw new Error('Unsupported guest URL components');
  if (transport === 'http' && url.origin === 'https://api.n.m28.io' &&
      (/^\/endpoint\/(?:florrio-map-[0-9]-green|latency)\/findEach\/$/.test(url.pathname) ||
       /^\/server\/world-(?:map-[0-9]|latency)\/?$/.test(url.pathname))) {
    return local.origin + '/world/discovery' + url.pathname;
  }
  if (transport === 'socket' && url.pathname === '/') {
    const fixture = /^(world-(?:map-[0-9]|latency))\.s\.m28n\.net$/.exec(url.hostname);
    const name = url.protocol === 'ws:' && url.hostname === '127.0.0.1' && url.port === '443'
      ? 'world-map-0'
      : (['ws:', 'wss:'].includes(url.protocol) && !url.port && fixture ? fixture[1] : null);
    if (name) return (local.protocol === 'https:' ? 'wss://' : 'ws://') + local.host + '/world/socket/' + name;
  }
  throw new Error('Guest preview route is outside the local test fixture');
}
