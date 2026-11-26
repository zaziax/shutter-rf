'use strict';

/* ===========================================================================
   xmodual 门控 · 手机控制台
   ---------------------------------------------------------------------------
   纯原生 JS，无框架无构建。当前只接一台设备，3 秒轮询一次状态。
   =========================================================================== */

const $ = (sel, root = document) => root.querySelector(sel);
const $$ = (sel, root = document) => Array.prototype.slice.call(root.querySelectorAll(sel));

/* 线性图标，和底部标签栏同一套风格（stroke，不填充） */
const ICON = {
  open:
    '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" ' +
    'stroke-linecap="round" stroke-linejoin="round">' +
    '<path d="M12 16.4V6.4"/><path d="M7.6 10.8L12 6.4l4.4 4.4"/><path d="M5.6 19.4h12.8"/></svg>',

  stop:
    '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" ' +
    'stroke-linecap="round" stroke-linejoin="round">' +
    '<rect x="6.6" y="6.6" width="10.8" height="10.8" rx="2.4"/></svg>',

  close:
    '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" ' +
    'stroke-linecap="round" stroke-linejoin="round">' +
    '<path d="M12 7.6v10"/><path d="M7.6 13.2L12 17.6l4.4-4.4"/><path d="M5.6 19.4h12.8"/></svg>',

  shutter:
    '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round">' +
    '<rect x="3.2" y="4" width="17.6" height="16" rx="2.4"/>' +
    '<path d="M3.2 8.4h17.6M3.2 12.4h17.6M3.2 16.4h17.6"/></svg>',

  more:
    '<svg viewBox="0 0 24 24" fill="currentColor">' +
    '<circle cx="5" cy="12" r="1.7"/><circle cx="12" cy="12" r="1.7"/><circle cx="19" cy="12" r="1.7"/></svg>',

  remote:
    '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round">' +
    '<rect x="7" y="3" width="10" height="18" rx="2.6"/><circle cx="12" cy="7.6" r="1.5"/>' +
    '<path d="M9.6 12.6h4.8M9.6 16h4.8"/></svg>',

  radio:
    '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round">' +
    '<circle cx="12" cy="12" r="1.9"/><path d="M8.4 8.4a5.1 5.1 0 000 7.2M15.6 15.6a5.1 5.1 0 000-7.2"/>' +
    '<path d="M5.6 5.6a9 9 0 000 12.8M18.4 18.4a9 9 0 000-12.8"/></svg>',
};

const SLOT_META = {
  open: { name: '开', sub: '上升', icon: ICON.open },
  stop: { name: '停', sub: '停止', icon: ICON.stop },
  close: { name: '关', sub: '下降', icon: ICON.close },
};

const state = {
  token: localStorage.getItem('shutter_token') || '',
  detail: null,
  tab: 'devices',
  learn: null,
  busy: {},
  pollTimer: null,
  learnTimer: null,
};

/* ───────────────────────── 工具 ───────────────────────── */

function esc(s) {
  return String(s == null ? '' : s).replace(/[&<>"']/g, (c) => (
    { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]
  ));
}

let toastTimer = null;
function toast(msg) {
  const el = $('#toast');
  el.textContent = msg;
  el.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.remove('show'), 1900);
}

const ERR_TEXT = {
  unauthorized: '登录已过期，请重新登录',
  network: '网络连接失败',
  ack_timeout: '设备没有回应，检查是否在线',
  mqtt_offline: '服务端未连上 MQTT',
  not_learned: '这个按键还没学习',
  radio_fail: '射频模块异常',
  tx_fail: '发射失败',
  bad_cmd: '命令参数有误',
  device_not_found: '设备不存在',
  bad_password: '密码不对',
};
const errText = (code) => ERR_TEXT[code] || code;

function clockText(ts) {
  const d = new Date(ts);
  const p = (n) => String(n).padStart(2, '0');
  return p(d.getHours()) + ':' + p(d.getMinutes());
}

function timeAgo(ts) {
  if (!ts) return '—';
  const s = Math.max(0, (Date.now() - ts) / 1000);
  if (s < 10) return '刚刚';
  if (s < 60) return Math.floor(s) + ' 秒前';
  if (s < 3600) return Math.floor(s / 60) + ' 分钟前';
  if (s < 86400) return Math.floor(s / 3600) + ' 小时前';
  return Math.floor(s / 86400) + ' 天前';
}

