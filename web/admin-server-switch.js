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
    return players.filter(p=>(!playerState.value || (playerState.value==='online'?p.online:p.state===playerState.value)) &&
      (!key || (p.name+' '+p.id).toLowerCase().includes(key)));
  };
  const stateLabels={ready:'未解锁',queued:'等待重新登录',unlocked:'已解锁'};
  function drawPlayers() {
    bulkCount.textContent='已选 '+chosen.size+' / 100';
    unlock.disabled=!!bulkRequest || !bulkCsrf || !chosen.size;
    choose.disabled=!!bulkRequest || !bulkCsrf || chosen.size>=100 ||
      !matches().some(p=>p.state==='ready' && !chosen.has(p.id));
    clear.disabled=!!bulkRequest || !chosen.size;
    bulkRefresh.disabled=!!bulkRequest;
    const found=matches();
    ui('players-more').hidden=found.length<=playerRows;
    const rows=found.slice(0,playerRows).map(p=>{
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
      const card=document.createElement('div'), gear=document.createElement('button');
      card.className='preview-player-entry';
      gear.type='button';gear.textContent='装备';gear.setAttribute('aria-label','查看 '+person(p)+' 的装备');
      gear.onclick=()=>readItems(p.id);
      card.append(row,gear);
      return card;
    });
    list.replaceChildren(...rows);
  }
  async function requestPlayers(selection) {
    if (!selected || workspace.hidden || bulkRequest || (selection&&!bulkCsrf)) return;
    const controller=new AbortController();
    bulkRequest=controller;
    const timer=setTimeout(()=>controller.abort(),selection?7000:60000);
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
        // Cursor requests have a stable public-ID order. One page at a time
        // keeps each gateway visit bounded even on an open registration server.
        const all=[...data.players];
        let after=data.next;
        while(after) {
          bulkStatus.textContent='已读取 '+all.length+' 位新服玩家…';
          const next=await fetch('preview/players',{signal:controller.signal,credentials:'same-origin',cache:'no-store',
            headers:{'x-florr-roster-after':after}});
          if(!next.ok) throw Error(next.status===401?'expired':'unavailable');
          const page=await next.json();
          if(bulkRequest!==controller) return;
          if(page.csrf!==bulkCsrf || (page.next && page.next<=after)) throw Error('unavailable');
          all.push(...page.players);
          after=page.next;
        }
        players=all.sort((a,b)=>Number(b.online)-Number(a.online)||a.name.localeCompare(b.name)||a.id.localeCompare(b.id));
        playerRows=80;
        const valid=new Set(players.map(p=>p.id));
        for(const id of chosen) if(!valid.has(id)) chosen.delete(id);
        bulkStatus.textContent=players.length?'共 '+players.length+' 位新服玩家。':'暂无有存档的新服玩家。';
      }
      census();
    } catch(e) {
      if(bulkRequest!==controller) return;
      bulkCsrf=null;
      ui('census-note').textContent='名单获取失败，请刷新';
      if(e.message==='expired') {chosen.clear();players=[];csrf=null;resetControls();}
      bulkStatus.textContent=e.message==='expired'?'管理员登录已失效。':
        selection?'暂时无法确认解锁结果。先刷新列表再重试。':'无法读取新服玩家列表。';
    } finally {
      clearTimeout(timer);
      if(bulkRequest===controller){bulkRequest=undefined;drawPlayers();}
    }
  }
  bulk.addEventListener('toggle',()=>{if(bulk.open) void requestPlayers();});
  filter.addEventListener('input',()=>{playerRows=80;drawPlayers();});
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
  // Separate state, DOM, endpoint and selection for the candidate. Never
  // dispatch into the legacy panel, even while switching or logging out.
  const ui=name=>el('admin-preview-'+name);
  const controls=ui('controls'), result=ui('result'), owner=ui('owner'), map=ui('map');
  const playerState=ui('player-state'), editor=ui('editor'), monsters=ui('monsters');
  const choice=(value,name)=>new Option(name,String(value));
  function options(select,entries,prefer=select.value) {
    select.replaceChildren(...entries);
    if(entries.some(o=>o.value===String(prefer))) select.value=String(prefer);
  }
  const person=p=>p.name+' · #'+p.id.slice(-8);
  const errors={stale:'数据已改变，请刷新后重新选择。',online:'玩家在线，暂不允许写入装备。',queued:'此账号有待生效的批量解锁，请先让玩家重新登录。',
    invalid:'输入不符合新服要求。',occupied:'该区域无法安全生成，请换一组坐标。',locked:'此槽位尚未解锁。',
    notFound:'目标已不存在，请刷新。',ownership:'数量不能少于两排槽位内的已装备数量。',cooldown:'两次公告至少间隔 5 秒。',
    expired:'管理员登录已失效，请重新登录。',unavailable:'暂时无法确认结果，请刷新核对后再试。'};
  const report=(message,error=false)=>{result.dataset.error=String(error);result.textContent=message;};
  let catalog, operation, current, world, mobs=[], expanded=false, visible=80, playerRows=80;
  const marked=new Map();
  function census() {
    const count=state=>players.filter(p=>p.state===state).length;
    ui('population').textContent=players.filter(p=>p.online).length+' / '+players.length;
    ui('unlocked').textContent=count('unlocked');
    ui('locked').textContent=count('ready');
    ui('queued').textContent='下次登录生效：'+count('queued');
    ui('census-note').textContent='有角色存档 · '+new Date().toLocaleTimeString('zh-CN',{hour12:false});
    options(owner,[choice('','选择账号…'),...players.map(p=>choice(p.id,person(p)))]);
    if(current && (owner.value!==current.id || players.find(p=>p.id===current.id)?.online!==current.online)) clearEditor();
  }
  function clearEditor() {
    current=undefined;
    editor.disabled=true;
    for(const id of ['owned','slot','petal','petal-tier']) ui(id).replaceChildren();
    ui('amount').value='';
    ui('item-info').textContent='在玩家列表选择「装备」或在此选择账号。';
  }
  function clearMobs() {
    marked.clear(); mobs=[]; world=undefined; expanded=false; visible=80;
    drawMobs();
  }
  function resetControls() {
    operation?.abort();
    operation=undefined;
    controls.disabled=true;
    catalog=null;
    displayDensity();
    clearEditor();
    clearMobs();
    owner.replaceChildren();
    ui('worlds').replaceChildren();
    for(const id of ['population','unlocked','locked','super']) ui(id).textContent='—';
    ui('queued').textContent='下次登录生效：—';
    ui('census-note').textContent='按有角色的存档统计';
    ui('message').value='';
    previewNotice();
    report('');
  }
  async function runControl(work) {
    if(operation || !csrf || !selected || workspace.hidden) return;
    const controller=new AbortController();
    operation=controller;
    controls.disabled=true;
    refresh.disabled=true;
    const timer=setTimeout(()=>controller.abort(),9000);
    const command=async (action,fields={})=>{
      if(operation!==controller || !selected || !csrf || workspace.hidden) throw Error('expired');
      const body=action==='catalog'?{action}:{action,epoch:catalog.epoch,...fields};
      const res=await fetch('preview/control',{method:'POST',credentials:'same-origin',cache:'no-store',
        headers:{'content-type':'application/json','x-florr-instance-csrf':csrf},
        body:JSON.stringify(body),signal:controller.signal});
      if(res.status===401 || res.status===403) throw Error('expired');
      const data=await res.json();
      if(operation!==controller || !selected || workspace.hidden) throw Error('expired');
      if(!res.ok) throw Error(data.error||'unavailable');
      return data;
    };
    try {await work(command);}
    catch(error) {
      if(operation!==controller) return;
      if(error.message==='expired') {
        admissions(null,'接入控制已锁定');
        bulkCsrf=null;
        chosen.clear(); players=[]; drawPlayers(); resetControls();
        refresh.disabled=false;
      }
      report(errors[error.message]||errors.unavailable,true);
    } finally {
      clearTimeout(timer);
      if(operation===controller){
        operation=undefined;
        controls.disabled=!catalog||!csrf;
        refresh.disabled=!!request;
      }
    }
  }
  const rarity=i=>catalog?.rarities[i]||String(i);
  const definition=d=>d.name+' · '+d.sid+' #'+d.id;
  const byName=(a,b)=>a.name.localeCompare(b.name)||a.id-b.id;
  const tiers=(select,definitions,type)=>options(select,
    (definitions.find(d=>d.id===Number(type))?.rarities||[]).map(i=>choice(i,rarity(i))));
  function drawWorlds() {
    ui('super').textContent=catalog.worlds.reduce((sum,m)=>sum+m.super,0);
    ui('worlds').replaceChildren(...catalog.worlds.map(stats=>{
      const button=document.createElement('button'), amount=document.createElement('b'), notes=document.createElement('small');
      button.type='button';
      amount.textContent=stats.super+' S';
      notes.textContent=stats.entities+' 实体 · Tick '+stats.tick;
      button.append(amount,stats.map,notes);
      button.onclick=()=>{
        if(!catalog||operation) return;
        map.value=stats.map;
        const already=monsters.open;
        monsters.open=true;
        clearMobs();
        if(already) void refreshMobs();
        monsters.scrollIntoView({block:'start'});
      };
      return button;
    }));
  }
  function syncCatalog() {
    return runControl(async command=>{
      report('正在读取新服设置…');
      catalog=null;
      clearMobs();
      clearEditor();
      catalog=await command('catalog');
      catalog.mobs.sort(byName); catalog.petals.sort(byName);
      options(map,catalog.maps.map(id=>choice(id,id)),map.value||'garden');
      options(ui('kind'),catalog.mobs.map(d=>choice(d.id,definition(d))));
      ui('kind').onchange();
      let fold='4';
      try {fold=localStorage.getItem('florr.preview.mob-fold')??fold;} catch{}
      options(ui('fold'),[choice(-1,'不折叠'),...catalog.rarities.map((name,i)=>choice(i,name+' 及以下'))],fold);
      for(const key of ['tp','drop']) ui(key).value=catalog[key];
      displayDensity(catalog.highZoneDensityPercent);
      drawWorlds();
      if(monsters.open) await loadMobs(command);
      report('');
    });
  }

  function displayDensity(percent) {
    ui('density-row').hidden=!Number.isInteger(percent);
    ui('density').value=percent??'';
    ui('density-live').textContent=Number.isInteger(percent)?'新服当前 '+percent/100+' 倍':'';
  }
  ui('density-default').onclick=()=>{ui('density').value=250;};
  for(const [id,key,name,action,unit] of [
    ['tp','tp','满级 TP 上限','set-talent-limit',''],
    ['drop','drop','基础掉落倍率','set-drop-multiplier',''],
    ['density','highZoneDensityPercent','高等级区刷怪密度','set-high-zone-density','%'],
  ]){
    const field=ui(id);
    ui(id+'-save').onclick=()=>{
      const value=field.valueAsNumber, expected=catalog?.[key];
      if(!Number.isInteger(expected)||!field.reportValidity()||value===expected) return;
      if(!confirm('将新服'+name+'从 '+expected+unit+' 改为 '+value+unit+'？')) {
        field.value=expected;
        return;
      }
      void runControl(async command=>{
        const data=await command(action,{value,expected});
        catalog[key]=data.value;
        if(id==='density') displayDensity(data.value);
        report('已保存新服'+name+'：'+data.value+unit+'。');
      });
    };
  }

  function previewNotice() {
    const message=ui('message').value.trim();
    const bytes=new TextEncoder().encode(message).length;
    ui('bytes').textContent=bytes+' / 240 字节';
    ui('message-preview').textContent='[公告] '+(message||'文字预览');
    ui('message-preview').style.color=ui('color').value;
    ui('broadcast').disabled=!bytes||bytes>240;
  }
  ui('message').oninput=ui('color').oninput=previewNotice;
  ui('broadcast').onclick=()=>{
    const message=ui('message').value.trim(),color=ui('color').value;
    if(!message||!confirm('向新服游戏中的所有玩家发送以下公告？\n'+message)) return;
    void runControl(async command=>{
      const sent=await command('broadcast-notice',{message,color});
      report('已投递给 '+sent.recipients+' 位新服玩家。');
      ui('message').value='';
      previewNotice();
    });
  };

  // Inventory counts include all equipped copies. Use fixed server slots,
  // not the compact two-row layout employed by the player's game client.
  const slotLabel=n=>(n>=10?'备用':'主槽')+' '+(n%10+1);
  const itemLabel=(type,rank)=>(catalog.petals.find(d=>d.id===type)?.name||'#'+type)+' · '+rarity(rank);
  function pickItem(type,rank) {
    if(!current) return;
    ui('petal').value=type;
    ui('petal').onchange();
    ui('petal-tier').value=rank;
    ui('petal-tier').onchange();
  }
  ui('petal').onchange=()=>{
    tiers(ui('petal-tier'),catalog.petals,ui('petal').value);
    ui('petal-tier').onchange();
  };
  ui('petal-tier').onchange=()=>{
    if(!current) return;
    const type=Number(ui('petal').value), rank=Number(ui('petal-tier').value);
    ui('amount').value=current.items.find(t=>t[0]===type&&t[1]===rank)?.[2]??0;
    ui('owned').value=type+':'+rank;
    if(!ui('owned').value) ui('owned').value='';
  };
  ui('owned').onchange=()=>{
    if(ui('owned').value) pickItem(...ui('owned').value.split(':').map(Number));
  };
  ui('slot').onchange=()=>{
    const slot=ui('slot').value;
    const equipped=slot!==''&&current?.equipped.find(t=>t[0]===Number(slot));
    ui('unequip').disabled=!equipped || ui('store').disabled;
    if(equipped) pickItem(equipped[1],equipped[2]);
  };
  async function loadItems(command,id) {
    clearEditor();
    const p=players.find(p=>p.id===id);
    if(!p) throw Error('notFound');
    const data=await command('inventory',{id});
    if(owner.value!==id) return;
    current=data;
    const canEdit=!current.online&&p.state!=='queued';
    editor.disabled=false;
    ui('store').disabled=!canEdit;
    ui('amount').readOnly=!canEdit;
    ui('item-info').textContent=person(p)+' · '+(current.online?'在线，只读':p.state==='queued'?'待解锁，只读':'离线，可编辑');
    const slots=[choice('','只改库存')];
    for(let n=0;n<20;n++){
      if(n%10>=data.slots) continue;
      const worn=data.equipped.find(t=>t[0]===n);
      slots.push(choice(n,slotLabel(n)+' · '+(worn?itemLabel(worn[1],worn[2]):'空')));
    }
    options(ui('slot'),slots,'');
    options(ui('petal'),catalog.petals.map(d=>choice(d.id,definition(d))));
    options(ui('owned'),[choice('','查找已拥有的花瓣…'),...data.items.map(([type,rank,n])=>
      choice(type+':'+rank,itemLabel(type,rank)+' × '+n))]);
    ui('petal').onchange();
    ui('slot').onchange();
  }
  function readItems(id) {
    if(!id||!catalog||operation) return;
    owner.value=id;
    ui('inventory').open=true;
    ui('inventory').scrollIntoView({block:'start'});
    void runControl(async command=>{report('正在读取装备…');await loadItems(command,id);report('');});
  }
  owner.onchange=()=>{clearEditor();if(owner.value) readItems(owner.value);};
  ui('items-read').onclick=()=>readItems(owner.value);
  function editItems(clear) {
    if(!current||current.id!==owner.value||current.online||ui('store').disabled) return;
    const id=current.id, revision=current.revision;
    const fields={id,revision};
    let description='';
    if(ui('slot').value!=='') {
      fields.slot=Number(ui('slot').value);
      description='，'+slotLabel(fields.slot);
    }
    if(clear) {
      if(fields.slot===undefined) return;
      description+=' 清空（库存不变）';
    } else {
      if(!ui('amount').reportValidity() || !ui('petal').value || !ui('petal-tier').value) return;
      fields.type=Number(ui('petal').value); fields.rarity=Number(ui('petal-tier').value);
      fields.count=ui('amount').valueAsNumber;
      description+=(fields.slot===undefined?'，':' 装上')+itemLabel(fields.type,fields.rarity)+'，总数设为 '+fields.count;
    }
    if(!confirm('新服 '+person(players.find(p=>p.id===id))+description+'？')) return;
    void runControl(async command=>{
      await command(clear?'clear-slot':'set-item',fields);
      await loadItems(command,id);
      report('装备已保存，玩家下次登录生效。');
    });
  }
  ui('store').onclick=()=>editItems(false);
  ui('unequip').onclick=()=>editItems(true);

  const mobKey=m=>m.slot+':'+m.generation;
  const sourceName={natural:'自然',admin:'手动',other:'其他'};
  const title=m=>rarity(m.rarity)+' · '+m.name+' · '+m.sid+' #'+m.type;
  const point=(x,y)=>Math.round(x)+', '+Math.round(y);
  const subtitle=m=>sourceName[m.source]+' '+m.area+' · 当前位置 '+point(m.x,m.y)+' · 出生位置 '+point(m.bx,m.by);
  function drawMobs() {
    const query=ui('mobs-filter').value.toLowerCase().trim().split(/\s+/).filter(Boolean);
    const fold=Number(ui('fold').value);
    const hidden=!query.length?mobs.filter(m=>m.rarity<=fold).length:0;
    const filtered=mobs.filter(m=>query.length?query.every(part=>(title(m)+' '+subtitle(m)).toLowerCase().includes(part)):
      expanded||m.rarity>fold);
    const rows=filtered.slice(0,visible), toggle=ui('toggle');
    toggle.hidden=!hidden;
    toggle.textContent=(expanded?'收起':'展开')+'低等级 '+hidden+' 只';
    toggle.setAttribute('aria-expanded',String(expanded));
    ui('mobs-count').textContent='显示 '+rows.length+' / '+filtered.length+' · 地图共 '+mobs.length+' 只';
    ui('more').hidden=filtered.length<=visible;
    ui('mob-list').replaceChildren(...rows.map(m=>{
      const row=document.createElement('button'), name=document.createElement('span'), meta=document.createElement('small');
      const key=mobKey(m), active=marked.has(key);
      row.type='button'; row.className='mob-row';
      row.setAttribute('aria-pressed',String(active));
      row.disabled=!active&&marked.size>=100;
      name.textContent=title(m); meta.textContent=subtitle(m);
      row.append(name,meta);
      row.onclick=()=>{
        if(active) marked.delete(key); else if(marked.size<100) marked.set(key,m);
        drawMobs();
        [...ui('mob-list').children].at(rows.indexOf(m))?.focus({preventScroll:true});
      };
      return row;
    }));
    ui('select').disabled=marked.size>=100||!rows.some(m=>!marked.has(mobKey(m)));
    ui('select').onclick=()=>{
      for(const m of rows) if(marked.size<100) marked.set(mobKey(m),m);
      drawMobs();
    };
    ui('reset').disabled=ui('remove').disabled=!marked.size;
    ui('remove').textContent='删除所选 '+marked.size+' / 100';
  }
  async function loadMobs(command) {
    const target=map.value;
    clearMobs();
    if(!target) return;
    const data=await command('list-mobs',{map:target});
    if(target!==map.value) return;
    world=data.world; mobs=data.mobs;
    drawMobs();
  }
  const refreshMobs=()=>runControl(async command=>{report('正在读取怪物…');await loadMobs(command);report('');});
  ui('mobs-refresh').onclick=refreshMobs;
  map.onchange=()=>{ui('mobs-filter').value='';clearMobs();void refreshMobs();};
  monsters.addEventListener('toggle',()=>{if(monsters.open&&catalog&&!operation) void refreshMobs();});
  ui('kind').onchange=()=>tiers(ui('rank'),catalog.mobs,ui('kind').value);
  ui('fold').onchange=()=>{
    try {localStorage.setItem('florr.preview.mob-fold',ui('fold').value);} catch{}
    expanded=false;visible=80;drawMobs();
  };
  ui('toggle').onclick=()=>{expanded=!expanded;visible=80;drawMobs();};
  ui('mobs-filter').oninput=()=>{visible=80;drawMobs();};
  ui('more').onclick=()=>{visible+=80;drawMobs();};
  ui('reset').onclick=()=>{marked.clear();drawMobs();};
  ui('spawn').onclick=()=>{
    const x=ui('x'),y=ui('y');
    if(!x.reportValidity()||!y.reportValidity()) return;
    if(!map.value||!ui('kind').value||!ui('rank').value) return;
    if(Boolean(x.value)!==Boolean(y.value)){report('请同时填写 X、Y，或一起留空。',true);return;}
    const fields={map:map.value,type:Number(ui('kind').value),rarity:Number(ui('rank').value)};
    if(x.value) {fields.x=x.valueAsNumber;fields.y=y.valueAsNumber;}
    if(!confirm('在新服 '+fields.map+' 生成 '+rarity(fields.rarity)+' '+ui('kind').selectedOptions[0].text+'？')) return;
    void runControl(async command=>{
      const {mob}=await command('spawn-mob',fields);
      await loadMobs(command);
      const fresh=await command('catalog');
      if(fresh.epoch!==catalog.epoch) throw Error('stale');
      catalog.worlds=fresh.worlds;
      drawWorlds();
      report('已在 '+fields.map+'（'+point(mob.x,mob.y)+'）生成 '+title(mob)+'。');
    });
  };
  ui('remove').onclick=()=>{
    if(!marked.size||!world) return;
    const selection=[...marked.values()];
    const hint=selection.slice(0,3).map(title).join('、')+(selection.length>3?' 等':'');
    if(!confirm('删除新服 '+map.value+' 中所选 '+selection.length+' 只怪物（含筛选后隐藏的选择）？\n'+hint)) return;
    void runControl(async command=>{
      const data=await command('remove-mobs',{map:map.value,world,mobs:selection.map(m=>[m.slot,m.generation])});
      await loadMobs(command);
      const fresh=await command('catalog');
      if(fresh.epoch!==catalog.epoch) throw Error('stale');
      catalog.worlds=fresh.worlds;
      drawWorlds();
      report('已删除 '+data.removed+' 只新服怪物。');
    });
  };

  playerState.onchange=()=>{playerRows=80;drawPlayers();};
  ui('players-more').onclick=()=>{playerRows+=80;drawPlayers();};
  ui('locked-link').onclick=()=>{
    bulk.open=true;filter.value='';playerState.value='ready';playerRows=80;drawPlayers();
    bulk.scrollIntoView({block:'start'});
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
      resetControls();
      playerState.value='';filter.value='';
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
        resetControls();
        bulkCsrf=null;players=[];chosen.clear();drawPlayers();
        setLink(null);
        return;
      }
      if (!response.ok) throw Error('preview response unavailable');
      const data = await response.json();
      if (request !== control) return;
      if (read) {
        state.textContent = Object.hasOwn(labels,data.state) ? labels[data.state] : labels.unavailable;
        if (Number.isInteger(data.limit)) limit.textContent = `最多同时接入 ${data.limit} 位授权玩家，不是在线人数。`;
        else if(data.state==='verified') limit.textContent='公开多人模式 · 未设置固定人数上限。';
        else limit.textContent='接入状态不可用。';
        setLink(data.state === 'verified' ? data.url : null);
        admissions(data.admission);
        if(csrf) {void syncCatalog();void requestPlayers();}
        else resetControls();
      } else admissions(data);
    } catch {
      if (request !== control) return;
      if (read) state.textContent = '无法读取新版状态';
      admissions(null,'无法确认当前结果，请刷新后重试');
      resetControls();
    } finally {
      clearTimeout(timeout);
      if (request === control) {
        request = undefined;
        refresh.disabled = !!operation;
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
