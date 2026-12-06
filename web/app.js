/* RF-LAB FIELD TERMINAL — transport-agnostic UI.
 * HTTP + SSE (ESP32 web server) or BLE (Android WebView bridge).
 * No external requests, no build-time framework.
 */
(() => {
  'use strict';

  const $ = (id) => document.getElementById(id);
  const hasBridge = typeof window.RFBridge !== 'undefined';
  const UI_HASH = ((document.querySelector('meta[name="rflab-ui"]') || {}).content || '--').slice(0, 8);
  const S = {
    transport: hasBridge ? 'ble' : 'http',
    connected: false,
    authed: false,
    codes: [],
    selected: 0,
    codebook: 0,
    filterGroup: '',
    search: '',
    editing: null,
    pendingNew: null,
    selectAfterId: 0,
    state: null,
    stateAt: 0,
    armed: false,
    txId: 0,
    es: null,
    logCount: 0,
    lastScan: [],
    fw: '',
    build: ''
  };

  // DIV console (hello.target === "div"): boot branch below. The C3 state
  // object above is never touched while DIV_MODE is true.
  let DIV_MODE = false;
  let divTeardown = null;

  const el = {
    clock: $('clock'), date: $('date'), uptime: $('uptime'),
    linkDot: $('linkDot'), linkLabel: $('linkLabel'),
    fw: $('fw'), net: $('net'), ble: $('ble'), modBaud: $('modBaud'), oled: $('oled'),
    armChip: $('armChip'), armDot: $('armDot'), armLabel: $('armLabel'), armBtn: $('armBtn'),
    stopBtn: $('stopBtn'), lastCode: $('lastCode'), lastBand: $('lastBand'), lastId: $('lastId'),
    listenTag: $('listenTag'), storeTag: $('storeTag'), codeList: $('codeList'), emptyState: $('emptyState'),
    newCode: $('newCode'), codeSearch: $('codeSearch'), groupChips: $('groupChips'), codebookGate: $('codebookGate'),
    codeModal: $('codeModal'), codeForm: $('codeForm'), codeName: $('codeName'), codeSym: $('codeSym'),
    codeGroup: $('codeGroup'), codeHex: $('codeHex'), codeTitle: $('codeModalTitle'),
    framePreview: $('framePreview'), codeError: $('codeError'), codeNote: $('codeNote'),
    codeDelete: $('codeDelete'), codeReset: $('codeReset'), codeSave: $('codeSave'),
    nameCount: $('nameCount'), symCount: $('symCount'), groupCount: $('groupCount'),
    symPalette: $('symPalette'), groupOptions: $('groupOptions'),
    log: $('log'), tStore: $('tStore'), tFrames: $('tFrames'), tAcks: $('tAcks'), tStray: $('tStray'),
    tUplink: $('tUplink'), tRssi: $('tRssi'), tUptime: $('tUptime'),
    helpModal: $('helpModal'), pinModal: $('pinModal'), scanModal: $('scanModal'), hwModal: $('hwModal'),
    otaModal: $('otaModal'), otaFile: $('otaFile'), otaToken: $('otaToken'), otaStart: $('otaStart'),
    otaBar: $('otaBar'), otaStatus: $('otaStatus'), buildId: $('buildId'), uiId: $('uiId'),
    pinInput: $('pinInput'), pinMsg: $('pinMsg'), scanList: $('scanList'),
    toast: $('toast'), footTail: $('footTail'), wifiForm: $('wifiForm'),
    wifiNote: $('wifiNote'), wifiClear: $('wifiClear')
  };

  const text = (node, value) => { if (node) node.textContent = value == null ? '--' : String(value); };

  function toast(message, warn) {
    if (!el.toast) return;
    el.toast.textContent = message;
    el.toast.classList.toggle('warn', !!warn);
    el.toast.hidden = false;
    clearTimeout(toast._t);
    toast._t = setTimeout(() => { el.toast.hidden = true; }, 2600);
  }

  function log(kind, message) {
    if (!el.log || message == null) return;
    const lines = String(message).replace(/\r/g, '').split('\n');
    for (const line of lines) {
      if (!line && lines.length > 1) continue;
      const row = document.createElement('div');
      row.className = 'log-line ' + (kind || 'sys');
      const t = document.createElement('time');
      const d = new Date();
      t.textContent = [d.getHours(), d.getMinutes(), d.getSeconds()].map(n => String(n).padStart(2, '0')).join(':');
      const s = document.createElement('span');
      s.textContent = line || ' ';
      row.append(t, s);
      el.log.append(row);
      S.logCount++;
    }
    while (S.logCount > 160 && el.log.firstChild) {
      el.log.removeChild(el.log.firstChild);
      S.logCount--;
    }
    const near = el.log.scrollHeight - el.log.scrollTop - el.log.clientHeight < 80;
    if (near) el.log.scrollTop = el.log.scrollHeight;
  }

  function setLink(label, dot) {
    text(el.linkLabel, label);
    if (el.linkDot) el.linkDot.className = 'dot ' + (dot || '');
  }

  function fmtUptime(ms) {
    let sec = Math.floor((ms || 0) / 1000);
    const d = Math.floor(sec / 86400); sec -= d * 86400;
    const h = Math.floor(sec / 3600); sec -= h * 3600;
    const m = Math.floor(sec / 60); sec -= m * 60;
    const hh = String(h).padStart(2, '0'), mm = String(m).padStart(2, '0'), ss = String(sec).padStart(2, '0');
    return (d ? d + 'D ' : '') + hh + ':' + mm + ':' + ss;
  }

  function tickClock() {
    const d = new Date();
    text(el.clock, d.toLocaleTimeString('zh-CN', { hour12: false }));
    text(el.date, d.toISOString().slice(0, 10) + ' // ' + ['SUN','MON','TUE','WED','THU','FRI','SAT'][d.getDay()]);
    if (S.state) {
      const extra = S.stateAt ? (performance.now() - S.stateAt) : 0;
      text(el.uptime, 'UPTIME ' + fmtUptime((S.state.uptime_ms || 0) + extra));
    }
  }
  setInterval(tickClock, 1000);
  tickClock();

  /* ---------------- transport: HTTP + SSE ---------------- */

  async function httpJSON(path, opts) {
    const r = await fetch(path, Object.assign({ cache: 'no-store' }, opts || {}));
    if (!r.ok) throw new Error('HTTP ' + r.status);
    return r.json();
  }

  async function httpRefresh() {
    try {
      const [st, codes] = await Promise.all([httpJSON('/api/state'), httpJSON('/api/codes')]);
      applyState(st);
      setCodes(codes);
      return true;
    } catch (e) {
      setLink('OFFLINE', 'bad');
      S.connected = false;
      log('warn', 'HTTP ' + e.message);
      return false;
    }
  }

  async function httpConnect() {
    try {
      const hello = await httpJSON('/api/hello');
      onHello(hello);
      await httpRefresh();
      setLink('ONLINE', 'ok');
      S.connected = true;
      openSSE();
    } catch (e) {
      setLink('OFFLINE', 'bad');
      log('warn', '无法连接 ' + location.host + ' — ' + e.message);
      setTimeout(httpConnect, 3000);
    }
  }

  function openSSE() {
    if (S.es) S.es.close();
    const es = new EventSource('/api/events');
    S.es = es;
    es.onopen = () => { setLink('ONLINE', 'ok'); S.connected = true; };
    es.onerror = () => { setLink('RECONNECT', 'warn'); S.connected = false; };
    es.addEventListener('hello', (e) => safeParse(e.data, onHello));
    es.addEventListener('state', (e) => safeParse(e.data, (m) => applyState(m.data)));
    es.addEventListener('codes', (e) => safeParse(e.data, (m) => setCodes(m.items)));
    es.addEventListener('event', (e) => safeParse(e.data, onEvent));
  }

  /* ---------------- transport: BLE bridge ---------------- */

  const ble = {
    post(obj) {
      if (!hasBridge) return;
      try { window.RFBridge.postMessage(JSON.stringify(obj)); }
      catch (e) { log('warn', 'BLE bridge: ' + e.message); }
    },
    scan() {
      if (!hasBridge) return;
      S.connected = false;
      setLink('BLE SCAN', 'warn');
      el.scanList.innerHTML = '<div class="empty">SCANNING…</div>';
      show(el.scanModal);
      ble.post({ op: 'scan' });
    },
    connect(address) {
      setLink('CONNECTING', 'warn');
      ble.post({ op: 'connect', address });
      hide(el.scanModal);
    },
    send(line) {
      if (!S.connected) { toast('BLE 未连接', true); return; }
      ble.post({ op: 'send', line });
    }
  };

  window.__rflabNative = (raw) => {
    let msg = raw;
    if (typeof raw === 'string') {
      try { msg = JSON.parse(raw); } catch (e) { log('warn', 'native parse: ' + e.message); return; }
    }
    if (!msg || typeof msg !== 'object') return;
    switch (msg.op) {
      case 'line':
        if (msg.line) handleLine(msg.line);
        break;
      case 'scan':
        S.lastScan = Array.isArray(msg.devices) ? msg.devices : [];
        renderScan();
        break;
      case 'ble':
        if (msg.state === 'connected') {
          S.connected = true;
          setLink('BLE LINK', 'ok');
          log('sys', 'BLE 已连接 ' + (msg.name || msg.address || ''));
          showPin();
        } else if (msg.state === 'disconnected') {
          S.connected = false;
          S.authed = false;
          setLink('DISCONNECTED', 'bad');
          log('warn', 'BLE 已断开');
          ble.scan();
        }
        break;
      case 'error':
        toast(msg.message || 'BLE error', true);
        log('warn', msg.message || 'BLE error');
        break;
      default:
        break;
    }
  };

  function renderScan() {
    if (!el.scanList) return;
    el.scanList.textContent = '';
    if (!S.lastScan.length) {
      const d = document.createElement('div');
      d.className = 'empty';
      d.textContent = 'NO DEVICE // 确认设备已上电并靠近';
      el.scanList.append(d);
      return;
    }
    S.lastScan.forEach((d) => {
      const row = document.createElement('div');
      row.className = 'scan-item';
      const name = document.createElement('b');
      name.textContent = d.name || '(no name)';
      const meta = document.createElement('span');
      meta.textContent = (d.address || '') + (typeof d.rssi === 'number' ? '  ' + d.rssi + ' dBm' : '');
      row.append(name, meta);
      row.addEventListener('click', () => ble.connect(d.address));
      el.scanList.append(row);
    });
  }

  /* ---------------- protocol dispatch ---------------- */

  function safeParse(raw, fn) {
    try { fn(JSON.parse(raw)); }
    catch (e) { log('warn', 'JSON: ' + e.message); }
  }

  function handleLine(line) {
    const trimmed = String(line).trim();
    if (!trimmed) return;
    safeParse(trimmed, (m) => {
      switch (m.t) {
        case 'hello': onHello(m); break;
        case 'auth':
          S.authed = !!m.ok;
          if (m.ok) { hide(el.pinModal); text(el.pinMsg, ''); log('ok', 'BLE AUTH OK'); toast('BLE 已鉴权'); }
          else { text(el.pinMsg, 'PIN 错误，剩余 ' + (m.left == null ? '?' : m.left) + ' 次'); el.pinInput.select(); }
          break;
        case 'state': applyState(m.data); break;
        case 'codes': setCodes(m.items); break;
        case 'event': onEvent(m); break;
        case 'log':
          maybeFinishNew(m.line);
          log(m.line && /ERR|WARN/.test(m.line) ? 'warn' : 'sys', m.line);
          break;
        case 'error': toast(m.line || m.error || 'error', true); log('warn', m.line || m.error || 'error'); break;
        default: break;
      }
    });
  }

  function updateCodebookGate() {
    const ok = S.codebook >= 2;
    if (el.newCode) {
      el.newCode.disabled = !ok;
      el.newCode.title = ok ? '新建自定义码' : '设备固件需 0.7.1 才支持码库编辑';
    }
    if (el.codebookGate) el.codebookGate.hidden = ok;
  }

  function onHello(m) {
    S.fw = m.fw || '';
    S.build = m.build || '';
    S.codebook = Number(m.codebook) || 0;
    updateCodebookGate();
    text(el.fw, m.fw || '--');
    text(el.buildId, S.build || '--');
    text(el.uiId, UI_HASH);
    if (m.ap_ssid) text(el.net, m.ap_ssid);
    if (m.auth === 0) {
      S.authed = false;
      showPin();
    } else {
      S.authed = true;
      hide(el.pinModal);
    }
    text(el.footTail, 'RF-LAB ' + (m.fw || '') + (S.build ? '+' + S.build : '') +
      ' // ' + S.transport.toUpperCase() + ' // ' + (m.proto || 1));
  }

  function onEvent(ev) {
    if (!ev) return;
    if (ev.t === 'log' || ev.kind === 'log') {
      maybeFinishNew(ev.line);
      log(/ERR|WARN/.test(ev.line || '') ? 'warn' : 'sys', ev.line);
      return;
    }
    switch (ev.kind) {
      case 'learn':
        updateLast(Object.assign({}, ev, { kind: 'learn' }));
        log('evt', 'LEARN #' + ev.id + '  ' + ev.band + '  ' + ev.code);
        toast('学到 #' + ev.id + '  ' + ev.code);
        break;
      case 'rx':
        updateLast(Object.assign({}, ev, { kind: 'rx' }));
        log('evt', 'RX #' + ev.id + '  ' + ev.band + '  ' + ev.code);
        break;
      case 'full':
        log('warn', 'STORE FULL  ' + ev.band + '  ' + ev.code + ' (未保存)');
        toast('码库已满，未保存', true);
        break;
      case 'tx': {
        const active = ev.tx === 'long' && ev.ok === 1;
        setTxActive(active, ev.tx, ev.id);
        const label = String(ev.tx || 'tx').toUpperCase();
        log(ev.ok ? 'ok' : 'warn', label + ' #' + ev.id + '  ' + (ev.ok ? 'OK' : 'WARN') + '  ' + ev.ms + 'ms');
        toast(label + ' #' + ev.id + ' ' + (ev.ok ? 'OK' : 'WARN'));
        break;
      }
      case 'net':
        log('sys', ev.line || 'net');
        break;
      default:
        if (ev.line) log('sys', ev.line);
        break;
    }
  }

  /* ---------------- firmware OTA (HTTP only) ---------------- */

  function otaStatus(msg, warn) {
    text(el.otaStatus, msg);
    if (el.otaStatus) el.otaStatus.classList.toggle('warn', !!warn);
  }

  function otaPct(pct) {
    if (el.otaBar) el.otaBar.style.width = Math.max(0, Math.min(100, pct)) + '%';
  }

  function openOta() {
    show(el.otaModal);
    otaPct(0);
    const bleOnly = S.transport !== 'http';
    if (el.otaStart) el.otaStart.disabled = bleOnly;
    if (el.otaFile) el.otaFile.disabled = bleOnly;
    if (el.otaToken) el.otaToken.disabled = bleOnly;
    text(el.buildId, S.build || '--');
    text(el.uiId, UI_HASH);
    otaStatus(bleOnly
      ? 'APP // BLE 不支持上传;请用浏览器打开设备 IP,或 USB 烧录'
      : 'IDLE // 串口执行 OTA 取 token', bleOnly);
  }

  function startOta() {
    if (S.transport !== 'http') return;
    const file = el.otaFile && el.otaFile.files && el.otaFile.files[0];
    if (!file) { otaStatus('ERR // 先选择 firmware.bin', true); return; }
    const token = (el.otaToken.value || '').trim().toUpperCase();
    if (!/^[0-9A-F]{8}$/.test(token)) {
      otaStatus('ERR // token 是 8 位十六进制(串口 OTA)', true);
      return;
    }
    const before = S.build || '';
    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/api/ota');
    xhr.timeout = 180000;
    xhr.setRequestHeader('X-RFLAB-OTA', token);
    xhr.setRequestHeader('Content-Type', 'application/octet-stream');
    xhr.upload.onprogress = (e) => {
      if (!e.lengthComputable) return;
      const pct = Math.round((e.loaded * 100) / e.total);
      otaPct(pct);
      otaStatus('UPLOAD ' + pct + '% // ' + Math.round(e.loaded / 1024) + ' KiB');
    };
    xhr.onload = () => {
      if (xhr.status === 200) {
        otaPct(100);
        otaStatus('OK // 设备重启中,等待新镜像…');
        log('ok', 'OTA 上传完成,等待重启');
        pollReboot(before);
      } else {
        let why = xhr.responseText || ('HTTP ' + xhr.status);
        try { why = JSON.parse(xhr.responseText).error || why; } catch (e) { /* text */ }
        otaStatus('ERR ' + why, true);
        log('warn', 'OTA ' + why);
      }
    };
    xhr.onerror = () => otaStatus('ERR // 网络中断(设备仍在旧镜像)', true);
    xhr.ontimeout = () => otaStatus('ERR // 超时(设备仍在旧镜像)', true);
    otaPct(0);
    otaStatus('UPLOAD 0% // ' + Math.round(file.size / 1024) + ' KiB');
    xhr.send(file);
  }

  function pollReboot(before) {
    let tries = 0;
    const timer = setInterval(async () => {
      tries++;
      try {
        const h = await httpJSON('/api/hello');
        const now = h.build || '';
        if (now && now !== before) {
          clearInterval(timer);
          otaStatus('OK // ' + h.fw + '+' + now + ' · 刷新页面');
          setTimeout(() => location.reload(), 900);
          return;
        }
      } catch (e) {
        otaStatus('REBOOT… // 等待设备 ' + tries + 's');
      }
      if (tries >= 30) {
        clearInterval(timer);
        otaStatus('WARN // 未检测到新 build,检查串口后手动刷新', true);
      }
    }, 1000);
  }

  /* ---------------- state ---------------- */

  function applyState(st) {
    if (!st || typeof st !== 'object') return;
    S.state = st;
    S.stateAt = performance.now();

    text(el.fw, st.fw);
    text(el.modBaud, st.module ? st.module.baud : '--');
    text(el.ble, st.ble ? (st.ble.on ? (st.ble.conn ? 'LINK' : 'ON') : 'OFF') : '--');
    text(el.oled, st.oled ? (st.oled.present ? (st.oled.on ? 'OK' : 'OFF') : 'N/A') : '--');

    if (st.net) {
      const mode = st.net.mode || 'ap';
      if (st.net.sta_connected) {
        text(el.net, 'LAN ' + st.net.sta_ip);
      } else if (mode === 'connecting') {
        text(el.net, 'WIFI…');
      } else {
        text(el.net, 'AP ' + st.net.ap_ip);
      }
      text(el.tUplink, st.net.sta_connected ? st.net.sta_ip : st.net.ap_ip);
      text(el.tRssi, st.net.sta_connected
        ? ('RSSI ' + st.net.rssi + ' dBm')
        : ('AP ' + (st.net.ap_clients || 0) + ' client'));

      let note = 'AP MODE // 输入 SSID 后接入局域网';
      let hot = false;
      if (mode === 'connecting') {
        note = 'WIFI CONNECTING // 最长 15s,失败自动回 AP';
        hot = true;
      } else if (mode === 'sta') {
        note = 'LAN MODE // AP 已关闭;用局域网 IP 访问';
      } else if (mode === 'apsta' && st.net.sta_connected) {
        note = 'LAN + AP // 局域网与 AP 都可访问';
      } else if (mode === 'apsta') {
        note = 'AP FALLBACK // WiFi 连接失败;AP 可直接用,也可重新配网';
        hot = true;
      }
      if (el.wifiNote) { el.wifiNote.textContent = note; el.wifiNote.classList.toggle('hot', hot); }
    }

    const store = st.store || {};
    text(el.tStore, (store.count == null ? '--' : store.count) + '/' + (store.max == null ? '--' : store.max));
    text(el.storeTag, (store.count == null ? 0 : store.count) + '/' + (store.max == null ? 32 : store.max));

    const mod = st.module || {};
    text(el.tFrames, mod.frames == null ? '--' : mod.frames);
    text(el.tAcks, mod.acks == null ? '--' : mod.acks);
    text(el.tStray, mod.stray == null ? '--' : mod.stray);
    text(el.tUptime, fmtUptime(st.uptime_ms));

    if (st.last && st.last.code) updateLast(st.last);
    if (st.tx) setTxActive(!!st.tx.active, st.tx.kind, st.tx.id);
    text(el.footTail, 'RF-LAB ' + (st.fw || '') + (S.build ? '+' + S.build : '') +
      ' // ' + S.transport.toUpperCase() + ' // ' + (st.net ? (st.net.sta_connected ? 'STA' : 'AP') : 'LOCAL'));
  }

  function updateLast(l) {
    if (!l) return;
    text(el.lastCode, l.code || '--------');
    text(el.lastBand, l.band ? (l.band + ' // ' + String(l.kind || '').toUpperCase()) : 'NO SIGNAL');
    text(el.lastId, l.id ? ('ID ' + l.id) : 'ID --');
  }

  function setTxActive(active, kind, id) {
    document.body.classList.toggle('txing', !!active);
    if (active && id) S.txId = id;
    if (el.stopBtn) el.stopBtn.disabled = !active;
    if (el.listenTag) {
      el.listenTag.textContent = active ? (kind === 'long' ? 'LONG TX' : 'TX ACTIVE') : 'LISTENING';
      el.listenTag.classList.toggle('hot', !!active);
    }
  }

  /* ---------------- codebook ---------------- */

  const utf8Len = (value) => {
    const str = String(value == null ? '' : value);
    try { return new TextEncoder().encode(str).length; }
    catch (e) { try { return unescape(encodeURIComponent(str)).length; } catch (e2) { return str.length; } }
  };
  const pad2 = (n) => String(n).padStart(2, '0');
  const codeValid = (hex) => /^[0-9A-F]{8}$/.test(String(hex || '').toUpperCase());
  const bandOf = (band) => (band === '433M' ? '433M' : '315M');
  const rowName = (c) => (c && c.name ? c.name : 'CODE ' + pad2(c ? c.id : 0));

  function visibleEntries() {
    const q = S.search.trim().toLowerCase();
    return S.codes.map((c, idx) => ({ c, idx })).filter(({ c }) => {
      const group = String(c.group || '').trim();
      if (S.filterGroup === '__none__') {
        if (group) return false;
      } else if (S.filterGroup && group !== S.filterGroup) {
        return false;
      }
      if (!q) return true;
      const hay = [c.name, c.code, c.band, c.group, c.id].map((v) => String(v == null ? '' : v).toLowerCase()).join(' ');
      return hay.includes(q);
    });
  }

  function renderGroupOptions() {
    if (!el.groupOptions) return;
    const groups = [...new Set(S.codes.map((c) => String(c.group || '').trim()).filter(Boolean))]
      .sort((a, b) => a.localeCompare(b, 'zh-Hans-CN'));
    el.groupOptions.textContent = '';
    groups.forEach((g) => {
      const o = document.createElement('option');
      o.value = g;
      el.groupOptions.append(o);
    });
  }

  function renderGroupChips() {
    if (!el.groupChips) return;
    const counts = new Map();
    for (const c of S.codes) {
      const g = String(c.group || '').trim();
      if (g) counts.set(g, (counts.get(g) || 0) + 1);
    }
    const groups = [...counts.keys()].sort((a, b) => a.localeCompare(b, 'zh-Hans-CN'));
    const noneCount = S.codes.filter((c) => !String(c.group || '').trim()).length;
    if (S.filterGroup && S.filterGroup !== '__none__' && !counts.has(S.filterGroup)) S.filterGroup = '';
    if (S.filterGroup === '__none__' && !noneCount) S.filterGroup = '';

    el.groupChips.textContent = '';
    const add = (value, label) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'gchip' + (S.filterGroup === value ? ' on' : '');
      b.textContent = label;
      b.setAttribute('aria-pressed', S.filterGroup === value ? 'true' : 'false');
      b.addEventListener('click', () => {
        S.filterGroup = value;
        renderGroupChips();
        renderCodes();
      });
      el.groupChips.append(b);
    };
    add('', `ALL ${S.codes.length}`);
    groups.forEach((g) => add(g, `${g} ${counts.get(g)}`));
    if (noneCount) add('__none__', `未分组 ${noneCount}`);
  }

  function setCodes(items) {
    if (!Array.isArray(items)) return;
    const keepId = S.selectAfterId || (S.codes[S.selected] && S.codes[S.selected].id);
    S.codes = items;
    let idx = keepId ? items.findIndex((c) => c.id === keepId) : -1;
    if (idx >= 0) {
      S.selected = idx;
      if (S.selectAfterId === keepId) S.selectAfterId = 0;
    } else {
      S.selected = Math.min(S.selected, Math.max(0, items.length - 1));
    }
    renderGroupChips();
    renderGroupOptions();
    renderCodes();
  }

  function renderCodes() {
    const list = el.codeList;
    if (!list) return;
    list.textContent = '';
    if (!S.codes.length) {
      const d = document.createElement('div');
      d.className = 'empty';
      d.innerHTML = 'NO CODES<br><span>按一下原遥控器开始学习</span>';
      list.append(d);
      return;
    }
    const entries = visibleEntries();
    if (!entries.length) {
      const d = document.createElement('div');
      d.className = 'empty';
      d.innerHTML = 'NO MATCH<br><span>换个分组或清空搜索</span>';
      list.append(d);
      return;
    }
    if (!entries.some((e) => e.idx === S.selected)) {
      S.selected = entries[0].idx;
    }

    entries.forEach(({ c, idx }) => {
      const row = document.createElement('div');
      row.className = 'code-row' + (idx === S.selected ? ' selected' : '');
      row.setAttribute('role', 'option');
      row.setAttribute('aria-selected', idx === S.selected ? 'true' : 'false');
      row.tabIndex = -1;
      row.title = '双击或按 E 编辑';

      const id = document.createElement('div');
      id.className = 'code-id';
      id.textContent = pad2(c.id);

      const band = document.createElement('div');
      band.className = 'band ' + (c.band === '433M' ? 'b433' : 'b315');
      band.textContent = c.band || '???';

      const main = document.createElement('div');
      main.className = 'code-main';
      const top = document.createElement('div');
      top.className = 'code-top';
      if (c.sym) {
        const sym = document.createElement('span');
        sym.className = 'code-sym';
        sym.textContent = c.sym;
        top.append(sym);
      }
      const name = document.createElement('span');
      name.className = 'code-name' + (c.name ? '' : ' unnamed');
      name.textContent = rowName(c);
      top.append(name);

      const sub = document.createElement('div');
      sub.className = 'code-sub';
      const hex = document.createElement('span');
      hex.className = 'code-hex';
      hex.textContent = c.code || '--------';
      sub.append(hex);
      if (c.group) {
        const group = document.createElement('span');
        group.className = 'code-group';
        group.textContent = c.group;
        sub.append(group);
      }
      main.append(top, sub);

      const acts = document.createElement('div');
      acts.className = 'code-actions';
      const mk = (cls, label, title, fn) => {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'act ' + cls;
        b.textContent = label;
        b.title = title;
        b.setAttribute('aria-label', title + ' ' + rowName(c));
        b.addEventListener('click', (e) => { e.stopPropagation(); fn(b); });
        acts.append(b);
      };
      mk('go', '▶', 'SEND', () => tx('send', idx));
      mk('long', '∞', 'LONG', () => tx('long', idx));
      mk('stop', '■', 'STOP', () => stopTx(idx));
      mk('del', '×', 'ERASE', (b) => erase(idx, b));

      row.append(id, band, main, acts);
      row.addEventListener('click', () => select(idx));
      row.addEventListener('dblclick', () => openEditor(idx));
      list.append(row);
    });

    const sel = list.querySelector('.selected');
    if (sel) sel.scrollIntoView({ block: 'nearest' });
  }

  function select(idx) {
    if (idx < 0 || idx >= S.codes.length) return;
    S.selected = idx;
    renderCodes();
  }

  function move(delta) {
    const entries = visibleEntries();
    if (!entries.length) return;
    let pos = entries.findIndex((e) => e.idx === S.selected);
    if (pos < 0) pos = 0;
    pos = (pos + delta + entries.length) % entries.length;
    S.selected = entries[pos].idx;
    renderCodes();
  }

  function tx(kind, idx) {
    const c = S.codes[idx == null ? S.selected : idx];
    if (!c) { toast('码库为空', true); return; }
    if (!S.armed) { toast('先 ARM TRANSMIT', true); flashArm(); return; }
    sendCmd(kind.toUpperCase() + ' ' + c.id);
  }

  function stopTx(idx) {
    const c = S.codes[idx == null ? S.selected : idx];
    const id = S.txId || (c && c.id);
    if (!id) { toast('没有正在发射的码', true); return; }
    sendCmd('STOP ' + id);
  }

  function erase(idx, btn) {
    const c = S.codes[idx];
    if (!c) return;
    if (btn.dataset.confirm !== '1') {
      btn.dataset.confirm = '1';
      btn.textContent = 'SURE';
      btn.title = '再按一次删除';
      setTimeout(() => {
        btn.dataset.confirm = '';
        btn.textContent = '×';
        btn.title = 'ERASE';
      }, 2600);
      return;
    }
    sendCmd('ERASE ' + c.id);
  }

  /* ---------------- code editor ---------------- */

  const SYM_PRESETS = ['🚪', '🚗', '🔔', '💡', '⚡', '🔒', '🌡', '⌂', '📡', '🎛'];

  function renderSymPalette() {
    if (!el.symPalette) return;
    el.symPalette.textContent = '';
    SYM_PRESETS.forEach((sym) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'sym-btn';
      b.textContent = sym;
      b.title = '使用 ' + sym;
      b.addEventListener('click', () => {
        el.codeSym.value = sym;
        updateEditorMeta();
      });
      el.symPalette.append(b);
    });
  }

  function readDraft() {
    return {
      band: (S.editing && S.editing.draftBand) || '315M',
      code: String(el.codeHex.value || '').trim().toUpperCase(),
      name: String(el.codeName.value || '').trim(),
      group: String(el.codeGroup.value || '').trim(),
      sym: String(el.codeSym.value || '').trim(),
    };
  }

  function setDraftBand(band) {
    if (!S.editing) return;
    S.editing.draftBand = bandOf(band);
    document.querySelectorAll('#codeModal .band-btn').forEach((b) => {
      b.classList.toggle('on', b.dataset.band === S.editing.draftBand);
      b.setAttribute('aria-pressed', b.dataset.band === S.editing.draftBand ? 'true' : 'false');
    });
    updateEditorMeta();
  }

  function updateEditorMeta() {
    const d = readDraft();
    const counts = [
      [el.nameCount, utf8Len(d.name), 24],
      [el.symCount, utf8Len(d.sym), 8],
      [el.groupCount, utf8Len(d.group), 16],
    ];
    counts.forEach(([node, n, max]) => {
      if (!node) return;
      node.textContent = n + '/' + max + 'B';
      node.classList.toggle('over', n > max);
    });
    const hex = codeValid(d.code) ? d.code : '';
    const bytes = hex ? hex.match(/../g).join(' ') : '-- -- -- --';
    if (el.framePreview) {
      el.framePreview.textContent = 'FD ' + (d.band === '433M' ? 'F4' : 'F3') + ' 03 ' + bytes + ' DF';
    }
  }

  function validateDraft(d) {
    if (utf8Len(d.name) > 24) return 'NAME 超过 24 字节';
    if (utf8Len(d.sym) > 8) return 'SYMBOL 超过 8 字节';
    if (utf8Len(d.group) > 16) return 'GROUP 超过 16 字节';
    if (/[\u0000-\u001f\u007f]/.test(d.name + d.sym + d.group)) return '名称/分组/符号不能包含控制字符';
    if (!codeValid(d.code)) return 'RAW CODE 必须是 8 位十六进制';
    const self = S.editing && S.editing.idx;
    const dup = S.codes.find((c, i) => i !== self && c.band === d.band && String(c.code).toUpperCase() === d.code);
    if (dup) return '重复码:与 #' + dup.id + ' 的 ' + d.band + ' ' + d.code + ' 相同';
    return '';
  }

  function fillEditor(rec, isNew) {
    el.codeName.value = rec.name || '';
    el.codeSym.value = rec.sym || '';
    el.codeGroup.value = rec.group || '';
    el.codeHex.value = (rec.code || '').toUpperCase();
    S.editing.draftBand = bandOf(rec.band);
    document.querySelectorAll('#codeModal .band-btn').forEach((b) => {
      b.classList.toggle('on', b.dataset.band === S.editing.draftBand);
      b.setAttribute('aria-pressed', b.dataset.band === S.editing.draftBand ? 'true' : 'false');
    });
    el.codeDelete.hidden = !!isNew;
    el.codeTitle.textContent = isNew ? 'CODE // 新建' : 'CODE // 编辑 #' + rec.id;
    el.codeNote.textContent = isNew
      ? '手工建码:只对自有接收器测试;固定码可被复制,不要用于未知设备。'
      : (rec.manual ? '手工码:修改 band/code 会改变发射内容,保存后不可撤销。'
                    : '学习码:修改 band/code 会改变原始参数,保存后不可撤销;重复码会被拒绝。');
    if (el.codeError) el.codeError.textContent = '';
    updateEditorMeta();
  }

  function openEditor(idx) {
    if (S.codebook < 2) {
      toast('设备固件不支持码库编辑;先 OTA 0.7.1', true);
      return;
    }
    const isNew = idx == null;
    const storeMax = (S.state && S.state.store && S.state.store.max) || 128;
    if (isNew && S.codes.length >= storeMax) {
      toast('码库已满 ' + storeMax + ' 条', true);
      return;
    }
    const rec = isNew
      ? { band: '315M', code: '', name: '', group: (S.filterGroup && S.filterGroup !== '__none__' ? S.filterGroup : ''), sym: '' }
      : S.codes[idx];
    if (!rec) return;
    S.editing = {
      idx: isNew ? -1 : idx,
      isNew,
      original: {
        band: bandOf(rec.band), code: String(rec.code || '').toUpperCase(),
        name: rec.name || '', group: rec.group || '', sym: rec.sym || '',
      },
      draftBand: bandOf(rec.band),
    };
    fillEditor(rec, isNew);
    show(el.codeModal);
    setTimeout(() => { try { el.codeName.focus(); } catch (e) {} }, 40);
  }

  function closeEditor() {
    hide(el.codeModal);
    S.editing = null;
  }

  function resetEditor() {
    if (!S.editing) return;
    const src = S.editing.isNew
      ? { band: '315M', code: '', name: '', group: '', sym: '' }
      : S.editing.original;
    fillEditor(src, S.editing.isNew);
  }

  function saveEditor(event) {
    event.preventDefault();
    if (!S.editing) return;
    const d = readDraft();
    const err = validateDraft(d);
    if (err) {
      if (el.codeError) el.codeError.textContent = err;
      return;
    }
    if (S.editing.isNew) {
      S.pendingNew = { band: d.band, code: d.code, name: d.name, group: d.group, sym: d.sym };
      sendCmd('NEW ' + d.band + ' ' + d.code + (d.name ? ' ' + d.name : ''));
      closeEditor();
      toast('正在新建 #…');
      return;
    }
    const id = S.codes[S.editing.idx].id;
    const o = S.editing.original;
    if ((d.band !== o.band || d.code !== o.code) && !S.codes[S.editing.idx].manual) {
      const ok = window.confirm('这是学习码：修改 band/code 会改变原始参数，保存后不可撤销。继续？');
      if (!ok) return;
    }
    if (d.band !== o.band) sendCmd('EDIT ' + id + ' band ' + d.band);
    if (d.code !== o.code) sendCmd('EDIT ' + id + ' code ' + d.code);
    if (d.name !== o.name) sendCmd('NAME ' + id + (d.name ? ' ' + d.name : ''));
    if (d.group !== o.group) sendCmd('GROUP ' + id + (d.group ? ' ' + d.group : ''));
    if (d.sym !== o.sym) sendCmd('SYM ' + id + (d.sym ? ' ' + d.sym : ''));
    closeEditor();
    toast('已提交 #' + id);
  }

  function maybeFinishNew(line) {
    if (!S.pendingNew) return;
    const text = String(line || '');
    const ok = /^OK new id=(\d+)/.exec(text);
    if (ok) {
      const id = Number(ok[1]);
      const pending = S.pendingNew;
      S.pendingNew = null;
      S.selectAfterId = id;
      const now = S.codes.findIndex((c) => c.id === id);
      if (now >= 0) { S.selected = now; S.selectAfterId = 0; renderCodes(); }
      if (pending.group) sendCmd('GROUP ' + id + ' ' + pending.group);
      if (pending.sym) sendCmd('SYM ' + id + ' ' + pending.sym);
      return;
    }
    if (/^ERR new\b/.test(text)) {
      S.pendingNew = null;
      toast(text, true);
    }
  }

  function deleteEditing() {
    if (!S.editing || S.editing.isNew) return;
    const id = S.codes[S.editing.idx].id;
    if (!window.confirm('删除 #' + id + '? 后续 ID 会前移。')) return;
    closeEditor();
    sendCmd('ERASE ' + id);
  }

  /* ---------------- commands ---------------- */

  /* 单命令出口:HTTP 逐条等 202,避免编辑器一次发 5 条时把 5 个 socket 打满;
   * BLE 逐条节流,固件命令队列只有 8 格。503 自动重试一次。 */
  const outbox = [];
  let outboxBusy = false;

  function pumpOutbox() {
    if (outboxBusy || !outbox.length) return;
    const item = outbox.shift();
    outboxBusy = true;
    const line = item.line;
    log('cmd', '> ' + line);

    const finish = () => {
      outboxBusy = false;
      setTimeout(pumpOutbox, 60);
    };

    if (S.transport === 'ble') {
      if (!S.connected) {
        toast('BLE 未连接', true);
        finish();
        return;
      }
      ble.send(line);
      setTimeout(finish, 70);
      return;
    }

    const post = (tries) => {
      httpJSON('/api/cmd', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ cmd: line })
      }).then(finish).catch((e) => {
        if (tries > 0 && /HTTP 503/.test(e.message)) {
          setTimeout(() => post(tries - 1), 260);
          return;
        }
        toast('命令失败: ' + e.message, true);
        log('warn', 'ERR ' + e.message);
        finish();
      });
    };
    post(1);
  }

  function sendCmd(line) {
    outbox.push({ line });
    pumpOutbox();
  }

  function setArmed(on) {
    S.armed = !!on;
    document.body.classList.toggle('armed', S.armed);
    text(el.armLabel, S.armed ? 'ARMED' : 'DISARMED');
    if (el.armChip) el.armChip.setAttribute('aria-pressed', S.armed ? 'true' : 'false');
    if (el.armChip) el.armChip.classList.toggle('armed', S.armed);
    if (el.armDot) el.armDot.className = 'dot ' + (S.armed ? 'warn' : '');
    text(el.armBtn, S.armed ? 'DISARM' : 'ARM TRANSMIT');
    text(el.heroHint, S.armed ? '已 ARM：Enter 发射 / L 长发 / S 停止。仅防误触。' : '按一下原遥控器 → 自动入库。发射前需 ARM。');
  }

  function toggleArm() {
    if (S.armed && S.state && S.state.tx && S.state.tx.active) stopTx();
    setArmed(!S.armed);
    if (S.armed) toast('ARMED — 发射已解锁');
  }

  function flashArm() {
    if (!el.armBtn) return;
    el.armBtn.animate(
      [{ transform: 'translateX(0)' }, { transform: 'translateX(-4px)' }, { transform: 'translateX(4px)' }, { transform: 'translateX(0)' }],
      { duration: 220 }
    );
  }

  function refresh() {
    if (S.transport === 'http') {
      httpRefresh().then((ok) => { if (ok) toast('状态已刷新'); });
    } else {
      toast('BLE 为推送模式，无需刷新');
    }
  }

  /* ---------------- modals ---------------- */

  function show(m) { if (m) m.hidden = false; }
  function hide(m) { if (m) m.hidden = true; }
  function closeAll() {
    hide(el.helpModal); hide(el.scanModal); hide(el.hwModal); hide(el.otaModal); hide(el.codeModal);
    S.editing = null;
    const hb = el.hwModal && el.hwModal.querySelector('.hw-modal-body');
    if (hb) hb.classList.remove('is-zoom');
    const hz = $('hwZoom');
    if (hz) { hz.textContent = 'ZOOM'; hz.setAttribute('aria-pressed', 'false'); }
    if (S.authed) hide(el.pinModal);
  }
  function showPin() {
    if (!hasBridge) return;
    show(el.pinModal);
    setTimeout(() => { try { el.pinInput.focus(); } catch (e) {} }, 40);
  }

  document.addEventListener('click', (e) => {
    const t = e.target;
    if (t && t.matches('[data-close]')) closeAll();
    if (t && t.classList && t.classList.contains('modal')) {
      if (t.id === 'pinModal' && !S.authed) return;
      closeAll();
    }
  });

  const helpClose = el.helpModal.querySelector('[data-close]');
  if (helpClose) helpClose.addEventListener('click', closeAll);
  const hwChip = $('hwChip');
  if (hwChip) hwChip.addEventListener('click', () => show(el.hwModal));
  const hwZoom = $('hwZoom');
  if (hwZoom) hwZoom.addEventListener('click', () => {
    const body = el.hwModal && el.hwModal.querySelector('.hw-modal-body');
    if (!body) return;
    const on = body.classList.toggle('is-zoom');
    hwZoom.textContent = on ? 'FIT' : 'ZOOM';
    hwZoom.setAttribute('aria-pressed', String(on));
  });
  const rescan = el.scanModal.querySelector('#rescan');
  if (rescan) rescan.addEventListener('click', () => ble.scan());

  const otaOpen = $('otaOpen');
  if (otaOpen) otaOpen.addEventListener('click', openOta);
  if (el.otaStart) el.otaStart.addEventListener('click', startOta);
  if (el.otaFile) el.otaFile.addEventListener('change', () => {
    const f = el.otaFile.files && el.otaFile.files[0];
    if (f) otaStatus('READY // ' + f.name + ' · ' + Math.round(f.size / 1024) + ' KiB');
  });

  $('pinForm').addEventListener('submit', (e) => {
    e.preventDefault();
    const pin = (el.pinInput.value || '').trim();
    if (!/^\d{4}$/.test(pin)) { text(el.pinMsg, 'PIN 必须是 4 位数字'); return; }
    text(el.pinMsg, 'AUTH…');
    ble.post({ op: 'send', line: 'AUTH ' + pin });
  });

  /* ---------------- UI events ---------------- */

  el.armBtn.addEventListener('click', toggleArm);
  el.armChip.addEventListener('click', toggleArm);
  el.stopBtn.addEventListener('click', () => stopTx());
  $('clearLog').addEventListener('click', () => { el.log.textContent = ''; S.logCount = 0; });

  document.querySelectorAll('[data-cmd]').forEach((b) => {
    b.addEventListener('click', () => sendCmd(b.dataset.cmd));
  });

  if (el.newCode) el.newCode.addEventListener('click', () => openEditor(null));
  if (el.codeSearch) el.codeSearch.addEventListener('input', () => {
    S.search = el.codeSearch.value || '';
    renderCodes();
  });
  if (el.codeForm) el.codeForm.addEventListener('submit', saveEditor);
  if (el.codeDelete) el.codeDelete.addEventListener('click', deleteEditing);
  if (el.codeReset) el.codeReset.addEventListener('click', resetEditor);
  document.querySelectorAll('#codeModal .band-btn').forEach((b) => {
    b.addEventListener('click', () => setDraftBand(b.dataset.band));
  });
  if (el.codeHex) el.codeHex.addEventListener('input', () => {
    const clean = el.codeHex.value.replace(/[^0-9a-fA-F]/g, '').slice(0, 8).toUpperCase();
    if (clean !== el.codeHex.value) el.codeHex.value = clean;
    updateEditorMeta();
  });
  [el.codeName, el.codeSym, el.codeGroup].forEach((input) => {
    if (input) input.addEventListener('input', updateEditorMeta);
  });
  if (el.codeModal) el.codeModal.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') { e.stopPropagation(); closeAll(); }
  });
  renderSymPalette();
  renderGroupChips();

  el.codeList.addEventListener('keydown', (e) => {
    if (e.key === 'ArrowDown' || e.key === 'j') { e.preventDefault(); e.stopPropagation(); move(1); }
    else if (e.key === 'ArrowUp' || e.key === 'k') { e.preventDefault(); e.stopPropagation(); move(-1); }
    else if (e.key === 'Enter') { e.preventDefault(); e.stopPropagation(); tx('send'); }
  });

  el.wifiClear.addEventListener('click', () => {
    if (S.transport === 'ble') {
      sendCmd('WIFI CLEAR');
    } else {
      httpJSON('/api/wifi/clear', { method: 'POST' })
        .then(() => { toast('已清除 STA,回到 AP 模式'); log('sys', 'WIFI CLEAR'); })
        .catch((err) => toast('清除失败: ' + err.message, true));
    }
  });

  el.wifiForm.addEventListener('submit', (e) => {
    e.preventDefault();
    const ssid = $('wifiSsid').value.trim();
    const pass = $('wifiPass').value;
    if (!ssid) { toast('SSID 不能为空', true); return; }
    if (S.transport === 'ble') {
      if (/\s/.test(ssid)) { toast('BLE 配网暂不支持含空格的 SSID', true); return; }
      sendCmd('WIFI ' + ssid + ' ' + pass);
    } else {
      httpJSON('/api/wifi', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ ssid, pass })
      }).then(() => { toast('正在连接 ' + ssid + '（AP 保持）'); log('sys', 'WIFI ' + ssid + ' connecting'); })
        .catch((err) => toast('配网失败: ' + err.message, true));
    }
    $('wifiPass').value = '';
  });

  document.addEventListener('keydown', (e) => {
    if (DIV_MODE) return; // DIV console owns its own inputs
    const tag = (e.target && e.target.tagName) || '';
    if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT') return;
    if (!el.helpModal.hidden || !el.pinModal.hidden || !el.scanModal.hidden ||
        !el.hwModal.hidden || !el.otaModal.hidden || !el.codeModal.hidden) {
      if (e.key === 'Escape') closeAll();
      return;
    }
    switch (e.key) {
      case 'ArrowDown': case 'j': e.preventDefault(); move(1); break;
      case 'ArrowUp': case 'k': e.preventDefault(); move(-1); break;
      case 'Enter': e.preventDefault(); tx('send'); break;
      case 'l': case 'L': tx('long'); break;
      case 's': case 'S': stopTx(); break;
      case 'd': case 'D': {
        const row = el.codeList.querySelector('.selected');
        const btn = row && row.querySelector('.act.del');
        if (btn) erase(S.selected, btn);
        break;
      }
      case 'r': case 'R': refresh(); break;
      case 't': case 'T': sendCmd('DISP TEST 30'); break;
      case 'a': case 'A': toggleArm(); break;
      case 'h': case 'H': show(el.hwModal); break;
      case 'u': case 'U': openOta(); break;
      case 'e': case 'E': openEditor(S.codes.length ? S.selected : null); break;
      case 'n': case 'N': openEditor(null); break;
      case '/': e.preventDefault(); if (el.codeSearch) el.codeSearch.focus(); break;
      case '?': show(el.helpModal); break;
      case 'Escape': closeAll(); break;
      default:
        if (/^[1-9]$/.test(e.key)) select(Math.min(Number(e.key) - 1, S.codes.length - 1));
        break;
    }
  });

  window.addEventListener('beforeunload', () => {
    if (S.es) S.es.close();
    if (divTeardown) divTeardown();
  });

  /* ======================= DIV console (hello.target === "div") =======================
   * The DIV firmware serves this same page (single source: web/index.html + app.css +
   * app.js). The C3 path above is untouched: target != "div" never reaches this branch,
   * and this branch never touches the C3 state (S), codebook, BLE bridge or OTA UI.
   * HTTP/SSE only: the DIV console has no BLE transport switcher.
   * Contract: docs/06-div-ui-contract.md §3 (envelopes), §4 (descriptors),
   * §5.4 (generic panel), §6.4 (safety copy).
   */
  function bootDiv(hello) {
    DIV_MODE = true;
    document.body.classList.add('div-mode');
    const root = $('divApp');
    if (!root) return;

    const CATS = [
      ['wifi', 'WIFI'], ['ble', 'BLE'], ['nrf', '2.4 GHZ'], ['subghz', 'SUB-GHZ'],
      ['ir', 'IR'], ['rfid', 'RFID'], ['gps', 'GPS'], ['sys', 'SYSTEM']
    ];
    const CODE_NAMES = [
      'OK', 'BAD_JSON', 'BAD_VERSION', 'UNKNOWN_TOOL', 'UNKNOWN_ACTION',
      'BAD_PARAM', 'CAP_MISSING', 'BUSY', 'NOT_ARMED', 'DANGER_CONFIRM',
      'TIMEOUT', 'QUEUE_FULL', 'AUTH_REQUIRED', 'PIN_WRONG', 'OTA_TARGET',
      'HW_FAULT', 'UNSUPPORTED', 'RATE_LIMIT', 'LINK_LOST'
    ];

    const codeLabel = (code) => {
      if (typeof code === 'string' && code && isNaN(Number(code))) return code;
      const n = Number(code);
      return CODE_NAMES[n] || ('CODE_' + (isFinite(n) ? n : '?'));
    };
    const mk = (tag, cls, value) => {
      const node = document.createElement(tag);
      if (cls) node.className = cls;
      if (value != null) node.textContent = String(value);
      return node;
    };
    const put = (node, value) => {
      if (node) node.textContent = value == null || value === '' ? '--' : String(value);
    };
    const byId = (id) => document.getElementById(id);
    const fmtBytes = (n) => {
      n = Number(n);
      if (!isFinite(n) || n < 0) return '--';
      if (n >= 1048576) return (n / 1048576).toFixed(1) + 'M';
      if (n >= 1024) return Math.round(n / 1024) + 'K';
      return n + 'B';
    };
    const fmtHz = (hz) => {
      hz = Number(hz);
      if (!isFinite(hz) || hz <= 0) return '--';
      if (hz >= 1000000) return (hz / 1000000).toFixed(0) + 'MHz';
      if (hz >= 1000) return (hz / 1000).toFixed(0) + 'kHz';
      return hz + 'Hz';
    };
    const fmtClock = () => {
      const d = new Date();
      return [d.getHours(), d.getMinutes(), d.getSeconds()]
        .map((n) => String(n).padStart(2, '0')).join(':');
    };
    const fmtStatus = (v) => {
      if (v === undefined || v === null || v === '') return '--';
      if (v === true) return 'ON';
      if (v === false) return 'OFF';
      if (typeof v === 'object') {
        try { return JSON.stringify(v); } catch (e) { return String(v); }
      }
      return String(v);
    };

    /* ── state ────────────────────────────────────────────────────────────── */

    const D = {
      hello: hello || {},
      tools: [],
      byId: Object.create(null),
      sum: Object.create(null),
      capsList: ((hello && hello.caps && hello.caps.list) || []).slice(),
      limits: (hello && hello.limits) || {},
      search: '',
      selected: '',
      armed: false,
      armTimer: 0,
      armBtn: null,
      cseq: 1,
      pending: Object.create(null),
      cmd: Object.create(null),
      data: Object.create(null),
      logs: Object.create(null),
      tables: Object.create(null),
      profiles: Object.create(null),
      state: null,
      stateAt: 0,
      lastEventSeq: 0,
      sse: null,
      link: 'connecting',
      sortWifi: -1,
      sortBle: -1,
      spec: new Float32Array(128),
      specRaf: 0,
      toolsFailed: false
    };

    root.innerHTML =
      '<div class="div-wrap">' +
        '<header class="div-top">' +
          '<div class="div-brand">' +
            '<div class="div-eyebrow">ESP32-DIV // R1 FIELD CONSOLE</div>' +
            '<h1 class="div-title">DIV<span>-</span>CONSOLE</h1>' +
            '<div class="div-sub">BOARD <b id="divBoard">--</b> <em>//</em> PROTO <b id="divProto">--</b> <em>//</em> TOOLS <b id="divToolCount">--</b></div>' +
          '</div>' +
          '<div class="div-meta">' +
            '<span class="div-chip div-link warn" id="divLinkChip"><i class="div-led" id="divLinkDot"></i><b id="divLink">CONNECTING</b></span>' +
            '<span class="div-chip">FW <b id="divFw">--</b></span>' +
            '<span class="div-chip">BUILD <b id="divBuild">--</b></span>' +
            '<span class="div-chip">UI <b id="divUi">--</b></span>' +
            '<span class="div-chip div-target">TARGET <b id="divTarget">DIV</b></span>' +
            '<span class="div-chip">HEAP <b id="divHeap">--</b></span>' +
            '<span class="div-chip">UPTIME <b id="divUptime">--</b></span>' +
            '<span class="div-chip">SD <b id="divSd">--</b></span>' +
          '</div>' +
        '</header>' +
        '<div class="div-banner" id="divBanner" hidden>' +
          '<b>LINK LOST</b><span id="divBannerText">SSE 断线,正在重连 — 命令可能被拒绝</span>' +
        '</div>' +
        '<div class="div-grid">' +
          '<aside class="div-tools">' +
            '<div class="div-tools-head">' +
              '<input id="divSearch" class="div-search" type="search" placeholder="SEARCH // name / id / cat" autocomplete="off" spellcheck="false" aria-label="搜索工具">' +
              '<span class="div-count" id="divCount">--</span>' +
            '</div>' +
            '<div class="div-tool-list" id="divToolList" role="listbox" aria-label="DIV 工具列表"></div>' +
          '</aside>' +
          '<section class="div-panel" id="divPanel" aria-live="polite">' +
            '<div class="div-empty big">SELECT A TOOL // 49 TOOLS // 8 CATEGORIES</div>' +
          '</section>' +
        '</div>' +
        '<footer class="div-foot">' +
          '<span id="divFoot">ESP32-DIV CONSOLE // HTTP + SSE</span>' +
          '<form id="divWifiForm" class="div-wifi" autocomplete="off">' +
            '<input id="divWifiSsid" class="div-wifi-in" placeholder="STA SSID" maxlength="32" spellcheck="false">' +
            '<input id="divWifiPass" class="div-wifi-in" type="password" placeholder="PASSWORD" maxlength="63">' +
            '<button class="div-wifi-btn" type="submit">JOIN</button>' +
            '<button class="div-wifi-btn" id="divWifiClear" type="button">CLEAR</button>' +
          '</form>' +
          '<span class="spacer"></span>' +
          '<span id="divNet">NET --</span>' +
          '<span class="div-foot-warn">AUTHORIZED DEVICES ONLY</span>' +
        '</footer>' +
      '</div>';
    root.hidden = false;

    const X = {
      list: byId('divToolList'), count: byId('divCount'), panel: byId('divPanel'),
      search: byId('divSearch'), link: byId('divLink'), linkChip: byId('divLinkChip'),
      banner: byId('divBanner'), bannerText: byId('divBannerText'),
      fw: byId('divFw'), build: byId('divBuild'), ui: byId('divUi'),
      heap: byId('divHeap'), uptime: byId('divUptime'), sd: byId('divSd'),
      target: byId('divTarget'), board: byId('divBoard'), proto: byId('divProto'),
      toolCount: byId('divToolCount'), net: byId('divNet')
    };

    const wifiForm = byId('divWifiForm');
    if (wifiForm) {
      wifiForm.addEventListener('submit', (e) => {
        e.preventDefault();
        const ssid = byId('divWifiSsid').value.trim();
        const pass = byId('divWifiPass').value;
        if (!ssid) { toast('SSID 不能为空', true); return; }
        fetch('/api/wifi', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ ssid, pass })
        }).then((r) => r.json().then((j) => ({ ok: r.ok, j })))
          .then(({ ok, j }) => {
            if (!ok) throw new Error((j && j.error) || 'join failed');
            toast('正在连接 ' + ssid + '（AP 保持）');
            byId('divWifiPass').value = '';
          })
          .catch((err) => toast('STA 连接失败: ' + err.message, true));
      });
      const clearBtn = byId('divWifiClear');
      if (clearBtn) {
        clearBtn.addEventListener('click', () => {
          fetch('/api/wifi/clear', { method: 'POST' })
            .then((r) => r.json())
            .then(() => toast('已清除 STA,回到 AP'))
            .catch((err) => toast('清除失败: ' + err.message, true));
        });
      }
    }

    /* ── top bar / link ───────────────────────────────────────────────────── */

    function setLink(stateName) {
      D.link = stateName;
      const online = stateName === 'online';
      const lost = stateName === 'reconnecting';
      put(X.link, online ? 'ONLINE' : (lost ? 'RECONNECTING' : 'CONNECTING'));
      if (X.linkChip) X.linkChip.className = 'div-chip div-link ' + (online ? 'ok' : (lost ? 'bad' : 'warn'));
      if (X.banner) X.banner.hidden = !lost;
      if (lost) {
        disarm();
        if (X.bannerText) X.bannerText.textContent = 'SSE 断线,正在重连 — 命令可能被拒绝;STOP 仍可发送';
      }
    }

    function updateTop() {
      const h = D.hello || {};
      put(X.fw, h.fw);
      put(X.build, h.build);
      put(X.ui, h.ui);
      put(X.target, h.target || 'div');
      put(X.board, h.board || '--');
      put(X.proto, h.proto == null ? '--' : h.proto);
      put(X.toolCount, h.tools_meta && h.tools_meta.n != null ? h.tools_meta.n : (D.tools.length || '--'));
      const st = D.state || {};
      const sys = st.sys || {};
      put(X.heap, sys.heap_free_b == null ? '--' : fmtBytes(sys.heap_free_b));
      put(X.uptime, st.uptime_ms == null ? '--'
        : fmtUptime(st.uptime_ms + (D.stateAt ? performance.now() - D.stateAt : 0)));
      put(X.sd, sys.sd_mounted ? ('ON ' + fmtHz(sys.sd_mount_hz)) : '--');
      const net = st.net || {};
      put(X.net, ((net.mode || 'off') + ' // ' + (net.sta_connected ? (net.sta_ip || 'STA') : (net.ap_ip || '--'))).toUpperCase());
      if (X.ui) {
        const mismatch = !!h.ui && h.ui !== 'dev' && h.ui !== UI_HASH;
        X.ui.classList.toggle('bad', mismatch);
        X.ui.title = mismatch
          ? ('页面 ' + UI_HASH + ' ≠ 固件 ' + h.ui + ' — 刷新页面')
          : ('页面构建 ' + UI_HASH);
      }
    }

    /* ── tool list ────────────────────────────────────────────────────────── */

    function gateInfo(t) {
      const sum = D.sum[t.id] || {};
      const desc = D.byId[t.id] || t;
      let gate = sum.gate || desc.gate || 'ok';
      const caps = t.caps || [];
      const missing = caps.filter((c) => D.capsList.length && D.capsList.indexOf(c) < 0);
      if (gate === 'ok' && missing.length) gate = 'cap_missing';
      let reason = '';
      if (gate === 'cap_missing') {
        reason = 'CAP MISSING' + (missing.length ? ': ' + missing.join(',') : '');
      } else if (gate === 'busy') {
        reason = 'BUSY: ' + (sum.busy_group || desc.busy_group
          || (D.state && D.state.rf && D.state.rf.owner) || 'rf');
      } else if (gate === 'legacy_off') {
        reason = 'LEGACY RUNNING';
      }
      return { gate: gate, ok: gate === 'ok', reason: reason, missing: missing };
    }

    function toolDanger(t) {
      let d = Number(t.danger);
      if (!isFinite(d)) d = 0;
      (t.actions || []).forEach((a) => { d = Math.max(d, Number(a.danger) || 0); });
      return Math.min(2, Math.max(0, d));
    }

    const matchTool = (t, q) => !q ||
      ((t.id || '') + ' ' + (t.name || '') + ' ' + (t.cat || '') + ' ' + (t.caps || []).join(' '))
        .toLowerCase().indexOf(q) >= 0;

    function toolRow(t) {
      const g = gateInfo(t);
      const dng = toolDanger(t);
      const row = mk('button', 'div-tool' + (D.selected === t.id ? ' on' : '') + (g.ok ? '' : ' off'));
      row.type = 'button';
      row.setAttribute('role', 'option');
      row.setAttribute('aria-selected', D.selected === t.id ? 'true' : 'false');
      row.setAttribute('aria-disabled', g.ok ? 'false' : 'true');
      row.title = (t.name || t.id) + ' // ' + t.id + (g.reason ? ' // ' + g.reason : '');
      const main = mk('span', 'div-tool-main');
      main.append(mk('b', null, t.name || t.id), mk('small', null, t.id));
      const tags = mk('span', 'div-tool-tags');
      if (t.legacy) tags.append(mk('em', 'div-tag legacy', 'LEGACY'));
      if (!g.ok) tags.append(mk('em', 'div-tag gate', g.reason || g.gate.toUpperCase()));
      tags.append(mk('em', 'div-tag d' + dng, 'D' + dng));
      row.append(mk('i', 'div-dot d' + dng), main, tags);
      row.addEventListener('click', () => selectTool(t.id));
      return row;
    }

    function renderTools() {
      X.list.textContent = '';
      if (!D.tools.length) {
        X.list.append(mk('div', 'div-empty',
          D.toolsFailed ? 'TOOLS UNAVAILABLE // /api/tools' : 'LOADING // /api/tools'));
        put(X.count, '..');
        return;
      }
      const q = D.search.trim().toLowerCase();
      let shown = 0;
      CATS.forEach((cat) => {
        const all = D.tools.filter((t) => t.cat === cat[0]);
        if (!all.length) return;
        const list = all.filter((t) => matchTool(t, q));
        if (!list.length) return;
        const head = mk('div', 'div-cat');
        head.append(mk('span', 'div-cat-name', cat[1]));
        head.append(mk('span', 'div-cat-count',
          list.length + (list.length !== all.length ? '/' + all.length : '')));
        X.list.append(head);
        list.forEach((t) => X.list.append(toolRow(t)));
        shown += list.length;
      });
      if (!shown) X.list.append(mk('div', 'div-empty', 'NO MATCH // ' + (D.search || '')));
      put(X.count, shown + ' / ' + D.tools.length);
    }

    function selectTool(id) {
      if (!D.byId[id]) return;
      if (D.selected !== id) disarm();
      D.selected = id;
      renderTools();
      renderPanel();
      const on = X.list.querySelector('.div-tool.on');
      if (on) on.scrollIntoView({ block: 'nearest' });
    }

    X.search.addEventListener('input', () => {
      D.search = X.search.value || '';
      renderTools();
    });

    /* ── generic panel ────────────────────────────────────────────────────── */

    function blockTitle(label) {
      const node = mk('div', 'div-block-title');
      node.append(mk('span', null, label));
      return node;
    }

    function renderParams(tool) {
      const params = tool.params || [];
      if (!params.length) return null;
      const block = mk('div', 'div-block');
      block.append(blockTitle('PARAMS // 参数'));
      const grid = mk('div', 'div-params');
      params.forEach((p) => grid.append(paramField(p, false)));
      block.append(grid);
      if (tool.legacy) block.append(mk('p', 'div-note', 'LEGACY // 参数在 TFT 旧页编辑;此处只转发启停。'));
      return block;
    }

    function paramField(p, big) {
      const field = mk('label', 'div-field' + (big ? ' big' : ''));
      const label = mk('span', 'div-label');
      label.append(mk('b', null, String(p.k).toUpperCase()));
      const meta = [];
      if (p.t) meta.push(String(p.t));
      if (p.unit) meta.push(String(p.unit));
      if (p.req) meta.push('REQ');
      label.append(mk('em', null, meta.join(' · ')));
      field.append(label);
      if (p.t === 'enum') field.append(enumControl(p));
      else if (p.t === 'range') field.append(rangeControl(p, big));
      else if (p.t === 'bool') field.append(boolControl(p));
      else if (p.t === 'ref') field.append(refControl(p));
      else field.append(textControl(p));
      return field;
    }

    function enumControl(p) {
      const sel = mk('select', 'div-input');
      sel.setAttribute('data-p', p.k);
      const values = Array.isArray(p.v) ? p.v : [];
      values.forEach((v) => {
        const opt = mk('option', null, String(v));
        opt.value = String(v);
        if (String(v) === String(p.d)) opt.selected = true;
        sel.append(opt);
      });
      if (!values.length) {
        const opt = mk('option', null, '--');
        opt.value = '';
        sel.append(opt);
      }
      return sel;
    }

    function rangeControl(p, big) {
      const wrap = mk('div', 'div-range' + (big ? ' big' : ''));
      const min = Number(p.min);
      const max = Number(p.max);
      const step = Number(p.step) || 1;
      const def = p.d == null ? min : Number(p.d);
      const slider = mk('input', 'div-slider');
      slider.type = 'range';
      slider.min = String(min);
      slider.max = String(max);
      slider.step = String(step);
      slider.value = String(def);
      const num = mk('input', 'div-input div-num');
      num.type = 'number';
      num.min = String(min);
      num.max = String(max);
      num.step = String(step);
      num.value = String(def);
      num.setAttribute('data-p', p.k);
      slider.addEventListener('input', () => { num.value = slider.value; });
      num.addEventListener('input', () => {
        const v = Number(num.value);
        if (isFinite(v)) slider.value = String(v);
      });
      wrap.append(slider, num);
      if (p.unit) wrap.append(mk('span', 'div-unit', p.unit));
      return wrap;
    }

    function boolControl(p) {
      const wrap = mk('div', 'div-bool');
      const box = mk('input', 'div-check');
      box.type = 'checkbox';
      box.checked = Number(p.d) === 1;
      box.setAttribute('data-p', p.k);
      const label = mk('span', 'div-bool-label', box.checked ? 'ON' : 'OFF');
      box.addEventListener('change', () => { label.textContent = box.checked ? 'ON' : 'OFF'; });
      wrap.append(box, label);
      return wrap;
    }

    function textControl(p) {
      const input = mk('input', 'div-input');
      input.type = 'text';
      input.maxLength = Number(p.maxlen) || 24;
      input.value = p.d == null ? '' : String(p.d);
      input.placeholder = String(p.k);
      input.title = p.pattern ? ('pattern ' + p.pattern) : '';
      input.setAttribute('data-p', p.k);
      return input;
    }

    function refControl(p) {
      const wrap = mk('div', 'div-ref');
      const select = mk('select', 'div-input');
      select.setAttribute('data-p', p.k);
      select.disabled = true;
      select.append(mk('option', null, 'LOADING // ' + (p.kind || 'profiles')));
      wrap.append(select);
      loadProfiles(String(p.kind || 'file'), p, wrap, select);
      return wrap;
    }

    function loadProfiles(kind, p, wrap, select) {
      if (D.profiles[kind] !== undefined) {
        if (D.profiles[kind]) fillProfileSelect(select, p, D.profiles[kind]);
        else replaceRefWithText(wrap, p);
        return;
      }
      httpJSON('/api/profiles?kind=' + encodeURIComponent(kind))
        .then((j) => {
          const items = (j && (j.items || j.profiles)) || [];
          if (!Array.isArray(items) || !items.length) throw new Error('empty');
          D.profiles[kind] = items;
          fillProfileSelect(select, p, items);
        })
        .catch(() => {
          D.profiles[kind] = null;
          if (wrap.isConnected) replaceRefWithText(wrap, p);
        });
    }

    function fillProfileSelect(select, p, items) {
      if (!select) return;
      select.textContent = '';
      items.forEach((item) => {
        const value = typeof item === 'string'
          ? item
          : String(item.id != null ? item.id : (item.value != null ? item.value
            : (item.name != null ? item.name : '')));
        if (!value) return;
        const label = typeof item === 'string'
          ? item
          : String(item.name != null ? item.name : (item.label != null ? item.label : value));
        const opt = mk('option', null, label);
        opt.value = value;
        if (String(value) === String(p.d)) opt.selected = true;
        select.append(opt);
      });
      if (!select.options.length) {
        replaceRefWithText(select.parentNode, p);
        return;
      }
      select.disabled = false;
    }

    function replaceRefWithText(wrap, p) {
      if (!wrap) return;
      const input = textControl(p);
      input.placeholder = 'NO PROFILES // FREE TEXT';
      wrap.textContent = '';
      wrap.append(input);
    }

    function collectParams(tool) {
      const out = {};
      const nodes = X.panel.querySelectorAll('[data-p]');
      const params = tool.params || [];
      for (let i = 0; i < nodes.length; i++) {
        const node = nodes[i];
        const k = node.getAttribute('data-p');
        let p = null;
        for (let j = 0; j < params.length; j++) if (params[j].k === k) { p = params[j]; break; }
        if (!p) continue;
        if ((p.t === 'enum' || p.t === 'range') && node.value === '') {
          if (p.req) return { error: 'BAD_PARAM // ' + k + ' 必填' };
          continue;
        }
        let v;
        if (p.t === 'bool') v = node.checked ? 1 : 0;
        else if (p.t === 'range') v = Number(node.value);
        else if (p.t === 'enum') {
          v = (Array.isArray(p.v) && typeof p.v[0] === 'number') ? Number(node.value) : node.value;
        } else v = node.value;
        if (p.t === 'range' && (!isFinite(v) || v < Number(p.min) || v > Number(p.max))) {
          return { error: 'BAD_PARAM // ' + k + ' 超出 ' + p.min + '..' + p.max };
        }
        if (p.t === 'text' || p.t === 'ref') {
          v = String(v == null ? '' : v);
          if (!v) {
            if (p.req) return { error: 'BAD_PARAM // ' + k + ' 必填' };
            continue;
          }
        }
        out[k] = v;
      }
      return { params: out };
    }

    function renderActions(tool, g) {
      const block = mk('div', 'div-block');
      block.append(blockTitle('ACTIONS // 动作'));
      const row = mk('div', 'div-actions');
      if ((tool.actions || []).some((a) => a.arm)) row.append(renderArm(tool, g));
      (tool.actions || []).forEach((a) => row.append(actionButton(tool, a, g)));
      block.append(row);
      if (tool.legacy) {
        block.append(mk('p', 'div-note', 'LEGACY // 该工具仍由旧 while() 页执行;Web 只镜像状态并转发启停。'));
      }
      return block;
    }

    function renderArm(tool, g) {
      const btn = mk('button', 'div-arm' + (D.armed ? ' on' : ''));
      btn.type = 'button';
      btn.setAttribute('aria-pressed', D.armed ? 'true' : 'false');
      btn.textContent = D.armed ? 'ARMED // DISARM' : 'ARM // DANGER ACTIONS';
      btn.disabled = !g.ok;
      btn.title = g.ok
        ? ('每工具瞬时 ARM;' + Math.round((Number(D.limits.arm_ttl_ms) || 60000) / 1000) + 's 无命令自动 DISARM')
        : (g.reason || 'GATE CLOSED');
      btn.addEventListener('click', () => toggleArm(tool));
      D.armBtn = btn;
      return btn;
    }

    function refreshArm() {
      const btn = D.armBtn;
      if (!btn) return;
      btn.classList.toggle('on', D.armed);
      btn.setAttribute('aria-pressed', D.armed ? 'true' : 'false');
      btn.textContent = D.armed ? 'ARMED // DISARM' : 'ARM // DANGER ACTIONS';
    }

    function flashArmButton() {
      const btn = D.armBtn;
      if (!btn || !btn.animate) return;
      btn.animate(
        [{ transform: 'translateX(0)' }, { transform: 'translateX(-4px)' },
         { transform: 'translateX(4px)' }, { transform: 'translateX(0)' }],
        { duration: 220 }
      );
    }

    function toggleArm(tool) {
      const g = gateInfo(tool);
      if (!g.ok) { notice(g.reason || 'GATE CLOSED', 'err'); return; }
      D.armed = !D.armed;
      if (D.armTimer) { clearTimeout(D.armTimer); D.armTimer = 0; }
      if (D.armed) {
        const ttl = Number(D.limits.arm_ttl_ms) || 60000;
        D.armTimer = setTimeout(() => {
          D.armTimer = 0;
          D.armed = false;
          refreshArm();
          logLine(tool.id, 'ARM', 'TTL ' + Math.round(ttl / 1000) + 's // DISARMED', 'arm');
        }, ttl);
      }
      refreshArm();
      logLine(tool.id, 'ARM', D.armed ? 'ARMED // ' + tool.id : 'DISARMED', 'arm');
    }

    function disarm() {
      if (D.armTimer) { clearTimeout(D.armTimer); D.armTimer = 0; }
      D.armed = false;
      refreshArm();
    }

    function actionButton(tool, action, g) {
      const danger = Number(action.danger) || 0;
      const stop = !!action.stop;
      const btn = mk('button', 'div-act' + (danger ? ' danger' : '') + (stop ? ' stop' : ''));
      btn.type = 'button';
      btn.textContent = String(action.label || action.k).toUpperCase()
        + (danger ? ' // D' + danger : (stop ? ' // IDEMPOTENT' : ''));
      const disabled = !stop && !g.ok;
      btn.disabled = disabled;
      btn.title = disabled ? (g.reason || 'GATE CLOSED')
        : (stop ? 'STOP 永远不需要 ARM/confirm;任何状态都受理'
          : (action.arm ? '需要 ARM + 二次确认' : '只读/本机动作'));
      btn.addEventListener('click', () => runAction(tool, action, g));
      return btn;
    }

    /* ── two-phase command state (ack = accepted, event = done/err) ───────── */

    function notice(message, cls) {
      const node = byId('divNotice');
      if (!node) return;
      node.textContent = message;
      node.className = 'div-notice ' + (cls || 'warn');
      node.hidden = false;
      clearTimeout(notice._t);
      notice._t = setTimeout(() => { node.hidden = true; }, 4200);
    }

    function localReject(tool, action, code, line) {
      setCmd(tool.id, {
        cseq: null, action: action.k, phase: 'rejected', accepted: 0,
        code: code, line: line || '', ms: 0
      });
      logLine(tool.id, 'ERR', 'REJECTED ' + codeLabel(code) + ' ' + action.k + ' // ' + (line || ''), 'err');
      notice('REJECTED // ' + codeLabel(code) + (line ? ' // ' + line : ''), 'err');
    }

    function runAction(tool, action, g) {
      if (!action) return;
      if (!g.ok && !action.stop) { notice(g.reason || 'GATE CLOSED', 'err'); return; }
      const collected = collectParams(tool);
      if (collected.error) { localReject(tool, action, 'BAD_PARAM', collected.error); return; }
      if (action.arm) {
        if (!D.armed) {
          notice('NOT ARMED // 先按 ARM 再执行 ' + String(action.k).toUpperCase(), 'warn');
          flashArmButton();
          return;
        }
      }
      if (action.confirm) {
        const ok = window.confirm(
          'AUTHORIZED DEVICES ONLY\n\n' +
          (tool.name || tool.id) + ' // ' + String(action.label || action.k).toUpperCase() + '\n' +
          'Only transmit to, capture from, or interfere with devices you own or are\n' +
          'explicitly authorized to test. ARM and this dialog are UI safeguards,\n' +
          'not a security or authorization gate.\n\nProceed?'
        );
        if (!ok) { notice('CANCELLED // 未发送命令', 'warn'); return; }
      }
      sendCmd(tool, action, collected.params);
    }

    function sendCmd(tool, action, params) {
      const cseq = D.cseq++;
      const arm = action.arm ? 1 : 0;
      const confirm = action.confirm ? action.k : '';
      const body = {
        t: 'cmd', v: 1, cseq: cseq, tool: tool.id, action: action.k,
        params: params, arm: arm, confirm: confirm
      };
      D.pending[cseq] = { tool: tool.id, action: action.k, at: Date.now() };
      setCmd(tool.id, {
        cseq: cseq, action: action.k, phase: 'sent', accepted: 0,
        code: 0, line: '', ms: 0
      });
      logLine(tool.id, 'CMD', '> ' + cseq + ' ' + action.k
        + (Object.keys(params).length ? ' ' + JSON.stringify(params) : '')
        + (arm ? ' ARM=1' : ''), 'cmd');
      if (tool.stream && tool.stream.k === 'table' && !action.stop) {
        D.tables[tool.id] = { rows: [] };
        if (D.selected === tool.id) { refreshTable(tool); refreshSpecial(); }
      }
      fetch('/api/cmd', {
        method: 'POST',
        cache: 'no-store',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(body)
      }).then((r) => r.text().then((txt) => ({ status: r.status, txt: txt })))
        .then((reply) => {
          let msg = null;
          try { msg = JSON.parse(reply.txt); } catch (e) { msg = null; }
          if (msg && (msg.t === 'ack' || typeof msg.code === 'number')) {
            handleAck(msg);
            return;
          }
          throw new Error('HTTP ' + reply.status + (reply.txt ? ' // ' + reply.txt.slice(0, 48) : ''));
        })
        .catch((e) => {
          setCmd(tool.id, {
            cseq: cseq, action: action.k, phase: 'rejected', accepted: 0,
            code: 'LINK_LOST', line: e.message, ms: 0
          });
          logLine(tool.id, 'ERR', 'ERR ' + codeLabel('LINK_LOST') + ' cseq=' + cseq + ' // ' + e.message, 'err');
          notice('CMD FAILED // ' + e.message, 'err');
        });
    }

    function cmdState(toolId) {
      const c = D.cmd[toolId];
      if (!c) return { cls: 'idle', text: 'CMD -- // 动作受理状态(两阶段:ACK → DONE/ERR)' };
      const cseq = c.cseq == null ? '--' : c.cseq;
      const act = c.action || '--';
      if (c.phase === 'sent') return { cls: 'sent', text: 'SENT cseq=' + cseq + ' ' + act + ' // awaiting ack' };
      if (c.phase === 'accepted') {
        return { cls: 'accepted', text: 'ACCEPTED cseq=' + cseq + ' ' + act
          + ' // ' + (c.note || (c.accepted ? 'queued, waiting for done/err (NOT done)' : 'accepted=0 (idempotent)')) };
      }
      if (c.phase === 'rejected') {
        return { cls: 'rejected', text: 'REJECTED ' + codeLabel(c.code) + ' cseq=' + cseq + ' ' + act
          + (c.line ? ' // ' + c.line : '') };
      }
      if (c.phase === 'done') {
        return { cls: 'done', text: 'DONE cseq=' + cseq + ' ' + act
          + (c.ms ? ' [' + c.ms + 'ms]' : '') + (c.line ? ' // ' + c.line : '') };
      }
      if (c.phase === 'err') {
        return { cls: 'err', text: 'ERR ' + codeLabel(c.code) + ' cseq=' + cseq + ' ' + act
          + (c.line ? ' // ' + c.line : '') };
      }
      return { cls: 'idle', text: 'CMD --' };
    }

    function refreshCmd() {
      const node = byId('divCmd');
      if (!node) return;
      const state = cmdState(D.selected);
      node.className = 'div-cmdstrip ' + state.cls;
      node.textContent = state.text;
    }

    function setCmd(toolId, state) {
      if (!toolId) return;
      D.cmd[toolId] = state;
      if (D.selected === toolId) refreshCmd();
    }

    function isStopAction(tool, k) {
      return (tool.actions || []).some((a) => a.k === k && a.stop);
    }

    function handleAck(ack) {
      if (!ack || typeof ack !== 'object') return;
      const toolId = ack.tool || (D.pending[ack.cseq] && D.pending[ack.cseq].tool) || D.selected;
      if (!toolId) return;
      delete D.pending[ack.cseq];
      const tool = D.byId[toolId];
      const current = D.cmd[toolId] || {};
      const next = {
        cseq: ack.cseq != null ? ack.cseq : current.cseq,
        action: ack.action || current.action || '--',
        accepted: Number(ack.accepted) || 0,
        code: ack.code,
        ms: ack.ms || 0,
        line: ''
      };
      const completed = current && current.cseq === next.cseq
        && (current.phase === 'done' || current.phase === 'err');
      if (ack.ok) {
        next.phase = completed ? current.phase : 'accepted';
        next.code = completed ? current.code : ack.code;
        next.line = completed ? current.line : '';
        next.ms = completed ? current.ms : next.ms;
        next.note = completed
          ? ('ack was late; result already observed: ' + current.phase.toUpperCase())
          : ((tool && isStopAction(tool, next.action))
            ? 'stop acknowledged — no DONE event by contract'
            : (next.accepted ? 'queued, waiting for done/err (not done)' : 'accepted=0 (idempotent)'));
        logLine(toolId, 'ACK', 'ACCEPTED cseq=' + next.cseq + ' ' + next.action
          + ' // ' + next.note, 'ack');
      } else {
        next.phase = 'rejected';
        const detail = [];
        if (ack.why) detail.push(ack.why);
        if (ack.busy_group) detail.push('busy=' + ack.busy_group);
        next.line = detail.filter((v, i) => detail.indexOf(v) === i).join(' ');
        logLine(toolId, 'ERR', 'REJECTED ' + codeLabel(ack.code) + ' cseq=' + next.cseq
          + ' ' + next.action + (next.line ? ' // ' + next.line : ''), 'err');
        notice('REJECTED // ' + codeLabel(ack.code)
          + (next.line ? ' // ' + next.line : ''), 'err');
      }
      setCmd(toolId, next);
      if (D.selected === toolId) { refreshStatus(); refreshSpecial(); }
    }

    /* ── status grid (latest state/event data) ────────────────────────────── */

    function statusBlock(tool) {
      const block = mk('div', 'div-block');
      block.append(blockTitle('STATUS // 状态'));
      const grid = mk('div', 'div-status');
      grid.id = 'divStatusGrid';
      block.append(grid);
      return block;
    }

    function statusEntries(tool) {
      const td = D.data[tool.id] || {};
      const data = td.data || {};
      const st = D.state || {};
      const vals = Object.assign({}, data);
      if (st.tool && st.tool.id === tool.id) {
        vals.state = st.tool.state;
        vals.armed = st.tool.armed;
        vals.progress = st.tool.progress;
        vals.elapsed_ms = st.tool.elapsed_ms;
      }
      if (vals.state === undefined) {
        vals.state = td.kind === 'done' ? 'done' : (td.kind === 'err' ? 'error' : 'idle');
      }
      const keys = [];
      (tool.status || []).forEach((s) => { if (keys.indexOf(s.k) < 0) keys.push(s.k); });
      Object.keys(data).forEach((k) => {
        if (keys.indexOf(k) < 0 && keys.length < 8) keys.push(k);
      });
      if (!keys.length) keys.push('state');
      return keys.map((k) => {
        let unit = '';
        (tool.status || []).forEach((s) => { if (s.k === k && s.unit) unit = s.unit; });
        return { k: k, v: fmtStatus(vals[k]), unit: unit };
      });
    }

    function refreshStatus() {
      const grid = byId('divStatusGrid');
      const tool = D.byId[D.selected];
      if (!grid || !tool) return;
      grid.textContent = '';
      statusEntries(tool).forEach((entry) => {
        const cell = mk('div', 'div-stat');
        cell.append(mk('div', 'div-stat-k', String(entry.k).toUpperCase()));
        cell.append(mk('div', 'div-stat-v', entry.v));
        if (entry.unit) cell.append(mk('span', 'div-stat-u', entry.unit));
        grid.append(cell);
      });
    }

    /* ── stream: log / table ──────────────────────────────────────────────── */

    function streamBlock(tool) {
      const st = tool.stream;
      if (!st) return null;
      const block = mk('div', 'div-block');
      block.append(blockTitle('STREAM // ' + String(st.k || 'log').toUpperCase()
        + (st.max ? ' // ' + st.max : '')));
      if (st.k === 'table') {
        const wrap = mk('div', 'div-table-wrap');
        const table = mk('table', 'div-table');
        const thead = mk('thead');
        const tr = mk('tr');
        (st.fields || []).forEach((f) => tr.append(mk('th', null, String(f.k).toUpperCase())));
        thead.append(tr);
        table.append(thead);
        const tbody = mk('tbody');
        tbody.id = 'divTableBody';
        table.append(tbody);
        wrap.append(table);
        block.append(wrap);
        refreshTable(tool);
      } else if (st.k === 'spectrum' || st.k === 'map') {
        block.append(mk('p', 'div-note', 'PHONE ONLY // 频谱/地图需要专用面板;该工具没有专用视图。'));
      } else {
        const log = mk('div', 'div-log');
        log.id = 'divLog';
        block.append(log);
        renderLog(tool.id, log);
      }
      return block;
    }

    function refreshTable(tool) {
      const body = byId('divTableBody');
      if (!body) return;
      const fields = (tool.stream && tool.stream.fields) || [];
      const t = D.tables[tool.id] || { rows: [] };
      body.textContent = '';
      if (!t.rows.length) {
        const tr = mk('tr');
        const td = mk('td', 'div-table-empty', 'NO ROWS // run the action');
        td.colSpan = fields.length || 1;
        tr.append(td);
        body.append(tr);
        return;
      }
      t.rows.forEach((row) => {
        const tr = mk('tr');
        fields.forEach((f) => tr.append(mk('td', null, fmtStatus(row[f.k]))));
        body.append(tr);
      });
    }

    function logRow(entry) {
      const row = mk('div', 'div-logline ' + entry.cls);
      row.append(mk('time', null, entry.t), mk('b', null, entry.label), mk('span', null, entry.text));
      return row;
    }

    function renderLog(toolId, host) {
      if (!host) return;
      host.textContent = '';
      (D.logs[toolId] || []).forEach((entry) => host.append(logRow(entry)));
      host.scrollTop = host.scrollHeight;
    }

    function logLine(toolId, label, textValue, cls) {
      const entry = {
        t: fmtClock(), label: label, cls: cls || 'sys',
        text: String(textValue == null ? '' : textValue)
      };
      const arr = D.logs[toolId] || (D.logs[toolId] = []);
      arr.push(entry);
      while (arr.length > 100) arr.shift();
      if (D.selected !== toolId) return;
      const host = byId('divLog');
      if (!host) return;
      const near = host.scrollHeight - host.scrollTop - host.clientHeight < 60;
      host.append(logRow(entry));
      while (host.childNodes.length > 100) host.removeChild(host.firstChild);
      if (near) host.scrollTop = host.scrollHeight;
    }

    // Row snapshots (AP/BLE/file tables) do not fit the 192-byte event data
    // field; the DIV console serves them from /api/rows (same getters as TFT).
    function refreshRows(toolId) {
      if (!toolId) return;
      httpJSON('/api/rows?tool=' + encodeURIComponent(toolId))
        .then((j) => {
          if (!j || !Array.isArray(j.rows)) return;
          D.tables[toolId] = { rows: j.rows };
          if (D.selected !== toolId) return;
          const tool = D.byId[toolId];
          const sp = SPECIAL[toolId];
          if (sp && sp.update && tool) sp.update(tool);
          if (tool && tool.stream && tool.stream.k === 'table' && !sp) refreshTable(tool);
        })
        .catch(() => {});
    }

    function feedTableRows(tool, ev) {
      const fields = (tool.stream && tool.stream.fields) || [];
      if (!fields.length) return;
      const t = D.tables[tool.id] || (D.tables[tool.id] = { rows: [] });
      let keyField = fields[0];
      const pref = ['mac', 'bssid', 'ssid', 'name', 'id', 'ch'];
      for (let i = 0; i < pref.length; i++) {
        let hit = null;
        for (let j = 0; j < fields.length; j++) if (fields[j].k === pref[i]) { hit = fields[j]; break; }
        if (hit) { keyField = hit; break; }
      }
      // A row needs its key field plus at least one other declared field; that
      // keeps summary events ({"state":"done","aps":4}) out of the table.
      const pick = (obj) => {
        if (!obj || typeof obj !== 'object' || Array.isArray(obj)) return null;
        if (obj[keyField.k] === undefined || obj[keyField.k] === null) return null;
        const row = {};
        let count = 0;
        fields.forEach((f) => {
          if (obj[f.k] !== undefined) { row[f.k] = obj[f.k]; count++; }
        });
        return count >= Math.min(2, fields.length) ? row : null;
      };
      const upsert = (row) => {
        const key = String(row[keyField.k]);
        let idx = -1;
        for (let i = 0; i < t.rows.length; i++) {
          if (String(t.rows[i][keyField.k]) === key) { idx = i; break; }
        }
        if (idx >= 0) t.rows[idx] = row; else t.rows.push(row);
      };
      const d = ev.data || {};
      const row = pick(d);
      if (row) upsert(row);
      [d.items, d.rows, d.data, d.list].forEach((list) => {
        if (Array.isArray(list)) list.forEach((item) => { const r = pick(item); if (r) upsert(r); });
      });
      for (const k of Object.keys(d)) {
        const v = d[k];
        if (v && typeof v === 'object' && !Array.isArray(v)) {
          const r = pick(v);
          if (r) { upsert(r); break; }
        }
      }
      while (t.rows.length > 100) t.rows.shift();
    }

    function feedSpectrum(ev) {
      const d = ev.data || {};
      let arr = null;
      if (Array.isArray(d.bins)) arr = d.bins;
      else if (Array.isArray(d.spectrum)) arr = d.spectrum;
      else if (Array.isArray(d.channels)) arr = d.channels;
      if (arr && arr.length) {
        let scale = 0;
        arr.forEach((v) => { scale = Math.max(scale, Number(v) || 0); });
        for (let i = 0; i < 128; i++) {
          const raw = Number(arr[i] != null ? arr[i] : arr[i % arr.length]) || 0;
          const norm = scale > 1 ? Math.min(1, raw / scale) : Math.max(0, Math.min(1, raw));
          D.spec[i] = Math.max(D.spec[i], norm);
        }
        return;
      }
      if (d.ch != null) {
        const ch = Number(d.ch);
        if (ch >= 0 && ch < 128) {
          const hits = Number(d.hits != null ? d.hits
            : (d.level != null ? d.level : (d.rssi != null ? d.rssi : 1))) || 0;
          const norm = hits > 1 ? Math.min(1, hits / 100) : Math.max(0, Math.min(1, hits));
          D.spec[ch] = Math.max(D.spec[ch], norm);
        }
      }
    }

    /* ── specialized panels (selected by tool id only) ────────────────────── */

    function updateWifiScan(tool) {
      const body = byId('divWifiBody');
      if (!body) return;
      const rows = (D.tables[tool.id] || { rows: [] }).rows.slice();
      rows.sort((a, b) => (Number(b.rssi) || -999) - (Number(a.rssi) || -999));
      if (D.sortWifi > 0) rows.reverse();
      body.textContent = '';
      if (!rows.length) {
        const tr = mk('tr');
        const td = mk('td', 'div-table-empty', 'NO AP // 运行 SCAN 开始扫描');
        td.colSpan = 4;
        tr.append(td);
        body.append(tr);
        return;
      }
      rows.forEach((r) => {
        const tr = mk('tr');
        tr.append(mk('td', null, r.ssid ? String(r.ssid) : '(hidden)'));
        tr.append(mk('td', 'div-rssi', r.rssi == null ? '--' : String(r.rssi)));
        tr.append(mk('td', null, r.ch == null ? '--' : String(r.ch)));
        tr.append(mk('td', 'div-auth', r.auth == null ? '--' : String(r.auth)));
        body.append(tr);
      });
    }

    function renderWifiScan(tool) {
      const block = mk('div', 'div-block div-special');
      block.append(blockTitle('AP TABLE // 按 RSSI 排序'));
      const head = mk('div', 'div-special-head');
      head.append(mk('span', null, 'SCAN 结果经 SSE 逐条写入;点击 RSSI 表头排序。'));
      head.append(mk('span', 'div-special-sort', 'SORT RSSI ' + (D.sortWifi > 0 ? '↑' : '↓')));
      block.append(head);
      const wrap = mk('div', 'div-table-wrap');
      const table = mk('table', 'div-table');
      const thead = mk('thead');
      const tr = mk('tr');
      ['SSID', 'RSSI', 'CH', 'AUTH'].forEach((label, i) => {
        const th = mk('th', i === 1 ? 'sortable' : null, label);
        if (i === 1) {
          th.addEventListener('click', () => { D.sortWifi = -D.sortWifi; renderPanel(); });
        }
        tr.append(th);
      });
      thead.append(tr);
      table.append(thead);
      const tbody = mk('tbody');
      tbody.id = 'divWifiBody';
      table.append(tbody);
      wrap.append(table);
      block.append(wrap);
      updateWifiScan(tool);
      return block;
    }

    function updateBleScan(tool) {
      const body = byId('divBleBody');
      if (!body) return;
      const rows = (D.tables[tool.id] || { rows: [] }).rows.slice();
      rows.sort((a, b) => (Number(b.rssi) || -999) - (Number(a.rssi) || -999));
      if (D.sortBle > 0) rows.reverse();
      body.textContent = '';
      if (!rows.length) {
        const tr = mk('tr');
        const td = mk('td', 'div-table-empty', 'NO DEVICE // 运行 SCAN 开始扫描');
        td.colSpan = 3;
        tr.append(td);
        body.append(tr);
        return;
      }
      rows.forEach((r) => {
        const tr = mk('tr');
        tr.append(mk('td', null, r.name ? String(r.name) : '(no name)'));
        tr.append(mk('td', 'div-rssi', r.rssi == null ? '--' : String(r.rssi)));
        tr.append(mk('td', 'div-auth', r.mac ? String(r.mac) : '--'));
        body.append(tr);
      });
    }

    function renderBleScan(tool) {
      const block = mk('div', 'div-block div-special');
      block.append(blockTitle('BLE DEVICE TABLE // 广播列表'));
      const head = mk('div', 'div-special-head');
      head.append(mk('span', null, 'HTTP 控制面;DIV 页面不提供 BLE 传输切换。'));
      head.append(mk('span', 'div-special-sort', 'SORT RSSI ' + (D.sortBle > 0 ? '↑' : '↓')));
      block.append(head);
      const wrap = mk('div', 'div-table-wrap');
      const table = mk('table', 'div-table');
      const thead = mk('thead');
      const tr = mk('tr');
      ['NAME', 'RSSI', 'MAC'].forEach((label, i) => {
        const th = mk('th', i === 1 ? 'sortable' : null, label);
        if (i === 1) {
          th.addEventListener('click', () => { D.sortBle = -D.sortBle; renderPanel(); });
        }
        tr.append(th);
      });
      thead.append(tr);
      table.append(thead);
      const tbody = mk('tbody');
      tbody.id = 'divBleBody';
      table.append(tbody);
      wrap.append(table);
      block.append(wrap);
      updateBleScan(tool);
      return block;
    }

    function drawSpectrum(canvas) {
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      const w = canvas.width;
      const h = canvas.height;
      ctx.clearRect(0, 0, w, h);
      ctx.fillStyle = 'rgba(5,7,4,0.94)';
      ctx.fillRect(0, 0, w, h);
      ctx.strokeStyle = 'rgba(143,153,88,0.22)';
      ctx.lineWidth = 1;
      for (let i = 0; i <= 8; i++) {
        const x = Math.round((w * i) / 8) + 0.5;
        ctx.beginPath();
        ctx.moveTo(x, 0);
        ctx.lineTo(x, h);
        ctx.stroke();
      }
      for (let i = 0; i <= 4; i++) {
        const y = Math.round((h * i) / 4) + 0.5;
        ctx.beginPath();
        ctx.moveTo(0, y);
        ctx.lineTo(w, y);
        ctx.stroke();
      }
      const bins = D.spec;
      const bw = w / 128;
      const grad = ctx.createLinearGradient(0, 0, 0, h);
      grad.addColorStop(0, 'rgba(255,210,74,0.95)');
      grad.addColorStop(1, 'rgba(184,116,0,0.55)');
      ctx.fillStyle = grad;
      let peak = 0;
      let peakCh = 0;
      for (let i = 0; i < 128; i++) {
        bins[i] *= 0.992;
        const v = Math.max(0, Math.min(1, bins[i]));
        if (v > peak) { peak = v; peakCh = i; }
        const bh = Math.max(1, v * (h - 8));
        ctx.fillRect(i * bw + 0.5, h - bh, Math.max(1, bw - 1), bh);
      }
      ctx.fillStyle = 'rgba(180,174,150,0.85)';
      ctx.font = '16px monospace';
      ctx.fillText('CH 0', 5, 18);
      ctx.fillText('CH 127', w - 74, 18);
      if (peak > 0.05) {
        ctx.fillStyle = 'rgba(155,240,92,0.9)';
        ctx.fillText('PEAK CH ' + peakCh + ' // ' + Math.round(peak * 100) + '%', 5, h - 8);
      }
    }

    function stopSpectrum() {
      if (D.specRaf) {
        cancelAnimationFrame(D.specRaf);
        D.specRaf = 0;
      }
    }

    function startNrfSpectrum() {
      stopSpectrum();
      const step = () => {
        const canvas = byId('divNrfCanvas');
        if (!canvas || D.selected !== 'nrf.scanner') { D.specRaf = 0; return; }
        drawSpectrum(canvas);
        D.specRaf = requestAnimationFrame(step);
      };
      D.specRaf = requestAnimationFrame(step);
    }

    function renderNrfScanner() {
      const block = mk('div', 'div-block div-special');
      block.append(blockTitle('CHANNEL SPECTRUM // 128 BINS'));
      const wrap = mk('div', 'div-spectrum');
      const canvas = mk('canvas', 'div-canvas');
      canvas.id = 'divNrfCanvas';
      canvas.width = 1024;
      canvas.height = 260;
      wrap.append(canvas);
      block.append(wrap);
      const meta = mk('div', 'div-spec-meta');
      meta.id = 'divNrfMeta';
      meta.textContent = 'STATE -- // CH --';
      block.append(meta);
      block.append(mk('p', 'div-note',
        '2.400–2.525 GHz / 128 bins;SSE event.data 的 ch+hits 或 bins[128] 驱动,无数据时自然衰减。'));
      return block;
    }

    function updateNrfScanner(tool) {
      const meta = byId('divNrfMeta');
      if (!meta) return;
      const td = D.data[tool.id] || {};
      const d = td.data || {};
      const st = D.state || {};
      const live = st.tool && st.tool.id === tool.id ? st.tool.state : null;
      const parts = ['STATE ' + (d.state || live || 'idle')];
      if (d.ch != null) parts.push('CH ' + d.ch);
      if (d.peak != null) parts.push('PEAK ' + d.peak);
      meta.textContent = parts.join(' // ');
    }

    function renderSubghzReplay(tool, g) {
      const block = mk('div', 'div-block div-special');
      block.append(blockTitle('CAPTURE / REPLAY // 脉冲'));
      const armRow = mk('div', 'div-actions');
      armRow.append(renderArm(tool, g));
      block.append(armRow);
      const big = mk('div', 'div-bigrow');
      ['capture', 'replay', 'stop'].forEach((k) => {
        let action = null;
        (tool.actions || []).forEach((a) => { if (a.k === k) action = a; });
        if (!action) return;
        const btn = mk('button', 'div-big' + (action.danger ? ' danger' : '')
          + (action.stop ? ' stop' : ''));
        btn.type = 'button';
        btn.textContent = String(action.label || k).toUpperCase();
        btn.disabled = !action.stop && !g.ok;
        btn.title = btn.disabled ? (g.reason || 'GATE CLOSED')
          : (action.danger ? '需要 ARM + 确认' : '只读/幂等');
        btn.addEventListener('click', () => runAction(tool, action, g));
        big.append(btn);
      });
      block.append(big);
      const read = mk('div', 'div-readout');
      [['PULSES', 'divSgPulses'], ['RSSI', 'divSgRssi'], ['FREQ', 'divSgFreq']].forEach((item) => {
        const cell = mk('div', 'div-read');
        cell.append(mk('span', 'div-read-k', item[0]));
        const v = mk('b', 'div-read-v', '--');
        v.id = item[1];
        cell.append(v);
        read.append(cell);
      });
      block.append(read);
      block.append(mk('p', 'div-note',
        'CAPTURE 只读;REPLAY 是 danger=1,需要 ARM + 确认;STOP 幂等且永不禁用。'));
      updateSubghzReplay(tool);
      return block;
    }

    function updateSubghzReplay(tool) {
      const td = D.data[tool.id] || {};
      const d = td.data || {};
      put(byId('divSgPulses'), d.pulses);
      put(byId('divSgRssi'), d.rssi_dbm != null ? d.rssi_dbm + ' dBm' : d.rssi);
      put(byId('divSgFreq'), d.freq_hz != null
        ? (Number(d.freq_hz) / 1000000).toFixed(3) + ' MHz' : d.freq);
    }

    function renderIrRecord(tool) {
      const block = mk('div', 'div-block div-special');
      block.append(blockTitle('LAST IR CODE // 最近码'));
      const code = mk('div', 'div-lastcode', '--');
      code.id = 'divIrCode';
      block.append(code);
      const read = mk('div', 'div-readout');
      [['PROTO', 'divIrProto'], ['BITS', 'divIrBits'], ['STATE', 'divIrState']].forEach((item) => {
        const cell = mk('div', 'div-read');
        cell.append(mk('span', 'div-read-k', item[0]));
        const v = mk('b', 'div-read-v', '--');
        v.id = item[1];
        cell.append(v);
        read.append(cell);
      });
      block.append(read);
      block.append(mk('p', 'div-note',
        'RECORD 只读;SAVE 是 danger=1,需要 ARM + 确认;STOP 幂等。'));
      updateIrRecord(tool);
      return block;
    }

    function updateIrRecord(tool) {
      const td = D.data[tool.id] || {};
      const d = td.data || {};
      let code = d.code != null ? d.code : (d.hex != null ? d.hex : (d.raw != null ? d.raw : null));
      if (code == null && td.line) {
        const m = /(?:code|hex|raw)\s*[=:]\s*([0-9a-fx]+)/i.exec(td.line);
        if (m) code = m[1];
      }
      put(byId('divIrCode'), code);
      put(byId('divIrProto'), d.proto != null ? d.proto : d.protocol);
      put(byId('divIrBits'), d.bits);
      const st = D.state || {};
      put(byId('divIrState'), (st.tool && st.tool.id === tool.id ? st.tool.state : d.state));
    }

    function renderSysSettings(tool) {
      const block = mk('div', 'div-block div-special');
      block.append(blockTitle('DEVICE SETTINGS // 亮度 / 主题 / 强调色'));
      const grid = mk('div', 'div-params big');
      (tool.params || []).forEach((p) => {
        if (p.k === 'brightness' || p.k === 'theme' || p.k === 'accent') {
          grid.append(paramField(p, true));
        }
      });
      if (!grid.childNodes.length) {
        block.append(mk('p', 'div-note', '该固件描述符没有 brightness/theme/accent 参数。'));
      } else {
        block.append(grid);
        block.append(mk('p', 'div-note', '参数只改设备 TFT;按 APPLY 提交。主题/强调色需要固件支持。'));
      }
      return block;
    }

    const SPECIAL = {
      'wifi.scan': { render: renderWifiScan, update: updateWifiScan, ownStream: true },
      'ble.scan': { render: renderBleScan, update: updateBleScan, ownStream: true },
      'nrf.scanner': {
        render: renderNrfScanner, update: updateNrfScanner, start: startNrfSpectrum,
        ownStream: true
      },
      'subghz.replay': { render: renderSubghzReplay, update: updateSubghzReplay, skipActions: true },
      'ir.record': { render: renderIrRecord, update: updateIrRecord },
      'sys.settings': { render: renderSysSettings, skipParams: true }
    };

    function refreshSpecial() {
      const tool = D.byId[D.selected];
      if (!tool) return;
      const sp = SPECIAL[tool.id];
      if (sp && sp.update) sp.update(tool);
    }

    /* ── panel assembly ───────────────────────────────────────────────────── */

    function renderPanel() {
      stopSpectrum();
      D.armBtn = null;
      X.panel.textContent = '';
      const tool = D.byId[D.selected];
      if (!tool) {
        X.panel.append(mk('div', 'div-empty big', 'SELECT A TOOL // 49 TOOLS // 8 CATEGORIES'));
        return;
      }
      const g = gateInfo(tool);
      const dng = toolDanger(tool);
      const sp = SPECIAL[tool.id] || null;

      const head = mk('div', 'div-panel-head');
      const title = mk('div', 'div-panel-title');
      title.append(mk('span', 'div-panel-no', 'TOOL'), mk('h2', null, tool.name || tool.id));
      const badges = mk('div', 'div-badges');
      badges.append(mk('em', 'div-tag cat', String(tool.cat || '--').toUpperCase()));
      badges.append(mk('em', 'div-tag code', tool.id));
      if (tool.legacy) badges.append(mk('em', 'div-tag legacy', 'LEGACY'));
      if (tool.phone_only) badges.append(mk('em', 'div-tag legacy', 'PHONE ONLY'));
      badges.append(mk('em', 'div-tag d' + dng,
        'D' + dng + ' // ' + (dng === 0 ? 'SAFE' : (dng === 1 ? 'ARM' : 'ATTACK'))));
      head.append(title, badges);
      X.panel.append(head);

      const cmd = mk('div', 'div-cmdstrip', 'CMD --');
      cmd.id = 'divCmd';
      const noticeNode = mk('div', 'div-notice warn');
      noticeNode.id = 'divNotice';
      noticeNode.hidden = true;
      const gate = mk('div', 'div-gate');
      gate.id = 'divGate';
      if (g.ok) gate.hidden = true;
      else gate.textContent = g.reason + ' // 动作按钮已禁用,工具不隐藏';
      X.panel.append(cmd, noticeNode, gate);

      const body = mk('div', 'div-panel-body');
      const host = mk('div', 'div-special-host');
      host.id = 'divSpecial';
      body.append(host);
      if (sp && sp.render) {
        const node = sp.render(tool, g);
        if (node) host.append(node);
      }
      if (!(sp && sp.skipParams)) {
        const pb = renderParams(tool);
        if (pb) body.append(pb);
      }
      if (!(sp && sp.skipActions)) body.append(renderActions(tool, g));
      body.append(statusBlock(tool));
      if (!(sp && sp.ownStream)) {
        const sb = streamBlock(tool);
        if (sb) body.append(sb);
      }
      if (dng > 0) {
        const foot = mk('div', 'div-danger');
        foot.append(mk('b', null, 'AUTHORIZED DEVICES ONLY'));
        foot.append(mk('span', null, ' // ' + (tool.name || tool.id)
          + ' — 仅对自有或获授权设备操作;ARM 与确认框只防误触,不是安全门控。'));
        body.append(foot);
      }
      X.panel.append(body);

      refreshCmd();
      refreshStatus();
      if (tool.stream && tool.stream.k === 'table' && !(sp && sp.ownStream)) refreshTable(tool);
      refreshSpecial();
      if (sp && sp.ownStream) refreshRows(tool.id);
      refreshArm();
      if (sp && sp.start) sp.start(tool);
    }

    /* ── SSE / state / events ─────────────────────────────────────────────── */

    function onDivHello(h) {
      if (!h || typeof h !== 'object') return;
      const hadCaps = !!(h.caps && Array.isArray(h.caps.list));
      const hadTools = Array.isArray(h.tools);
      D.hello = Object.assign({}, D.hello, h);
      if (hadCaps) D.capsList = h.caps.list.slice();
      if (h.limits) D.limits = h.limits;
      if (hadTools) {
        h.tools.forEach((s) => { if (s && s.id) D.sum[s.id] = s; });
      }
      updateTop();
      if (D.tools.length) renderTools();
      if (D.selected && (hadCaps || hadTools)) renderPanel();
    }

    function onDivState(msg) {
      const d = msg && msg.data ? msg.data : msg;
      if (!d || typeof d !== 'object') return;
      D.state = d;
      D.stateAt = performance.now();
      updateTop();
      if (D.selected) {
        refreshStatus();
        const tool = D.byId[D.selected];
        const sp = SPECIAL[D.selected];
        if (sp && sp.update && tool) sp.update(tool);
      }
    }

    function onDivEvent(ev) {
      if (!ev || typeof ev !== 'object') return;
      if (typeof ev.seq === 'number' && ev.seq > 0) {
        if (ev.seq <= D.lastEventSeq) return;
        D.lastEventSeq = ev.seq;
      }
      const kind = String(ev.kind || 'event');
      const code = Number(ev.code) || 0;
      const toolId = ev.tool || '';
      const tool = D.byId[toolId];
      const line = ev.line || (ev.data && Object.keys(ev.data).length
        ? JSON.stringify(ev.data) : '');
      const err = kind === 'err' || (kind === 'done' && !ev.ok);
      const cls = err ? 'err' : (kind === 'done' ? 'done'
        : (kind === 'cmd' ? 'cmd' : (kind === 'ack' ? 'ack' : 'evt')));
      const label = kind === 'done' ? 'DONE' : (kind === 'err' ? 'ERR' : kind.toUpperCase());

      if (toolId && tool) {
        const td = D.data[toolId] || (D.data[toolId] = {
          data: {}, kind: '', line: '', code: 0, ms: 0, at: 0
        });
        if (ev.data && typeof ev.data === 'object') {
          Object.assign(td.data, ev.data);
        }
        td.kind = kind;
        td.line = line;
        td.code = code;
        td.ms = ev.ms || 0;
        td.at = Date.now();
        logLine(toolId, label,
          (ev.action ? ev.action + ' ' : '') + line
            + (code ? ' // code=' + codeLabel(code) : ''), cls);
        if (tool.stream && tool.stream.k === 'table') feedTableRows(tool, ev);
        if (toolId === 'nrf.scanner') feedSpectrum(ev);
        const c = D.cmd[toolId];
        if (c && ev.cseq && c.cseq === ev.cseq) {
          if (kind === 'done') {
            c.phase = 'done';
            c.code = code;
            c.line = line;
            c.ms = ev.ms || 0;
          } else if (kind === 'err') {
            c.phase = 'err';
            c.code = code;
            c.line = line;
            c.ms = ev.ms || 0;
          }
          if (D.selected === toolId) refreshCmd();
        }
        if (D.selected === toolId) {
          refreshStatus();
          if (tool.stream && tool.stream.k === 'table' && !SPECIAL[toolId]) refreshTable(tool);
          refreshSpecial();
          if (kind === 'err') notice('ERR ' + codeLabel(code || 0) + ' // ' + line, 'err');
        }
        if (kind === 'done' || kind === 'err') refreshRows(toolId);
      } else {
        if (err) notice('ERR // ' + line, 'err');
        logLine(D.selected || '_sys', label, line, cls);
      }
    }

    function divParse(e) {
      let msg = null;
      try { msg = JSON.parse(e.data); } catch (err) { return; }
      if (!msg || typeof msg !== 'object') return;
      if (msg.t === 'hello') onDivHello(msg);
      else if (msg.t === 'state') onDivState(msg);
      else if (msg.t === 'event') onDivEvent(msg);
      else if (msg.t === 'ack') handleAck(msg);
      else if (msg.t === 'events') (msg.items || []).forEach(onDivEvent);
    }

    function syncAfterOpen() {
      httpJSON('/api/state').then(onDivState).catch(() => {});
      if (D.lastEventSeq > 0) {
        httpJSON('/api/events?since=' + D.lastEventSeq)
          .then((r) => {
            if (!r) return;
            if (r.since_too_old) { D.lastEventSeq = 0; return; }
            (r.items || []).forEach(onDivEvent);
          })
          .catch(() => {});
      }
    }

    function openDivSse() {
      try {
        const es = new EventSource('/api/sse');
        D.sse = es;
        es.onopen = () => {
          setLink('online');
          D.cseq = 1;
          D.pending = Object.create(null);
          syncAfterOpen();
        };
        es.onerror = () => { setLink('reconnecting'); };
        es.onmessage = (e) => divParse(e);
        // Named frames are not used by div_http.cpp (plain `data:`), but the
        // listeners keep the page compatible with a named-event SSE variant.
        ['hello', 'state', 'event', 'ack', 'events'].forEach((name) => {
          es.addEventListener(name, (e) => divParse(e));
        });
      } catch (e) {
        setLink('reconnecting');
      }
    }

    /* ── boot ─────────────────────────────────────────────────────────────── */

    if (hello && Array.isArray(hello.tools)) {
      hello.tools.forEach((s) => { if (s && s.id) D.sum[s.id] = s; });
    }
    setLink('connecting');
    updateTop();
    renderTools();

    httpJSON('/api/tools')
      .then((j) => {
        const items = (j && Array.isArray(j.items)) ? j.items : [];
        if (!items.length) throw new Error('no items');
        D.tools = items;
        D.byId = Object.create(null);
        items.forEach((t) => { D.byId[t.id] = t; });
        D.toolsFailed = false;
        renderTools();
        if (!D.selected) {
          let first = null;
          for (let i = 0; i < items.length && !first; i++) {
            if (gateInfo(items[i]).ok && !items[i].legacy) first = items[i];
          }
          if (!first) {
            for (let i = 0; i < items.length && !first; i++) {
              if (gateInfo(items[i]).ok) first = items[i];
            }
          }
          selectTool((first || items[0]).id);
        } else {
          renderPanel();
        }
      })
      .catch((e) => {
        D.toolsFailed = true;
        const sums = (hello && Array.isArray(hello.tools)) ? hello.tools : [];
        if (sums.length) {
          D.tools = sums.map((s) => Object.assign({}, s, {
            params: [], status: [], stream: { k: 'log', max: 100 }
          }));
          D.byId = Object.create(null);
          D.tools.forEach((t) => { D.byId[t.id] = t; });
          renderTools();
          if (!D.selected) selectTool(D.tools[0].id);
          notice('SUMMARY ONLY // /api/tools 不可用;参数表缺失', 'warn');
        } else {
          renderTools();
          notice('TOOLS UNAVAILABLE // ' + e.message, 'err');
        }
      });

    openDivSse();
    setInterval(updateTop, 1000);
    divTeardown = () => {
      stopSpectrum();
      if (D.sse) {
        try { D.sse.close(); } catch (e) { /* already closed */ }
        D.sse = null;
      }
    };
  }

  /* ---------------- boot ---------------- */

  // Decorative RF spectrum rail: generated locally, no data path.
  (() => {
    const rail = $('railBars');
    if (!rail) return;
    for (let i = 0; i < 96; i++) {
      const bar = document.createElement('i');
      bar.style.setProperty('--h', (18 + ((i * 37 + 11) % 74)) + '%');
      bar.style.setProperty('--d', ((i % 11) * -0.19).toFixed(2) + 's');
      rail.append(bar);
    }
  })();

  function startC3() {
    setArmed(false);
    text(el.uiId, UI_HASH);
    log('sys', 'RF-LAB FIELD TERMINAL // ' + S.transport.toUpperCase() + ' // UI ' + UI_HASH);
    if (S.transport === 'ble') {
      setLink('BLE SCAN', 'warn');
      ble.scan();
    } else {
      setLink('CONNECTING', 'warn');
      httpConnect();
    }
  }

  // DIV detection runs before the C3 transport starts. Both firmwares answer
  // /api/hello: C3 has no `target` (or "c3"), the DIV console reports
  // target="div". Only the DIV branch leaves the C3 path untouched; a failed or
  // timed-out probe falls back to the C3 boot, which owns its own retry loop.
  if (S.transport === 'ble') {
    startC3();
    return;
  }
  const abortProbe = typeof AbortController !== 'undefined' ? new AbortController() : null;
  const probeTimer = setTimeout(() => { if (abortProbe) abortProbe.abort(); }, 4000);
  httpJSON('/api/hello', abortProbe ? { signal: abortProbe.signal } : undefined)
    .then((h) => {
      clearTimeout(probeTimer);
      if (h && h.target === 'div') bootDiv(h);
      else startC3();
    })
    .catch(() => {
      clearTimeout(probeTimer);
      startC3();
    });
})();