function uptimeText(sec) {
  if (typeof sec !== 'number') return '—';
  const d = Math.floor(sec / 86400);
  const h = Math.floor((sec % 86400) / 3600);
  const m = Math.floor((sec % 3600) / 60);
  if (d) return d + ' 天 ' + h + ' 小时';
  if (h) return h + ' 小时 ' + m + ' 分';
  return m + ' 分钟';
}

function agoText(ms) {
  if (!(ms >= 0)) return '—';
  const s = Math.round(ms / 1000);
  if (s < 60) return s + ' 秒前';
  const m = Math.round(s / 60);
  if (m < 60) return m + ' 分钟前';
  return Math.round(m / 60) + ' 小时前';
}

function rssiText(v) {
  if (typeof v !== 'number') return '';
  if (v >= -60) return '强';
  if (v >= -72) return '良好';
  if (v >= -80) return '一般';
  return '较弱';
}

function failReason(r) {
  return { timeout: '超时没收到信号', decode: '信号无法识别', cancel: '已取消' }[r] || (r || '未知原因');
}

function txText(t) {
  return t === 'rmt' ? '硬件定时' : t === 'soft' ? '软件定时' : '—';
}

/* ───────────────────────── API ───────────────────────── */

async function api(path, options) {
  options = options || {};
  const headers = Object.assign({}, options.headers);
  if (options.body !== undefined) headers['Content-Type'] = 'application/json';
  if (state.token) headers['Authorization'] = 'Bearer ' + state.token;

  let res;
  try {
    res = await fetch(path, {
      method: options.method || 'GET',
      headers,
      body: options.body === undefined ? undefined : JSON.stringify(options.body),
    });
  } catch (e) {
    throw new Error('network');
  }

  let data = null;
  try { data = await res.json(); } catch (e) { /* 可能是空响应 */ }

  if (res.status === 401) {
    doLogout();
    throw new Error('unauthorized');
  }
  if (!res.ok || (data && data.ok === false)) {
    throw new Error((data && data.error) || 'http_' + res.status);
  }
  return data || {};
}

function devicePath(suffix) {
  return '/api/devices/' + encodeURIComponent(state.detail.device.id) + (suffix || '');
}

/* ───────────────────────── 登录 ───────────────────────── */

async function doLogin() {
  const input = $('#passwordInput');
  const btn = $('#loginBtn');
  const pwd = input.value.trim();
  $('#loginError').textContent = '';
  if (!pwd) { $('#loginError').textContent = '请输入密码'; return; }

  btn.disabled = true;
  try {
    const r = await api('/api/login', { method: 'POST', body: { password: pwd } });
    state.token = r.token;
    localStorage.setItem('shutter_token', r.token);
    input.value = '';
    showApp();
  } catch (e) {
    $('#loginError').textContent = errText(e.message);
  } finally {
    btn.disabled = false;
  }
}

function doLogout() {
  state.token = '';
  state.detail = null;
  state.learn = null;
  localStorage.removeItem('shutter_token');
  stopPolling();
  closeSheet();
  showLogin();
}

function showLogin() {
  $('#loginScreen').classList.remove('hidden');
  $('#app').classList.add('hidden');
}

function showApp() {
  $('#loginScreen').classList.add('hidden');
  $('#app').classList.remove('hidden');
  setTab(state.tab);
  startPolling();
  refresh();
}

/* ───────────────────────── 数据刷新 ───────────────────────── */

function startPolling() {
  stopPolling();
  state.pollTimer = setInterval(refresh, 3000);
}

function stopPolling() {
  if (state.pollTimer) {
    clearInterval(state.pollTimer);
    state.pollTimer = null;
  }
}

async function refresh() {
  try {
    const list = await api('/api/devices');
    const first = (list.devices || [])[0];
    state.detail = first ? await api('/api/devices/' + encodeURIComponent(first.id)) : null;
    checkLearnResult();
    renderAll();
  } catch (e) {
    if (e.message !== 'unauthorized') console.warn('[refresh]', e.message);
  }
}

/* ───────────────────────── 渲染 ───────────────────────── */

function renderAll() {
  renderDevice();
  renderLogs();
  renderSettings();
}

function currentSlots() {
  const p = state.detail && state.detail.state && state.detail.state.payload;
  const arr = (p && p.slots) || [];
  return ['open', 'stop', 'close'].map((id) => {
    const found = arr.filter((x) => x.id === id)[0];
    return found || { id: id, learned: false };
  });
}

