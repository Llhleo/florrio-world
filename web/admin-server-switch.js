'use strict';
(() => {
  const el = id => document.getElementById(id);
  const chooser = el('admin-instance-switch');
  const old = el('admin-show-stable');
  const next = el('admin-show-preview');
  const workspace = el('workspace');
  const view = el('admin-preview-workspace');
  const state = el('admin-preview-health');
  const limit = el('admin-preview-limit');
  const status = el('admin-preview-admission-state');
  const refresh = el('admin-refresh-preview');
  const open = el('admin-preview-open');
  const close = el('admin-preview-close');
  const link = el('admin-launch-preview');
  if (!workspace) return;
  let request, csrf, selected = false;
  const labels = {
    verified:'独立候选端已响应', unavailable:'未连通新版服务',
    mismatch:'新版回应与预期构建不匹配',
  };
  function setLink(url) {
    if (url) link.href = url;
    else link.removeAttribute('href');
    link.hidden = !url;
  }
  function admissions(result, note) {
    const valid = result?.state === 'available' && typeof result.open === 'boolean';
    csrf = valid ? result.csrf || csrf : null;
    const canWrite = Boolean(csrf);
    open.disabled = !canWrite || result.open;
    close.disabled = !canWrite || !result.open;
    status.textContent = note || (canWrite ? result.open ? '允许新连接' : '已暂停新连接'
      : result?.state === 'unconfigured' ? '未启用接入控制' : '接入控制不可用');
  }
  function show(which) {
    selected = which && !workspace.hidden;
    document.documentElement.dataset.adminInstance = selected ? 'preview' : 'stable';
    old.setAttribute('aria-pressed',String(!selected));
    next.setAttribute('aria-pressed',String(selected));
    view.hidden = !selected;
    if (!selected) {
      request?.abort();
      request = undefined;
      refresh.disabled = false;
      csrf = null;
      setLink(null);
      admissions(null, '尚未检查');
    } else if (!request) void ask();
  }
  async function ask(operation) {
    if (request || !selected || workspace.hidden) return;
    const read = operation === undefined;
    if (!read && !csrf) return;
    const control = new AbortController();
    request = control;
    const timeout = setTimeout(()=>control.abort(),6500);
    refresh.disabled = open.disabled = close.disabled = true;
    if (read) {
      state.textContent = '正在检查新版…';
      limit.textContent = '接入上限尚未检查。';
      status.textContent = '正在检查…';
      setLink(null);
    } else status.textContent = '正在更新…';
    try {
      const response = await fetch('preview/' + (read ? 'status' : 'admissions/' + operation),{
        method:read ? 'GET' : 'POST', credentials:'same-origin', cache:'no-store',
        headers:read ? {} : {'x-florr-instance-csrf':csrf}, signal:control.signal,
      });
      if (request !== control) return;
      if (response.status === 401) {
        state.textContent = '现有管理员登录已失效，请回到旧版重新登录';
        admissions(null,'接入控制已锁定');
        setLink(null);
        return;
      }
      if (!response.ok) throw Error('preview response unavailable');
      const data = await response.json();
      if (request !== control) return;
      if (read) {
        state.textContent = Object.hasOwn(labels,data.state) ? labels[data.state] : labels.unavailable;
        if (Number.isInteger(data.limit)) limit.textContent = `最多同时接入 ${data.limit} 位授权玩家，不是在线人数。`;
        setLink(data.state === 'verified' ? data.url : null);
        admissions(data.admission);
      } else admissions(data);
    } catch {
      if (request !== control) return;
      if (read) state.textContent = '无法读取新版状态';
      admissions(null,'无法确认当前结果，请刷新后重试');
    } finally {
      clearTimeout(timeout);
      if (request === control) {
        request = undefined;
        refresh.disabled = false;
      }
    }
  }
  function authChanged() {
    chooser.hidden = workspace.hidden;
    if (workspace.hidden) show(false);
  }
  old.onclick = () => show(false);
  next.onclick = () => { if (!selected) show(true); };
  refresh.onclick = () => ask();
  open.onclick = () => ask('open');
  close.onclick = () => {
    if (confirm('暂停新版后续连接？已连接玩家与旧版游戏不受影响。')) ask('close');
  };
  new MutationObserver(authChanged).observe(workspace,{attributes:true,attributeFilter:['hidden']});
  authChanged();
})();
