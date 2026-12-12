// Private loopback launcher: opens neither game, never touches the old admin API,
// and talks only to the allowlisted endpoints of the cf6185d2 preview.
import http from 'node:http';
import { randomBytes, timingSafeEqual } from 'node:crypto';
import { readFile } from 'node:fs/promises';
import { once } from 'node:events';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';

const allowed = new Map([
  ['/', ['text/html; charset=utf-8', 'dual-admin.html']],
  ['/panel.css', ['text/css; charset=utf-8', 'dual-admin.css']],
  ['/panel.js', ['text/javascript; charset=utf-8', 'dual-admin.js']],
]);
const checkPath = '/healthz';
const candidateBuild = 'cf6185d2';
const admissionStatusPath = '/internal/admin/admissions';
const admissionActions = new Map([
  ['/panel/admissions/open', true], ['/panel/admissions/close', false],
]);
const secretPattern = /^[a-f0-9]{64}$/;
const securityHeaders = {
  'cache-control':'no-store',
  'content-security-policy': "default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'",
  'cross-origin-resource-policy':'same-origin',
  'referrer-policy':'no-referrer',
  'x-content-type-options':'nosniff',
};
const statusFields = { build:candidateBuild, scope:'loopback', singleGuest:true, productionReady:false };

function validatedPort(port, allowZero) {
  if (!Number.isInteger(port) || port < (allowZero ? 0 : 1024) || port > 65535)
    throw new Error('Expected a non-privileged TCP port');
  return port;
}

function stableLink(input, candidatePort, panelPort) {
  if (input === undefined) return null;
  const u = new URL(input);
  const localHosts = ['localhost','127.0.0.1','[::1]'];
  const local = localHosts.includes(u.hostname);
  if (
    (u.protocol !== 'https:' && !(local && u.protocol === 'http:')) ||
    u.username || u.password || u.search || u.hash ||
    (local && [String(candidatePort), String(panelPort)].includes(u.port))
  ) throw new Error('Legacy entry must be a separate, explicitly configured HTTPS or loopback HTTP URL without credentials, query or fragment');
  return u.href;
}

function candidateRequest(port, { path, method = 'GET', token, validate }) {
  return new Promise(resolve => {
    let complete = false;
    let timer;
    let request;
    const done = state => {
      if (complete) return;
      complete = true;
      clearTimeout(timer);
      request?.destroy();
      resolve(state);
    };
    request = http.request({
      host:'127.0.0.1', port, path, method, agent:false,
      headers:{ host:'localhost:' + port, accept:'application/json',
        ...(token ? { authorization:'Bearer ' + token } : {}),
        ...(method === 'POST' ? { 'content-length':'0' } : {}) },
    }, response => {
      const type = response.headers['content-type'] || '';
      if (response.statusCode !== 200 || !/^application\/json(?:\s*;|$)/i.test(type))
        return done('mismatch');
      let size = 0;
      const chunks = [];
      response.on('data', chunk => {
        size += chunk.length;
        if (size > 2048) return done('mismatch');
        chunks.push(chunk);
      });
      response.once('error', () => done('unavailable'));
      response.once('end', () => {
        try {
          const body = JSON.parse(Buffer.concat(chunks).toString('utf8'));
          const expected = body?.ok === true && validate(body);
          done(expected ? { state:'verified', data:body } : 'mismatch');
        } catch {
          done('mismatch');
        }
      });
    });
    request.once('error', () => done('unavailable'));
    timer = setTimeout(() => done('unavailable'), 2000);
    request.end();
  });
}

async function previewStatus(port) {
  const response = await candidateRequest(port, { path:checkPath,
    validate:body => Object.entries(statusFields).every(([field, value]) => body[field] === value),
  });
  return response.state ?? response;
}

function admissionsRequest(port, token, mutation) {
  const read = mutation === undefined;
  return candidateRequest(port, {
    path: read ? admissionStatusPath : admissionStatusPath + (mutation ? '/open' : '/close'),
    method: read ? 'GET' : 'POST',
    token, validate:body => typeof body.admissionsOpen === 'boolean' && (read || body.admissionsOpen === mutation),
  });
}

