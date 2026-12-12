(() => {
  'use strict';
  const form = document.getElementById('account-form');
  const username = document.getElementById('username');
  const password = document.getElementById('password');
  const submit = document.getElementById('submit');
  const error = document.getElementById('form-error');
  const result = document.getElementById('result');
  const tabs = Array.from(document.querySelectorAll('[role="tab"]'));
  let resultToken = '';
  let mode = 'register';
  let pending = false;

  const errors = {
    'invalid-name': '用户名不符合命名规则。',
    'invalid-password': '密码长度须为 8–128 个 UTF-8 字节。',
    'name-taken': '该用户名已被使用，请更换用户名。',
    'invalid-credentials': '用户名或密码错误。',
    'too-many-requests': '请求较多，请稍后重试。',
    'account-unavailable': '账号服务暂时不可用，请稍后重试。',
  };

  function reset() {
    result.hidden = true;
    error.hidden = true;
    resultToken = '';
    document.getElementById('entry-status').textContent = '';
  }
  function setMode(next) {
    if (pending) return;
    mode = next;
    reset();
    for (const tab of tabs) {
      const selected = tab.dataset.mode === mode;
      tab.setAttribute('aria-selected', String(selected));
      tab.tabIndex = selected ? 0 : -1;
    }
    document.getElementById('account-panel').setAttribute('aria-labelledby', `${mode}-tab`);
    password.autocomplete = mode === 'register' ? 'new-password' : 'current-password';
    password.value = '';
    submit.textContent = mode === 'register' ? '注册账号' : '找回账号';
  }
  for (const tab of tabs) {
    tab.addEventListener('click', () => setMode(tab.dataset.mode));
    tab.addEventListener('keydown', (event) => {
      if (!['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(event.key) || pending) return;
      event.preventDefault();
      const next =
        event.key === 'Home'
          ? tabs[0]
          : event.key === 'End'
            ? tabs[1]
            : tabs.find((item) => item !== tab);
      setMode(next.dataset.mode);
      next.focus();
    });
  }
  for (const input of [username, password]) input.addEventListener('input', reset);
  document.getElementById('show-password').addEventListener('click', (event) => {
    const shown = password.type === 'password';
    password.type = shown ? 'text' : 'password';
    event.currentTarget.textContent = shown ? '隐藏' : '显示';
    event.currentTarget.setAttribute('aria-label', shown ? '隐藏密码' : '显示密码');
    event.currentTarget.setAttribute('aria-pressed', String(shown));
  });
  form.addEventListener('submit', async (event) => {
    event.preventDefault();
    if (pending) return;
    reset();
    if (!window.isSecureContext) {
      error.textContent = '请通过 HTTPS 安全连接访问账号页。';
      error.hidden = false;
      return;
    }
    const size = new TextEncoder().encode(password.value).length;
    if (size < 8 || size > 128 || password.value.includes('\0')) {
      error.textContent = errors['invalid-password'];
      error.hidden = false;
      return;
    }
    pending = true;
    username.disabled = password.disabled = submit.disabled = true;
    for (const tab of tabs) tab.disabled = true;
    submit.textContent = mode === 'register' ? '正在注册…' : '正在查询…';
    try {
      const response = await fetch(`/world/accounts/${mode}`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ username: username.value, password: password.value }),
        cache: 'no-store',
        credentials: 'omit',
        mode: 'same-origin',
        redirect: 'error',
        // Some browsers send Origin:null for a same-origin POST under
        // no-referrer. Send the origin only, never a path or query.
        referrerPolicy: 'strict-origin',
      });
      const account = await response.json();
      if (!response.ok) throw new Error(errors[account.error] || '请求失败，请稍后重试。');
      if (!/^[0-9a-f]{64}$/.test(account.token)) throw new Error('账号服务返回了无效 Token。');
      resultToken = account.token;
      document.getElementById('result-title').textContent =
        mode === 'register' ? '账号已创建' : '已找到账号';
      document.getElementById('result-name').textContent = account.username;
      password.value = '';
      result.hidden = false;
      result.scrollIntoView({ block: 'nearest', behavior: 'smooth' });
    } catch (failure) {
      error.textContent =
        failure instanceof TypeError ? '连接失败，请检查网络后重试。' : failure.message;
      error.hidden = false;
    } finally {
      pending = false;
      username.disabled = password.disabled = submit.disabled = false;
      for (const tab of tabs) tab.disabled = false;
      submit.textContent = mode === 'register' ? '注册账号' : '找回账号';
    }
  });
  document.getElementById('enter-game').addEventListener('click', () => {
    if (!resultToken) return;
    const status = document.getElementById('entry-status');
    try {
      const key = 'cp6_player_id';
      const current = window.localStorage.getItem(key);
      if (current && current !== resultToken) {
        status.textContent = '此浏览器已有其他存档，已保留。请用另一个浏览器或独立浏览器配置登录新账号。';
        return;
      }
      window.localStorage.setItem(key, resultToken);
      if (window.localStorage.getItem(key) !== resultToken) throw new Error('Storage unavailable');
      window.location.replace('/');
    } catch {
      status.textContent = '无法保存登录状态。请允许本站使用浏览器存储后重试。';
    }
  });
  window.addEventListener('pagehide', () => { reset(); password.value = ''; });
})();