function renderDevice() {
  const host = $('#deviceList');
  const d = state.detail;

  if (!d) {
    host.innerHTML = '<div class="card"><div class="log-empty">正在连接设备…</div></div>';
    return;
  }

  const st = d.state || {};
  const p = st.payload || {};
  const online = !!st.online;
  const beat = st.updated_at
    ? (online ? '心跳 ' : '最后在线 ') + agoText(Date.now() - st.updated_at)
    : '';
  const slots = currentSlots();
  const anyUnlearned = slots.some((s) => !s.learned);

  // 未学习的第一个槽位加高亮，引导用户从这里开始
  let guided = false;
  const slotHtml = slots.map((s) => {
    const meta = SLOT_META[s.id];
    let cls = 'slot ' + s.id + (s.learned ? '' : ' unlearned') + (state.busy[s.id] ? ' sending' : '');
    if (!online) {
      cls += ' offline';
    } else if (!s.learned && !guided) {
      cls += ' guide';
      guided = true;
    }
    return '<button class="' + cls + '" data-slot="' + s.id + '">' +
      '<span class="ico">' + meta.icon + '</span>' +
      '<span class="label">' +
        '<span class="name">' + meta.name + '</span>' +
        '<span class="sub">' + meta.sub + '</span>' +
      '</span>' +
      '<span class="code' + (s.learned ? '' : ' learn') + '">' +
        esc(s.learned ? (s.code || '') : '点击学习') +
      '</span>' +
      '</button>';
  }).join('');

  host.innerHTML =
    '<div class="card device-card">' +
      '<div class="device-head">' +
        '<div class="device-avatar' + (online ? '' : ' off') + '">' + ICON.shutter + '</div>' +
        '<div class="device-meta">' +
          '<div class="device-name">' + esc(d.device.name || d.device.id) + '</div>' +
          '<div class="device-sub"><span class="dot' + (online ? ' on' : '') + '"></span>' +
            (online ? '在线' : '离线') +
            (online && typeof p.rssi === 'number' ? ' · 信号' + rssiText(p.rssi) : '') +
            (beat ? ' · ' + beat : '') +
          '</div>' +
        '</div>' +
        '<button class="more-btn" data-action="more">' + ICON.more + '</button>' +
      '</div>' +
      '<div class="slot-row">' + slotHtml + '</div>' +
      '<p class="hint">' +
        (!online
          ? '设备离线，暂时无法操作'
          : anyUnlearned
            ? '点「点击学习」的按键，按一下原遥控器即可'
            : '按一下即可，门会自动走完全程') +
      '</p>' +
    '</div>';
}

function row(k, v) {
  return '<div class="info-row"><span>' + esc(k) + '</span><span class="info-val">' + esc(v) + '</span></div>';
}

function eventLine(e) {
  const p = e.payload || {};
  const name = p.slot && SLOT_META[p.slot] ? SLOT_META[p.slot].name : '';
  switch (e.type) {
    case 'boot':
      return '设备启动' + (p.radio === 'fail' ? ' <span class="em">射频异常</span>' : '');
    case 'learned':
      return name + ' 学习成功 <span class="em">' + esc(p.code || '') + '</span>';
    case 'learn_failed':
      return name + ' 学习失败 <span class="em">' + esc(failReason(p.reason)) + '</span>';
    case 'tx':
      return name + (p.ok ? ' 已发送' : ' 发送失败') + (p.repeats ? ' <span class="em">×' + p.repeats + '</span>' : '');
    default:
      return esc(e.type);
  }
}

function renderLogs() {
  const box = $('#logTerm');
  if (!box) return;
  const events = (state.detail && state.detail.events) || [];

  if (!events.length) {
    box.innerHTML = '<div class="term-line term-dim">$ 暂无记录</div>';
    return;
  }
  box.innerHTML = events.slice(0, 50).map((e) => {
    const cls = e.type === 'learn_failed' ? 'term-err' : (e.type === 'tx' ? 'term-ok' : '');
    return '<div class="term-line ' + cls + '">' +
      '<span class="term-time">' + clockText(e.ts) + '</span>' +
      '<span class="term-text">' + eventLine(e) + '</span></div>';
  }).join('');
}

