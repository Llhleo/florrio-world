'use strict';
(() => {
  const el = (id) => document.getElementById(id);
  const states = {
    verified:'本机候选端已响应（仅单人预览）',
    unavailable:'未连通配置的本机候选端',
    mismatch:'响应与预期的新版预览不匹配',
    unconfigured:'未配置本机候选端',
  };
  const refreshButton = el('refresh-status');
  const openButton = el('open-admissions');
  const closeButton = el('close-admissions');
  let csrf, busy = false;
  function admissions(data, note) {
    const available = data?.state === 'available' && typeof data.open === 'boolean';
    csrf = available ? data.csrf || csrf : null;
    const ready = Boolean(available && csrf);
    openButton.disabled = !ready || data.open;
    closeButton.disabled = !ready || !data.open;
    openButton.classList.toggle('primary', !openButton.disabled);
    const state = ready ? (data.open ? '允许新连接' : '已暂停新连接')
      : data?.state === 'unconfigured' ? '未配置接入控制' : '接入控制不可用';
    const status = el('admission-status');
    status.textContent = note || state;
    status.dataset.ready = ready ? 'true' : 'false';
  }
  async function mutate(wantOpen) {
    if (busy || !csrf) return;
    if (!wantOpen && !confirm('暂停接下来的新版访客连接？已连接的玩家和旧版不受影响。')) return;
    busy = true;
    refreshButton.disabled = openButton.disabled = closeButton.disabled = true;
    el('admission-status').textContent = '正在更新…';
    try {
      const res = await fetch('/panel/admissions/' + (wantOpen ? 'open' : 'close'), {
        method:'POST', cache:'no-store', credentials:'omit',
        headers:{ 'x-florr-panel-csrf':csrf }, signal:AbortSignal.timeout(6000),
      });
      if (!res.ok) throw Error('admission change not confirmed');
      admissions(await res.json());
    } catch {
      admissions(null, '未能确认结果，请刷新新版状态后再操作');
    } finally {
      busy = false;
      refreshButton.disabled = false;
    }
  }
  function link(id, disabled, url) {
    const anchor = el(id);
    if (url) anchor.href = url;
    else anchor.removeAttribute('href');
    anchor.hidden = !url;
    el(disabled).hidden = Boolean(url);
  }
  async function legacyEntry() {
    const label = el('legacy-status');
    try {
      const result = await fetch('/panel/entry', {
        credentials:'omit', cache:'no-store', signal:AbortSignal.timeout(4000),
      });
      if (!result.ok) throw Error('panel entry unavailable');
      const { adminUrl } = await result.json();
      label.textContent = adminUrl ? '已配置原有管理入口' : '未配置旧版管理入口';
      link('legacy-link','legacy-unavailable',adminUrl);
    } catch {
      label.textContent = '无法读取旧版入口配置';
      link('legacy-link','legacy-unavailable',null);
    }
  }

  async function refresh() {
    if (busy) return;
    busy = true;
    refreshButton.disabled = openButton.disabled = closeButton.disabled = true;
    el('admission-status').textContent = '正在检查…';
    const preview = el('preview-status');
    preview.textContent = '正在检查…';
    preview.dataset.ready = '';
    link('preview-link','preview-unavailable',null);
    try {
      const result = await fetch('/panel/status', {
        method:'GET', credentials:'omit', cache:'no-store', signal:AbortSignal.timeout(6000),
      });
      if (!result.ok) throw Error('panel status unavailable');
      const data = await result.json();
      admissions(data.preview.admission);
      const state = Object.hasOwn(states,data.preview.state) ? data.preview.state : 'mismatch';
      preview.textContent = states[state];
      preview.dataset.ready = state === 'verified' ? 'true' : 'false';
      link('preview-link','preview-unavailable',state === 'verified' ? data.preview.url : null);
      const time = el('checked-at');
      time.hidden = state === 'unconfigured';
      time.textContent = '最近检查：' + new Intl.DateTimeFormat('zh-CN',{
        hour:'2-digit',minute:'2-digit',second:'2-digit',
      }).format(new Date());
    } catch {
      preview.textContent = '无法读取面板状态，请重试';
      preview.dataset.ready = 'false';
      el('checked-at').hidden = true;
      admissions(null);
    } finally {
      busy = false;
      refreshButton.disabled = false;
    }
  }
  refreshButton.addEventListener('click', refresh);
  openButton.addEventListener('click', () => mutate(true));
  closeButton.addEventListener('click', () => mutate(false));
  legacyEntry();
  refresh();
})();
