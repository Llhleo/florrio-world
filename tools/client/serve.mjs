import http from 'node:http';
import net from 'node:net';
import { createHash } from 'node:crypto';
import { gzip } from 'node:zlib';
import { parseArgs, promisify } from 'node:util';
import path from 'node:path';
import { readFile } from 'node:fs/promises';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { root, verifyReference } from './verify.mjs';
import { adaptClient } from './adapt.mjs';
import { adaptWorldWasm } from './boss-visibility.mjs';
import { discoveryResponse } from './discovery.mjs';
import { createNetworkFixture } from '../../tests/browser/network-fixture.mjs';

export async function startWorldHost({
  host = '127.0.0.1',
  publicHost,
  port = 0,
  staticOnly = false,
  nativeBinary = path.join(root, 'build/world/native/world_host'),
  database = path.join(root, 'data/local/guests.sqlite'),
  discovery = 'normal',
  guestEntry = process.env.WORLD_REQUIRE_PLAYER_ID === '1',
  passwordAccounts = process.env.WORLD_ENABLE_PASSWORD_ACCOUNTS === '1',
  quickStartMaps = process.env.WORLD_QUICK_START_MAPS === '1',
  throttleIdle = process.env.WORLD_THROTTLE_IDLE === '1',
  tickMs, publishMs, worldThreads,
  transport,
} = {}) {
  if (typeof host !== 'string' || (!net.isIP(host) && host !== 'localhost'))
    throw new Error('Invalid preview host; expected localhost or an IP literal');
  const wildcard = host === '0.0.0.0' || net.isIP(host) === 6 && new URL(`http://[${host}]/`).hostname === '[::]';
  if (wildcard && publicHost === undefined) throw new Error('Wildcard preview requires an advertised IP');
  const advertised = publicHost ?? (host === '127.0.0.1' ? 'localhost' : host);
  if (typeof advertised !== 'string' ||
      (publicHost !== undefined && (!net.isIP(advertised) || advertised === '0.0.0.0' ||
       (net.isIP(advertised) === 6 && new URL(`http://[${advertised}]/`).hostname === '[::]'))))
    throw new Error('Invalid advertised IP; expected a non-wildcard IP literal');
  if (!Number.isInteger(port) || port < 0 || port > 65535) throw new Error('Invalid World port');
  const flags = [];
  for (const [name, value, max] of [
    ['tick-ms', tickMs, 1_000], ['publish-ms', publishMs, 86_400_000], ['world-threads', worldThreads, 64],
  ]) {
    if (value === undefined) continue;
    if (!Number.isInteger(value) || value < 1 || value > max)
      throw new Error(`--${name} must be a decimal integer in 1..${max}`);
    flags.push('--' + name, String(value));
  }
  if (!['normal', 'offline', 'empty'].includes(discovery))
    throw new Error('Invalid discovery fixture');
  const manifest = await verifyReference();
  const resources = new Map(manifest.files.filter((f) => f.serveAt).map((f) => [f.serveAt, f]));
  resources.set('/', { path: 'web/index.html', contentType: 'text/html; charset=utf-8' });
  resources.set('/game-locale.js', { path: 'web/game-locale.js', contentType: 'text/javascript; charset=utf-8' });
  resources.set('/local.js', {
    path: 'web/local.js',
    contentType: 'text/javascript; charset=utf-8',
  });
  resources.set('/graphics', { path: 'web/graphics.html', contentType: 'text/html; charset=utf-8' });
  if (passwordAccounts && !staticOnly) {
    for (const route of ['/register', '/register/', '/register.html'])
      resources.set(route, { path: 'web/register.html', contentType: 'text/html; charset=utf-8' });
    resources.set('/register.css', { path: 'web/register.css', contentType: 'text/css' });
    resources.set('/register.js', { path: 'web/register.js', contentType: 'text/javascript' });
  }
  const adapted = staticOnly ? null : adaptClient({ guestEntry });
  const originalWasm = await readFile(path.join(root, resources.get('/client.wasm').path));
  const browserWasm = staticOnly ? originalWasm : adaptWorldWasm(originalWasm, { guestEntry });
  // Encode once at startup. A version-specific ETag makes repeat opens
  // cheap while still checking for a newer private-client adaptation.
  const wasmGzip = !staticOnly && await promisify(gzip)(browserWasm, { level: 5 });
  const wasmIdentity = createHash('sha256').update(browserWasm).digest('hex');
  const networkFixture = transport === undefined ? null : createNetworkFixture(transport);
  const csp =
    "default-src 'self'; script-src 'self' 'unsafe-inline' 'wasm-unsafe-eval'; style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; font-src 'self'; connect-src 'self'; frame-src 'none'; object-src 'none'; base-uri 'self'";
  let backendPort, child, allowedOrigin, backendOrigin;
  const sockets = new Set();
  const upstreamSockets = new Set();
  const server = http.createServer(async (request, response) => {
    let route;
    try {
      route = new URL(request.url, 'http://localhost').pathname;
    } catch {
      response.writeHead(400).end();
      return;
    }
    const testPost =
      !staticOnly &&
      request.method === 'POST' &&
      [
        '/world/test/disconnect',
        '/world/test/notice',
        '/world/test/projection',
        '/world/test/transfer',
        '/world/test/fixture',
        '/world/test/kill',
        '/world/test/respawn',
        '/world/test/clock',
        '/world/test/saturate',
      ].includes(route);
    const accountRoute = ['/world/accounts/register', '/world/accounts/token'].includes(route);
    if (accountRoute && (!passwordAccounts || staticOnly || request.url !== route)) {
      response.writeHead(404).end();
      return;
    }
    if (!['GET', 'HEAD'].includes(request.method) && !testPost && !(accountRoute && request.method === 'POST')) {
      response.writeHead(405).end();
      return;
    }
    const found = staticOnly ? null : discoveryResponse(route);
    if (found) {
      response.writeHead(discovery === 'offline' ? 503 : found.status, {
        'Content-Type': 'application/json',
        'Cache-Control': 'no-store',
      });
      response.end(
        request.method === 'HEAD'
          ? undefined
          : JSON.stringify(discovery === 'empty' ? { servers: {} } : found.body),
      );
      return;
    }
    if (!staticOnly && route.startsWith('/world/')) {
      if (!backendPort) {
        response.writeHead(503).end('Local backend unavailable');
        return;
      }
      // Bound account bodies at the public-facing boundary as well as in Beast;
      // never forward an oversized/chunked password payload to the game loop.
      let accountBody;
      if (accountRoute) {
        let length = 0;
        const chunks = [];
        const rejectSize = () => {
          response.writeHead(413, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' })
            .end('{"error":"request-too-large"}');
          request.resume();
        };
        if (Number(request.headers['content-length']) > 4096) return rejectSize();
        try {
          for await (const chunk of request.iterator({ destroyOnReturn: false })) {
            if ((length += chunk.length) > 4096) return rejectSize();
            chunks.push(chunk);
          }
        } catch { response.destroy(); return; }
        accountBody = Buffer.concat(chunks, length);
      }
      const upstream = http.request(
        {
          hostname: '127.0.0.1',
          port: backendPort,
          path: request.url,
          method: request.method,
          headers: accountBody ? {
            origin: request.headers.origin || '',
            'content-type': request.headers['content-type'] || '',
            'content-length': accountBody.length,
          } : request.headers,
        },
        (incoming) => {
          response.writeHead(incoming.statusCode, incoming.headers);
          incoming.pipe(response);
        },
      );
      upstream.on('error', () => {
        if (!response.headersSent) response.writeHead(503);
        response.end();
      });
      upstream.setTimeout(45_000, () => upstream.destroy(new Error('Local backend timeout')));
      request.on('aborted', () => upstream.destroy());
      response.on('close', () => {
        if (!response.writableFinished) upstream.destroy();
      });
      if (accountBody) upstream.end(accountBody);
      else request.pipe(upstream);
      return;
    }
    if (route === '/client.wasm') {
      const encoded = !staticOnly && (request.headers['accept-encoding'] || '').split(',').some(entry => {
        const [encoding, ...parameters] = entry.trim().toLowerCase().split(';');
        if (encoding !== 'gzip') return false;
        const quality = parameters.find(value => value.trim().startsWith('q='));
        return !quality || Number(quality.split('=')[1]) > 0;
      });
      const body = encoded ? wasmGzip : browserWasm;
      const etag = `"${wasmIdentity}${encoded ? '-gzip' : ''}"`;
      const headers = {
        'Cache-Control': staticOnly ? 'public, max-age=0, must-revalidate' : 'no-cache',
        ...(staticOnly ? { 'Content-Security-Policy': csp } : { Vary: 'Accept-Encoding' }),
        ETag: etag,
        'Content-Type': 'application/wasm',
        'X-Content-Type-Options': 'nosniff',
        ...(encoded ? { 'Content-Encoding': 'gzip' } : {}),
      };
      // If-None-Match on GET/HEAD uses weak comparison, but never reuse a
      // tag from the original asset or a different Content-Encoding variant.
      const unchanged = (request.headers['if-none-match'] || '').split(',')
        .map(value => value.trim())
        .some(value => value === '*' || value === etag || value === 'W/' + etag);
      if (unchanged) {
        response.writeHead(304, headers).end();
      } else {
        response.writeHead(200, { ...headers, 'Content-Length': body.length });
        response.end(request.method === 'HEAD' ? undefined : body);
      }
      return;
    }
    const resource = resources.get(route);
    if (!resource) {
      response.writeHead(404).end('Unknown local resource');
      return;
    }
    try {
      let body =
        route === '/client.js' && adapted
          ? Buffer.from(adapted.source)
          : await readFile(path.join(root, resource.path));
      if (route === '/' && adapted)
        body = Buffer.from(
          body
            .toString()
            .replace(
              '<script src="/client.js">',
              '<script src="/local.js"></script>\n  <script src="/client.js">',
            ),
        );
      response.writeHead(200, {
        'Content-Type': resource.contentType,
        'Content-Length': body.length,
        'Cache-Control': 'no-store',
        'Content-Security-Policy': route.startsWith('/register')
          ? "default-src 'none'; script-src 'self'; style-src 'self'; font-src 'self'; img-src 'self'; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'"
          : csp,
        ...(route.startsWith('/register') ? { 'Referrer-Policy': 'no-referrer' } : {}),
        'X-Content-Type-Options': 'nosniff',
      });
      response.end(request.method === 'HEAD' ? undefined : body);
    } catch {
      response.writeHead(500).end('Missing preview resource');
    }
  });
  server.on('connection', (socket) => {
    sockets.add(socket);
    socket.on('close', () => sockets.delete(socket));
  });
  server.on('upgrade', (request, socket, head) => {
    const fail = (status) =>
      socket.end(`HTTP/1.1 ${status}\r\nConnection: close\r\nContent-Length: 0\r\n\r\n`);
    if (!backendPort) {
      fail('503 Service Unavailable');
      return;
    }
    if (!['/world/socket/world-map-0', '/world/socket/world-latency'].includes(request.url)) {
      fail('404 Not Found');
      return;
    }
    // Default loopback listens for localhost and its literal IPv4 alias.
    // Explicit binding never dynamically trusts Host or forwarded headers.
    const ipHost = `127.0.0.1:${server.address().port}`;
    const defaultLoopback = (host === '127.0.0.1' || host === 'localhost') && publicHost === undefined;
    const ipOrigin = defaultLoopback && request.headers.host === ipHost &&
      request.headers.origin === `http://${ipHost}`;
    const configuredOrigin = request.headers.origin === allowedOrigin &&
      (advertised === 'localhost' || request.headers.host === new URL(allowedOrigin).host);
    if (!configuredOrigin && !ipOrigin) {
      fail('403 Forbidden');
      return;
    }
    socket.setNoDelay(true);
    socket.pause();
    const upstream = net.connect({ port: backendPort, host: '127.0.0.1', noDelay: true }, () => {
      let handshake = `${request.method} ${request.url} HTTP/${request.httpVersion}\r\n`;
      for (let i = 0; i < request.rawHeaders.length; i += 2) {
        const name = request.rawHeaders[i];
        // The exact public origin was validated above. Only translate the upgrade
        // header; never rewrite account requests or signed WebAuthn client data.
        const value = name.toLowerCase() === 'origin' ? backendOrigin : request.rawHeaders[i + 1];
        handshake += `${name}: ${value}\r\n`;
      }
      upstream.write(handshake + '\r\n');
      if (networkFixture) networkFixture.pipe(socket, upstream, head);
      else {
        if (head.length) upstream.write(head);
        socket.pipe(upstream).pipe(socket);
      }
      socket.resume();
    });
    upstreamSockets.add(upstream);
    upstream.on('close', () => {
      upstreamSockets.delete(upstream);
      socket.destroy();
    });
    upstream.on('error', () => socket.destroy());
    socket.on('error', () => upstream.destroy());
    socket.on('close', () => upstream.destroy());
  });
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(port, host === 'localhost' ? '127.0.0.1' : host, resolve);
  });
  const authority = net.isIP(advertised) === 6 ? `[${advertised}]` : advertised;
  const url = new URL(`http://${authority}:${server.address().port}/`).href;
  allowedOrigin = new URL(url).origin;
  backendOrigin = `http://localhost:${server.address().port}`;
  let nativeLog = '';
  let closePromise;
  let childExit;
  function close() {
    return (closePromise ??= (async () => {
      backendPort = undefined;
      networkFixture?.close();
      for (const socket of sockets) socket.destroy();
      for (const socket of upstreamSockets) socket.destroy();
      server.closeAllConnections();
      await new Promise((resolve) => server.close(resolve));
      if (child && child.exitCode === null && child.signalCode === null && child.pid) {
        child.kill('SIGTERM');
        const killTimeout = setTimeout(() => child.kill('SIGKILL'), 2000);
        try {
          await childExit;
        } finally {
          clearTimeout(killTimeout);
        }
      }
    })());
  }
  try {
    if (!staticOnly) {
      child = spawn(
        nativeBinary,
        ['--port', '0', '--database', database, '--origin', backendOrigin, ...flags],
        {
          stdio: ['ignore', 'pipe', 'pipe'],
          env: {
            ...process.env,
            WORLD_ENABLE_PASSWORD_ACCOUNTS: passwordAccounts ? '1' : '0',
            WORLD_REQUIRE_PLAYER_ID: guestEntry ? '1' : '0',
            WORLD_QUICK_START_MAPS: quickStartMaps ? '1' : '0',
            WORLD_THROTTLE_IDLE: throttleIdle ? '1' : '0',
          },
        },
      );
      childExit = new Promise((resolve) => {
        child.once('exit', resolve);
        child.once('error', resolve);
      });
      await new Promise((resolve, reject) => {
        const timeout = setTimeout(() => reject(new Error('Native host startup timeout')), 10000);
        const fail = (error) => {
          clearTimeout(timeout);
          reject(error);
        };
        child.once('error', fail);
        let started = false;
        child.once('exit', (code) => {
          backendPort = undefined;
          if (!started) fail(new Error(`Native host exited ${code}: ${nativeLog}`));
        });
        let pending = '';
        const log = (chunk) => {
          nativeLog = (nativeLog + chunk).slice(-1024 * 1024);
        };
        child.stdout.on('data', (chunk) => {
          log(chunk);
          pending += chunk;
          const lines = pending.split('\n');
          pending = lines.pop();
          if (pending.length > 1024 * 1024) {
            fail(new Error('Native host log line too long'));
            return;
          }
          for (const line of lines) {
            try {
              const item = JSON.parse(line);
              if (
                !started &&
                item.event === 'listening' &&
                Number.isInteger(item.port) &&
                item.port > 0 &&
                item.port <= 65535
              ) {
                backendPort = item.port;
                started = true;
                clearTimeout(timeout);
                resolve();
              }
            } catch {
              /* incomplete line */
            }
          }
        });
        child.stderr.on('data', log);
      });
    }
  } catch (error) {
    await close();
    throw error;
  }
  return {
    url,
    manifest,
    adaptation: adapted ? { ...adapted.audit, kind: guestEntry ? 'network-boss-visibility-and-guest-entry' : 'network-and-boss-visibility',
      wasm: { ...adapted.audit.wasm, changed: true,
        servedSha256: wasmIdentity } } : undefined,
    transport: networkFixture,
    close,
    get nativeLog() {
      return nativeLog;
    },
  };
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const port = Number(process.env.WORLD_PREVIEW_PORT || 8490);
  if (!Number.isInteger(port) || port < 0 || port > 65535)
    throw new Error('Invalid WORLD_PREVIEW_PORT');
  const { values, tokens } = parseArgs({ tokens: true, options: {
    static: { type: 'boolean' }, host: { type: 'string' }, 'public-host': { type: 'string' },
    'tick-ms': { type: 'string' },
    'publish-ms': { type: 'string' }, 'world-threads': { type: 'string' },
  } });
  const read = (name) => {
    if (values[name] === undefined) return undefined;
    if (tokens.filter(token => token.kind === 'option' && token.name === name).length !== 1)
      throw new Error('Duplicate option: --' + name);
    if (!/^[0-9]+$/.test(values[name])) throw new Error('--' + name + ' must be a decimal integer');
    return Number(values[name]);
  };
  const host = await startWorldHost({
    host: values.host ?? process.env.WORLD_PREVIEW_HOST ?? '127.0.0.1',
    publicHost: values['public-host'] ?? process.env.WORLD_PREVIEW_PUBLIC_HOST,
    port, guestEntry: true, quickStartMaps: true, throttleIdle: true, staticOnly: values.static,
    tickMs: read('tick-ms'), publishMs: read('publish-ms'), worldThreads: read('world-threads'),
  });
  console.log(`World original client: ${host.url}`);
  console.log(
    host.adaptation
      ? `Local C++ backend; runtime JS ${host.adaptation.derived.sha256}`
      : 'Static original-client preview',
  );
  for (const signal of ['SIGINT', 'SIGTERM'])
    process.once(signal, async () => {
      await host.close();
      process.exit(0);
    });
}