async function clearLogs() {
  if (!state.detail) return;
  if (!window.confirm('清空全部日志？该操作不可恢复。')) return;
  try {
    await api(devicePath('/events'), { method: 'DELETE' });
    state.detail.events = [];
    renderLogs();
    toast('日志已清空');
  } catch (e) {
    toast(errText(e.message));
  }
}

function renderSettings() {
  const d = state.detail;
  const st = (d && d.state) || {};
  const p = st.payload || {};

  $('#setName').textContent = d ? (d.device.name || d.device.id) : '—';
  $('#setId').textContent = d ? d.device.id : '—';
  $('#setUpdated').textContent = st.updated_at ? timeAgo(st.updated_at) : '';

  $('#statusList').innerHTML =
    row('当前频率', typeof p.freq === 'number' ? p.freq.toFixed(2) + ' MHz' : '—') +
    row('发射方式', txText(p.tx)) +
    row('WiFi 信号', typeof p.rssi === 'number' ? p.rssi + ' dBm' : '—') +
    row('运行时间', uptimeText(p.uptime)) +
    row('射频模块', p.radio === 'ok' ? '正常' : p.radio === 'fail' ? '异常' : '—');
}

/* ───────────────────────── 弹层 ───────────────────────── */

function openSheet(html) {
  $('#sheetBody').innerHTML = html;
  $('#sheetMask').classList.remove('hidden');
}

function closeSheet() {
  $('#sheetMask').classList.add('hidden');
  $('#sheetBody').innerHTML = '';
  if (state.learnTimer) {
    clearInterval(state.learnTimer);
    state.learnTimer = null;
  }
}

function openMoreSheet() {
  const d = state.detail;
  if (!d) return;
  const slots = currentSlots();

  const items = slots.map((s) =>
    '<button class="sheet-item" data-action="learn" data-slot="' + s.id + '">' +
      '<span class="si-ico">' + SLOT_META[s.id].icon + '</span>' +
      '<span>学习「' + SLOT_META[s.id].name + '」</span>' +
      '<span class="si-code">' + esc(s.learned ? s.code : '未学习') + '</span>' +
    '</button>'
  ).join('');

  openSheet(
    '<div class="sheet-title">' + esc(d.device.name || d.device.id) + '</div>' +
    '<div class="sheet-desc">学习会覆盖该按键原来的码，按提示操作即可。</div>' +
    items +
    '<button class="sheet-item" data-action="reboot">' +
      '<span class="si-ico">' + ICON.radio + '</span><span>重启设备</span></button>' +
    '<button class="sheet-cancel" data-action="close-sheet">取消</button>'
  );
}

function openLearnSheet(slot) {
  openSheet(
    '<div class="learn-wait">' +
      '<div class="learn-ring">' + ICON.remote + '</div>' +
      '<div class="learn-title">学习「' + SLOT_META[slot].name + '」</div>' +
      '<div class="learn-sub">把原遥控器对准设备，<br>按一下对应的按键</div>' +
      '<div class="learn-count" id="learnCount">等待信号…</div>' +
      '<button class="sheet-cancel" id="learnCancel">取消</button>' +
    '</div>'
  );
  $('#learnCancel').onclick = cancelLearn;
  startLearn(slot);
}

async function startLearn(slot) {
  const events = (state.detail && state.detail.events) || [];
  const baseline = events.length ? events[0].id : 0;

  try {
    await api(devicePath('/cmd'), {
      method: 'POST',
      body: { cmd: 'learn', args: { slot: slot, timeout: 60000 } },
    });
  } catch (e) {
    closeSheet();
    toast(errText(e.message));
    return;
  }

  state.learn = { slot: slot, baseline: baseline };
  tickLearnCountdown();
}

function tickLearnCountdown() {
  if (state.learnTimer) clearInterval(state.learnTimer);
  const startedAt = Date.now();
  state.learnTimer = setInterval(function () {
    if (!state.learn) {
      clearInterval(state.learnTimer);
      state.learnTimer = null;
      return;
    }
    const el = document.getElementById('learnCount');
    const left = 60 - Math.floor((Date.now() - startedAt) / 1000);
    if (el) el.textContent = left > 0 ? left + ' 秒后超时' : '即将超时…';
    if (left <= 0) {
      state.learn = null;
      closeSheet();
      toast('学习超时，请靠近设备重试');
    }
  }, 1000);
}

