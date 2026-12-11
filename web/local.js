// The derived JS calls these two functions at its existing network bridges.
// These functions never fabricate a response or change a message payload.
(() => {
  'use strict';
  if (window.__worldLocal) throw new Error('World local adapter already installed');
  const local = new URL(window.location.href);
  if (local.protocol !== 'http:' && local.protocol !== 'https:') {
    throw new Error('World local adapter requires an HTTP(S) origin');
  }
  // Apply before the frozen runtime reads its tutorial state.
  window.localStorage?.setItem('florrio_tutorial', 'complete');
  const log = [];
  let pendingDiscovery,
    attempts = 0;
  function discoveryStatus(value) {
    const status = window.document?.getElementById('local-network-status');
    if (!status) return;
    status.textContent = value;
    status.hidden = !value;
  }
  function observe(event) {
    const item = Object.freeze({ time: performance.now(), ...event });
    if (log.length < 2048) log.push(item);
    window.__worldObserve?.(item);
  }
  function http(value) {
    const url = new URL(value, local);
    let route;
    if (url.origin === 'https://api.n.m28.io') {
      if (
        /^\/endpoint\/(?:florrio-map-[0-9]-green|latency)\/findEach\/$/.test(url.pathname) ||
        /^\/server\/[a-zA-Z0-9_-]{1,64}\/?$/.test(url.pathname)
      ) {
        route = '/world/discovery' + url.pathname + url.search;
      }
    }
    const result = route ? new URL(route, local).href : value;
    if (route && !route.includes('/endpoint/latency/')) {
      attempts = pendingDiscovery === route ? attempts + 1 : 1;
      pendingDiscovery = route;
      if (attempts >= 2) discoveryStatus(window.worldLocale?.text('retry') || 'Local world connection unavailable. Retrying discovery…');
    }
    observe({ kind: 'http', original: value, mapped: result });
    return result;
  }
  function socket(value) {
    const url = new URL(value);
    let id;
    if (
      ['ws:', 'wss:'].includes(url.protocol) &&
      url.pathname === '/' &&
      !url.search &&
      !url.hash &&
      !url.username &&
      !url.password &&
      (!url.port || url.port === '443')
    ) {
      const match = /^([a-zA-Z0-9_-]{1,64})\.s\.m28n\.net$/.exec(url.hostname);
      if (match) id = match[1];
      // On an http page f4040/f4053 choose discovery.ipv4, then f3996 adds :443.
      // This address belongs only to our map-0 fixture, never an official IP.
      if (url.protocol === 'ws:' && url.hostname === '127.0.0.1' && url.port === '443')
        id = 'world-map-0';
    }
    if (!id) {
      observe({ kind: 'socket-rejected', original: value });
      throw new Error(`Unsupported World socket URL: ${url.hostname}`);
    }
    const mapped = new URL('/world/socket/' + encodeURIComponent(id), local);
    if (id !== 'world-latency') {
      pendingDiscovery = undefined;
      attempts = 0;
      discoveryStatus('');
      void refreshTalentBudget();
    }
    mapped.protocol = local.protocol === 'https:' ? 'wss:' : 'ws:';
    observe({ kind: 'socket', original: value, mapped: mapped.href });
    return mapped.href;
  }
  function allowNavigation(value) {
    const url = new URL(value, local);
    const provider = url.searchParams.get('oauth2');
    return provider !== 'appleid' && provider !== 'discord' &&
      !(url.hostname === 'appleid.apple.com' && url.pathname.startsWith('/auth/')) &&
      !(url.hostname === 'discord.com' && url.pathname.startsWith('/api/oauth2/'));
  }
  const particleSetting = 'world_hide_rare_petal_particles';
  function applyGraphics() {
    const flag = window.Module?.asm?.world_hide_rare_petal_particles;
    if (flag) flag.value = window.localStorage.getItem(particleSetting) === '1' ? 1 : 0;
  }
  const playerIdentityKey = 'cp6_player_id';
  function currentPlayerIdentity() {
    const value = window.localStorage?.getItem(playerIdentityKey);
    return /^[0-9a-f]{64}$/.test(value ?? '') ? value : '';
  }
  let talentLimit = 0, talentRequest, talentIdentity = currentPlayerIdentity();
  function applyTalentBudget() {
    const cap = window.Module?.asm?.world_talent_cap;
    if (cap) cap.value = currentPlayerIdentity() === talentIdentity ? talentLimit : 0;
  }
  function refreshTalentBudget() {
    if (!window.fetch) return Promise.resolve();
    const identity = currentPlayerIdentity();
    if (identity !== talentIdentity) {
      talentIdentity = identity;
      talentLimit = 0;
      applyTalentBudget();
    }
    if (talentRequest?.identity === identity) return talentRequest.promise;
    const request = { identity, promise: undefined };
    talentRequest = request;
    request.promise = window.fetch('/world/client-config', {
      cache: 'no-store',
      mode: 'same-origin', redirect: 'error',
      signal: globalThis.AbortSignal?.timeout?.(4000),
      ...(identity ? { headers: { Authorization: 'Bearer ' + identity } } : {}),
    })
      .then(response => response.ok ? response.json() : null)
      .then(config => {
        if (talentRequest !== request || currentPlayerIdentity() !== identity) return;
        const cap = config?.talentLimit;
        if (!Number.isInteger(cap) || cap < 45 || cap > 10000) return;
        talentLimit = cap;
        applyTalentBudget();
      })
      .catch(() => {}) // Keep this account's confirmed budget during a short outage.
      .finally(() => { if (talentRequest === request) talentRequest = undefined; });
    return request.promise;
  }
  if (window.fetch) {
    void refreshTalentBudget();
    window.addEventListener('focus', refreshTalentBudget);
    window.setInterval(() => {
      if (!window.document?.hidden) void refreshTalentBudget();
    }, 5000);
  }
  const particles = local.searchParams.get('rare-particles');
  if (particles === 'off' || particles === 'on') {
    window.localStorage.setItem(particleSetting, particles === 'off' ? '1' : '0');
  }
  window.addEventListener('storage', event => {
    if (event.key === particleSetting) applyGraphics();
    if (event.key === playerIdentityKey || event.key === null) void refreshTalentBudget();
  });
  Object.defineProperty(window, '__worldNetworkLog', { value: log });
  Object.defineProperty(window, '__worldLocal', { value: Object.freeze({ http, socket, allowNavigation, applyGraphics, applyTalentBudget, refreshTalentBudget }) });
})();
