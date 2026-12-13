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
  const bulk=el('admin-preview-bulk'), filter=el('admin-preview-player-filter');
  const list=el('admin-preview-player-list'), bulkStatus=el('admin-preview-player-status');
  const bulkCount=el('admin-preview-player-count'), bulkRefresh=el('admin-preview-player-refresh');
  const choose=el('admin-preview-player-select'), clear=el('admin-preview-player-clear');
  const unlock=el('admin-preview-player-unlock'), fill=el('admin-preview-player-talents');
  const chosen=new Set();
  let players=[], bulkRequest, bulkCsrf;
  const matches=()=>{
    const key=filter.value.trim().toLowerCase();
    return players.filter(p=>!key || (p.name+' '+p.id).toLowerCase().includes(key));
  };
  const stateLabels={ready:'未解锁',queued:'等待重新登录',unlocked:'已解锁'};
  function drawPlayers() {
    bulkCount.textContent='已选 '+chosen.size+' / 100';
    unlock.disabled=!!bulkRequest || !bulkCsrf || !chosen.size;
    choose.disabled=!!bulkRequest || !bulkCsrf || chosen.size>=100 ||
      !matches().some(p=>p.state==='ready' && !chosen.has(p.id));
    clear.disabled=!!bulkRequest || !chosen.size;
    bulkRefresh.disabled=!!bulkRequest;
    const rows=matches().map(p=>{
      const row=document.createElement('label');
      const check=document.createElement('input');
      row.className='preview-player-row'; check.type='checkbox';
      check.checked=chosen.has(p.id);
      check.disabled=!!bulkRequest || !bulkCsrf || (chosen.size>=100&&!check.checked);
      check.onchange=()=>{
        if(check.checked && chosen.size<100) chosen.add(p.id); else chosen.delete(p.id);
        unlock.disabled=!chosen.size || !bulkCsrf;
        bulkCount.textContent='已选 '+chosen.size+' / 100';
        clear.disabled=!chosen.size;
        for(const input of list.querySelectorAll('input[type=checkbox]')) input.disabled=chosen.size>=100 && !input.checked;
        choose.disabled=chosen.size>=100 || !matches().some(p=>p.state==='ready'&&!chosen.has(p.id));
      };
      const info=document.createElement('span'), name=document.createElement('strong'), meta=document.createElement('small');
      name.textContent=p.name;
      meta.textContent='Lv '+p.level+' · '+(p.online?'在线':'离线')+' · '+(stateLabels[p.state]??'未知')+' · #'+p.id.slice(-8);
      info.append(name,meta); row.append(check,info);
      return row;
    });
    list.replaceChildren(...rows);
  }
  async function requestPlayers(selection) {
    if (!selected || workspace.hidden || !bulk.open || bulkRequest || (selection&&!bulkCsrf)) return;
    const controller=new AbortController();
    bulkRequest=controller;
    const timer=setTimeout(()=>controller.abort(),7000);
    bulkStatus.textContent=selection?'正在登记解锁…':'正在加载新服玩家…';
    drawPlayers();
    try {
      const response=await fetch('preview/players'+(selection?'/unlock':''),{
        method:selection?'POST':'GET',signal:controller.signal,credentials:'same-origin',cache:'no-store',
        ...(selection?{headers:{'content-type':'application/json','x-florr-instance-csrf':bulkCsrf},
          body:JSON.stringify(selection)}:{})
      });
      if (bulkRequest!==controller) return;
      if(!response.ok) throw Error(response.status===401?'expired':'unavailable');
      const data=await response.json();
      if(bulkRequest!==controller) return;
      if(selection) {
        const ok=data.results.filter(p=>p.state==='queued');
        for(const p of ok) chosen.delete(p.id);
        players=players.map(p=>ok.some(x=>x.id===p.id)?{...p,state:'queued'}:p);
        bulkStatus.textContent='已登记 '+ok.length+' 人，跳过 '+(data.results.length-ok.length)+' 人。下次登录生效。';
      } else {
        bulkCsrf=data.csrf;
        players=data.players;
        const valid=new Set(players.map(p=>p.id));
        for(const id of chosen) if(!valid.has(id)) chosen.delete(id);
        bulkStatus.textContent=players.length?'共 '+players.length+' 位新服玩家。':'暂无有存档的新服玩家。';
      }
    } catch(e) {
      if(bulkRequest!==controller) return;
      bulkCsrf=null;
      bulkStatus.textContent=e.message==='expired'?'管理员登录已失效。':
        selection?'暂时无法确认解锁结果。先刷新列表再重试。':'无法读取新服玩家列表。';
    } finally {
      clearTimeout(timer);
      if(bulkRequest===controller){bulkRequest=undefined;drawPlayers();}
    }
  }
  bulk.addEventListener('toggle',()=>{if(bulk.open) void requestPlayers();});
  filter.addEventListener('input',drawPlayers);
  bulkRefresh.onclick=()=>requestPlayers();
  choose.onclick=()=>{for(const p of matches()) if(p.state==='ready'&&chosen.size<100) chosen.add(p.id);drawPlayers();};
  clear.onclick=()=>{chosen.clear();drawPlayers();};
  unlock.onclick=()=>{
    if(!chosen.size || !bulkCsrf || bulkRequest) return;
    const fillTalents=fill.checked;
    const names=players.filter(p=>chosen.has(p.id)).slice(0,5).map(p=>p.name).join('、');
    const rest=chosen.size>5?' 等':'';
    if(confirm('解锁所选 '+chosen.size+' 位新服玩家（'+names+rest+'）'+(fillTalents?'并点满天赋':'')+
       '？下次登录生效。')) void requestPlayers({ids:[...chosen],fillTalents});
  };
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
      bulkRequest?.abort();
      bulkRequest=undefined;
      bulkCsrf=null;
      players=[];
      chosen.clear();
      drawPlayers();
      request?.abort();
      request = undefined;
      refresh.disabled = false;
      csrf = null;
      setLink(null);
      admissions(null, '尚未检查');
    } else {
      if (!request) void ask();
      if (bulk.open) void requestPlayers();
    }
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