function checkLearnResult() {
  const L = state.learn;
  if (!L) return;
  const events = (state.detail && state.detail.events) || [];
  const hit = events.filter(function (e) {
    return e.id > L.baseline && (e.type === 'learned' || e.type === 'learn_failed');
  })[0];
  if (!hit) return;

  state.learn = null;
  closeSheet();
  if (hit.type === 'learned') {
    toast('「' + SLOT_META[L.slot].name + '」学习成功');
  } else {
    toast('学习失败：' + failReason(hit.payload && hit.payload.reason));
  }
}

async function cancelLearn() {
  state.learn = null;
  closeSheet();
  try {
    await api(devicePath('/cmd'), { method: 'POST', body: { cmd: 'cancel' } });
  } catch (e) { /* 取消失败不影响本地状态 */ }
  toast('已取消');
}

/* ───────────────────────── 动作 ───────────────────────── */

function flashDone(slot) {
  const el = document.querySelector('.slot[data-slot="' + slot + '"]');
  if (!el) return;
  el.classList.add('done');
  setTimeout(function () { el.classList.remove('done'); }, 700);
}

async function handleSlot(slot) {
  if (state.busy[slot] || state.learn) return;

  const st = state.detail && state.detail.state;
  if (!st || !st.online) {
    toast('设备离线，无法操作');
    return;
  }

  const s = currentSlots().filter((x) => x.id === slot)[0];
  if (!s || !s.learned) {
    openLearnSheet(slot);
    return;
  }

  state.busy[slot] = true;
  renderDevice();

  let ok = false;
  try {
    await api(devicePath('/cmd'), { method: 'POST', body: { cmd: 'press', args: { slot: slot } } });
    ok = true;
    toast(SLOT_META[slot].name + ' 已发送');
  } catch (e) {
    toast(errText(e.message));
  } finally {
    state.busy[slot] = false;
    renderDevice();
  }
  if (ok) flashDone(slot);
}

async function sendSimple(cmd, okText) {
  try {
    await api(devicePath('/cmd'), { method: 'POST', body: { cmd: cmd } });
    toast(okText);
  } catch (e) {
    toast(errText(e.message));
  }
}

function handleAction(action, el) {
  switch (action) {
    case 'more':
      openMoreSheet();
      break;

    case 'learn':
      closeSheet();
      setTimeout(function () { openLearnSheet(el.dataset.slot); }, 230);
      break;

    case 'reboot':
      if (confirm('确定重启设备？')) {
        closeSheet();
        sendSimple('reboot', '已发送重启命令');
      }
      break;

    case 'close-sheet':
      closeSheet();
      break;

    case 'clear-logs':
      clearLogs();
      break;

    default:
      break;
  }
}

/* ───────────────────────── 标签栏 ───────────────────────── */

function setTab(tab) {
  state.tab = tab;
  $$('.tab').forEach(function (t) { t.classList.toggle('active', t.dataset.tab === tab); });
  $('#pageDevices').classList.toggle('hidden', tab !== 'devices');
  $('#pageSettings').classList.toggle('hidden', tab !== 'settings');
}

/* ───────────────────────── 事件绑定 ───────────────────────── */

document.addEventListener('click', function (ev) {
  const slotEl = ev.target.closest ? ev.target.closest('.slot') : null;
  if (slotEl) {
    handleSlot(slotEl.dataset.slot);
    return;
  }
  const actionEl = ev.target.closest ? ev.target.closest('[data-action]') : null;
  if (actionEl) {
    handleAction(actionEl.dataset.action, actionEl);
  }
});

$('#sheetMask').addEventListener('click', function (ev) {
  if (ev.target.id !== 'sheetMask') return;
  if (state.learn) {
    cancelLearn();
  } else {
    closeSheet();
  }
});

document.addEventListener('visibilitychange', function () {
  if (!document.hidden && state.token && !state.pollTimer) {
    startPolling();
  }
});

/* ───────────────────────── 启动 ───────────────────────── */

(function init() {
  $('#loginBtn').onclick = doLogin;
  $('#passwordInput').addEventListener('keydown', function (e) {
    if (e.key === 'Enter') doLogin();
  });
  $$('.tab').forEach(function (t) {
    t.onclick = function () { setTab(t.dataset.tab); };
  });
  $('#logoutBtn').onclick = doLogout;
  $('#setHost').textContent = location.host;

  if (state.token) {
    showApp();
  } else {
    showLogin();
  }
})();