export async function startDualAdmin({ legacyAdmin, candidatePort, adminToken, port = 0 } = {}) {
  validatedPort(port, true);
  if (adminToken !== undefined && (typeof adminToken !== 'string' || !secretPattern.test(adminToken)))
    throw new Error('Invalid preview admission credential');
  const csrf = randomBytes(32).toString('hex');
  // Capability per panel process, returned only by this origin; never the
  // upstream bearer. Rejecting cross-origin fetches prevents exposing it.
  const csrfBytes = Buffer.from(csrf);
  function validCsrf(value) {
    return typeof value === 'string' && secretPattern.test(value) &&
      timingSafeEqual(Buffer.from(value), csrfBytes);
  }
  if (candidatePort !== undefined) validatedPort(candidatePort, false);
  if (port && port === candidatePort) throw new Error('Panel and candidate must have different listeners');
  // Validate the legacy URL before listening. Validate again against the actual
  // chosen port to ensure that it cannot point back to this launcher.
  stableLink(legacyAdmin, candidatePort, port);
  const assets = new Map(await Promise.all([...allowed].map(async ([route, [type, file]]) => [
    route, { type, bytes:await readFile(new URL('../../web/' + file, import.meta.url)) },
  ])));
  let authority;
  let legacy;
  let inFlight;
  const server = http.createServer({ maxHeaderSize:4096, requestTimeout:5000, headersTimeout:5000 },
    async (req, res) => {
      const send = (code, body = '', type = 'text/plain; charset=utf-8') => {
        res.writeHead(code, { ...securityHeaders, 'content-type':type, 'content-length':Buffer.byteLength(body) });
        res.end(req.method === 'HEAD' ? undefined : body);
      };
      const sameOrigin = req.headers.origin === undefined || req.headers.origin === 'http://' + authority;
      const site = req.headers['sec-fetch-site'];
      if (req.headers.host !== authority || !sameOrigin ||
          (site !== undefined && site !== 'same-origin' && site !== 'none')) return send(403);
      function json(code, data) { return send(code, JSON.stringify(data), 'application/json; charset=utf-8'); }
      if (req.method === 'POST' && admissionActions.has(req.url)) {
        if (req.headers.origin !== 'http://' + authority || site !== 'same-origin' ||
            !validCsrf(req.headers['x-florr-panel-csrf'])) return send(403);
        if (req.headers['transfer-encoding'] || (req.headers['content-length'] ?? '0') !== '0')
          return send(400);
        if (!candidatePort || !adminToken) return json(503,{ state:'unavailable' });
        if (await previewStatus(candidatePort) !== 'verified') return json(503,{ state:'unavailable' });
        const result = await admissionsRequest(candidatePort, adminToken, admissionActions.get(req.url));
        return result.state === 'verified'
          ? json(200, { state:'available', open:result.data.admissionsOpen })
          : json(503, { state:'unavailable' });
      }
      if (req.method !== 'GET' && req.method !== 'HEAD') return send(405);
      const asset = assets.get(req.url);
      if (asset) return send(200, asset.bytes, asset.type);
      if (req.url === '/panel/entry') return json(200, { adminUrl:legacy });
      if (req.url !== '/panel/status') return send(404);
      if (req.method !== 'GET') return send(405);
      if (candidatePort && !inFlight)
        inFlight = previewStatus(candidatePort).finally(() => { inFlight = null; });
      const state = candidatePort ? await inFlight : 'unconfigured';
      const settings = state === 'verified' && adminToken
        ? await admissionsRequest(candidatePort, adminToken) : null;
      return json(200, {
        preview: { ...statusFields, state,
          url:state === 'verified' ? 'http://localhost:' + candidatePort + '/' : null,
          admission:settings?.state === 'verified'
            ? { state:'available', open:settings.data.admissionsOpen, csrf }
            : { state:adminToken && candidatePort ? 'unavailable' : 'unconfigured' },
        },
      });
    });
  server.maxConnections = 24;
  server.listen(port, '127.0.0.1');
  await once(server, 'listening');
  const actual = server.address().port;
  const close = () => new Promise(resolve => {
    server.close(resolve);
    server.closeAllConnections();
  });
  try {
    if (actual === candidatePort) throw new Error('Panel and candidate must have different listeners');
    legacy = stableLink(legacyAdmin, candidatePort, actual);
    authority = 'localhost:' + actual;
    return { url:'http://' + authority, close };
  } catch (error) {
    await close();
    throw error;
  }
}

if (process.argv[1] && pathToFileURL(process.argv[1]).href === import.meta.url) {
  const usage = 'node tools/candidate/dual-admin.mjs [--legacy-admin URL] [--candidate-port PORT] [--port 17980]';
  try {
    const { values } = parseArgs({ options:{
      'legacy-admin':{type:'string'}, 'candidate-port':{type:'string'}, port:{type:'string',default:'17980'},
      help:{type:'boolean',short:'h'},
    } });
    if (values.help) console.log(usage);
    else {
      for (const input of [values.port,values['candidate-port']])
        if (input !== undefined && !/^(?:0|[1-9][0-9]{0,4})$/.test(input)) throw new Error('Invalid port');
      const panel = await startDualAdmin({
        legacyAdmin:values['legacy-admin'], port:Number(values.port),
        adminToken:process.env.FLORR_CANDIDATE_ADMIN_TOKEN,
        candidatePort:values['candidate-port'] === undefined ? undefined : Number(values['candidate-port']),
      });
      console.log(panel.url);
      process.once('SIGINT', panel.close);
      process.once('SIGTERM', panel.close);
    }
  } catch (error) {
    console.error(error.message + '\n' + usage);
    process.exitCode = 1;
  }
}
