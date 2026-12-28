/* XX PRO Web Bluetooth PWA Console (v3.1)
 * Protocol matches native/main/control.h & native/main/main.c
 */
'use strict';

const ADMIN_SVC_UUID   = 'f0debc9a-7856-3412-7856-341278560000';
const ADMIN_STATE_UUID = 'f0debc9a-7856-3412-7856-341278560001';
const ADMIN_CFG_UUID   = 'f0debc9a-7856-3412-7856-341278560002';
const ADMIN_CMD_UUID   = 'f0debc9a-7856-3412-7856-341278560003';
const ADMIN_LOG_UUID   = 'f0debc9a-7856-3412-7856-341278560004';

const PROTO_VER = 1;
const STATE_LEN = 64;
const CFG_LEN = 76;

const SYS_FLAG_AUTO_RECONNECT = 0x01;
const SYS_FLAG_MERGE_DUPS     = 0x02;
const SYS_FLAG_PERSIST_SIM    = 0x04;

const SIM_FLAG_JITTER         = 0x01;
const SIM_FLAG_AUTO_SPEED     = 0x02;
const SIM_FLAG_ERG_REV_SCALE  = 0x04;
const SIM_FLAG_OFFLINE_ALLOW  = 0x08;

const CHIP_NAMES = { 0: 'ESP32', 1: 'ESP32-S3', 2: 'ESP32-C3' };
const MODE_NAMES = { 0: '空闲', 4: '基础阻力', 5: 'ERG 定功率', 17: 'SIM 坡度' };
const OWNER_NAMES = { 0: '无', 1: 'EP1 (MyWhoosh)', 2: '网页手动接管' };

// ---------- Binary Codec (exact match to C structs) ----------
function decodeFixedStr(bytes, offset, len) {
  let end = offset;
  while (end < offset + len && bytes[end] !== 0) end++;
  return new TextDecoder().decode(bytes.subarray(offset, end));
}

function encodeFixedStr(bytes, offset, len, str) {
  const raw = new TextEncoder().encode(str || '');
  const n = Math.min(raw.length, len - 1);
  bytes.fill(0, offset, offset + len);
  bytes.set(raw.subarray(0, n), offset);
}

function decodeState(dv) {
  if (dv.byteLength < STATE_LEN) return null;
  const f1 = dv.getUint8(2);
  const f2 = dv.getUint8(3);
  return {
    ver: dv.getUint8(0),
    chip: dv.getUint8(1),
    online: !!(f1 & 0x01),
    trainerLive: !!(f1 & 0x02),
    joining: !!(f1 & 0x04),
    granted: !!(f1 & 0x08),
    ep0Conn: !!(f1 & 0x10),
    ep0Sub: !!(f1 & 0x20),
    ep1Conn: !!(f1 & 0x40),
    ep1Sub: !!(f1 & 0x80),
    offlineSim: !!(f2 & 0x01),
    webManual: !!(f2 & 0x02),
    stale: !!(f2 & 0x04),
    capErg: !!(f2 & 0x08),
    capSim: !!(f2 & 0x10),
    capRes: !!(f2 & 0x20),
    hrsSub: !!(f2 & 0x40),
    uptimeS: dv.getUint32(4, true),
    rawSpeed100: dv.getUint16(8, true),
    rawRpm2: dv.getUint16(10, true),
    rawWatts: dv.getInt16(12, true),
    outSpeed100: dv.getUint16(14, true),
    outRpm2: dv.getUint16(16, true),
    outWatts: dv.getInt16(18, true),
    outHr: dv.getUint8(20),
    activeMode: dv.getUint8(21),
    activeErgW: dv.getUint16(22, true),
    activeGrade100: dv.getInt16(24, true),
    activeResLevel: dv.getUint8(26),
    ctrlOwner: dv.getUint8(27),
    rxFrames: dv.getUint32(28, true),
    txEp0: dv.getUint32(32, true),
    txEp1: dv.getUint32(36, true),
    drops: dv.getUint16(40, true),
    ok: dv.getUint16(42, true),
    req: dv.getUint16(44, true),
    errors: dv.getUint16(46, true),
    merged: dv.getUint16(48, true),
    queueLen: dv.getUint8(50),
    disconnects: dv.getUint8(51),
    freeHeap: dv.getUint32(52, true),
    minHeap: dv.getUint32(56, true),
    trainerLo: dv.getUint16(60, true),
    trainerHi: dv.getUint16(62, true)
  };
}

function defaultConfig() {
  return {
    ctrlMode: 0,
    limitAction: 0,
    sysFlags: SYS_FLAG_AUTO_RECONNECT | SYS_FLAG_MERGE_DUPS,
    powerMax: 500,
    gradeLimit: 300,
    staleTimeoutMs: 5000,
    ledLevel: 26,
    simMode: 0,
    simScope: 3,
    simFlags: SIM_FLAG_AUTO_SPEED,
    synthPowerW: 150,
    synthCadenceRpm: 85,
    synthSpeed100: 3000,
    synthHrBpm: 0,
    powerScalePct: 100,
    powerOffsetW: 0,
    cadenceScalePct: 100,
    speedScalePct: 100,
    trainerName: 'Think XX01-1004014',
    ctrlName: 'XXPRO-CTRL'
  };
}

function decodeConfig(dv) {
  if (dv.byteLength < CFG_LEN || dv.getUint8(0) !== PROTO_VER) return null;
  const u8 = new Uint8Array(dv.buffer, dv.byteOffset, dv.byteLength);
  return {
    ctrlMode: dv.getUint8(1),
    limitAction: dv.getUint8(2),
    sysFlags: dv.getUint8(3),
    powerMax: dv.getUint16(4, true),
    gradeLimit: dv.getUint16(6, true),
    staleTimeoutMs: dv.getUint16(8, true),
    ledLevel: dv.getUint8(10),
    simMode: dv.getUint8(11),
    simScope: dv.getUint8(12),
    simFlags: dv.getUint8(13),
    synthPowerW: dv.getUint16(14, true),
    synthCadenceRpm: dv.getUint16(16, true),
    synthSpeed100: dv.getUint16(18, true),
    synthHrBpm: dv.getUint8(20),
    powerScalePct: dv.getUint16(22, true),
    powerOffsetW: dv.getInt16(24, true),
    cadenceScalePct: dv.getUint16(26, true),
    speedScalePct: dv.getUint16(28, true),
    trainerName: decodeFixedStr(u8, 30, 24),
    ctrlName: decodeFixedStr(u8, 54, 20)
  };
}

function encodeConfig(c) {
  const buf = new ArrayBuffer(CFG_LEN);
  const dv = new DataView(buf);
  const u8 = new Uint8Array(buf);
  dv.setUint8(0, PROTO_VER);
  dv.setUint8(1, c.ctrlMode & 0xff);
  dv.setUint8(2, c.limitAction & 0xff);
  dv.setUint8(3, c.sysFlags & 0xff);
  dv.setUint16(4, c.powerMax, true);
  dv.setUint16(6, c.gradeLimit, true);
  dv.setUint16(8, c.staleTimeoutMs, true);
  dv.setUint8(10, c.ledLevel & 0xff);
  dv.setUint8(11, c.simMode & 0xff);
  dv.setUint8(12, c.simScope & 0xff);
  dv.setUint8(13, c.simFlags & 0xff);
  dv.setUint16(14, c.synthPowerW, true);
  dv.setUint16(16, c.synthCadenceRpm, true);
  dv.setUint16(18, c.synthSpeed100, true);
  dv.setUint8(20, c.synthHrBpm & 0xff);
  dv.setUint16(22, c.powerScalePct, true);
  dv.setInt16(24, c.powerOffsetW, true);
  dv.setUint16(26, c.cadenceScalePct, true);
  dv.setUint16(28, c.speedScalePct, true);
  encodeFixedStr(u8, 30, 24, c.trainerName);
  encodeFixedStr(u8, 54, 20, c.ctrlName);
  return u8;
}

// Export codec for Node.js verification if run outside browser
if (typeof module !== 'undefined' && module.exports) {
  module.exports = {
    STATE_LEN, CFG_LEN, decodeState, decodeConfig, encodeConfig, defaultConfig
  };
}

// ---------- Browser Application ----------
if (typeof document !== 'undefined') {
  const $ = (id) => document.getElementById(id);

  let bleDev = null;
  let chars = {};
  let demoMode = false;
  let demoTimer = null;
  let hbTimer = null;
  let rampTimer = null;
  let logPaused = false;

  let cfg = defaultConfig();
  let lastState = null;
  const logs = [];
  const MAX_LOGS = 2000;

  let demoState = {
    uptimeS: 0, rxFrames: 0, txEp0: 0, txEp1: 0, ok: 3, req: 3,
    activeMode: 5, activeErgW: 160, activeGrade100: 0, activeResLevel: 20,
    webManual: false
  };

  function toast(msg) {
    const el = $('toast');
    el.textContent = msg;
    el.classList.add('show');
    clearTimeout(toast._t);
    toast._t = setTimeout(() => el.classList.remove('show'), 2200);
  }

  function classifyLog(text) {
    const head = (text.split(/\s+/)[0] || '').toUpperCase();
    if (['TX', 'RX', 'REJECT', 'CLAMP', 'ERR', 'WARN', 'MANUAL', 'CFG'].includes(head)) return head;
    if (head === 'DISC' || head === 'LINK' || head === 'TRAINER') return 'INFO';
    return 'INFO';
  }

  function appendLog(text) {
    const now = new Date();
    const ts = now.toTimeString().slice(0, 8) + '.' + String(now.getMilliseconds()).padStart(3, '0');
    const tag = classifyLog(text);
    const entry = { iso: now.toISOString(), ts, tag, text };
    logs.push(entry);
    if (logs.length > MAX_LOGS) logs.shift();
    renderLogLine(entry);
  }

  function renderLogLine(entry) {
    const q = $('logFilter').value.trim().toLowerCase();
    if (q && !entry.text.toLowerCase().includes(q) && !entry.tag.toLowerCase().includes(q)) return;
    const box = $('logBox');
    const div = document.createElement('div');
    div.className = 'log-line';
    div.innerHTML = `<span class="log-ts">${entry.ts}</span><span class="log-tag tag-${entry.tag}">${entry.tag}</span><span></span>`;
    div.lastChild.textContent = entry.text;
    box.appendChild(div);
    while (box.childElementCount > 400) box.removeChild(box.firstChild);
    if (!logPaused) box.scrollTop = box.scrollHeight;
  }

  function rerenderLogs() {
    const box = $('logBox');
    box.innerHTML = '';
    logs.slice(-400).forEach(renderLogLine);
  }

  function setConnBadge(kind, text) {
    const b = $('connBadge');
    b.className = 'badge ' + (kind || '');
    b.innerHTML = `<span class="dot"></span>${text}`;
  }

  function updateBanner() {
    const b = $('modeBanner');
    const alerts = [];
    let isDanger = false;
    if (lastState && lastState.webManual) {
      alerts.push('网页手动接管中（App 调阻已屏蔽，断连 6 秒自动卸阻）');
      isDanger = true;
    }
    if (cfg.simMode === 2) {
      alerts.push(`纯模拟发射开启：${cfg.synthPowerW}W / ${cfg.synthCadenceRpm}rpm${cfg.synthHrBpm ? ` / ${cfg.synthHrBpm}bpm` : ''}`);
    } else if (cfg.simMode === 1) {
      alerts.push(`数据缩放转发开启：功率 ${(cfg.powerScalePct / 100).toFixed(2)}x ${cfg.powerOffsetW >= 0 ? '+' : ''}${cfg.powerOffsetW}W`);
    }
    if (cfg.ctrlMode === 3) alerts.push('全只读锁定模式（所有阻力控制已拒绝）');
    if (alerts.length) {
      b.textContent = '⚠ ' + alerts.join('  |  ');
      b.className = 'banner show' + (isDanger ? ' danger' : '');
    } else {
      b.className = 'banner';
    }
  }

  function formatUptime(s) {
    const h = Math.floor(s / 3600);
    const m = Math.floor((s % 3600) / 60);
    const sec = s % 60;
    return h ? `${h}h ${m}m ${sec}s` : `${m}m ${sec}s`;
  }

  function renderState(st) {
    lastState = st;
    $('mOutWatts').textContent = st.outWatts;
    $('mRawWatts').textContent = st.rawWatts;
    $('mOutCad').textContent = (st.outRpm2 / 2).toFixed(1);
    $('mRawCad').textContent = (st.rawRpm2 / 2).toFixed(1);
    $('mOutSpd').textContent = (st.outSpeed100 / 100).toFixed(1);
    $('mRawSpd').textContent = (st.rawSpeed100 / 100).toFixed(1);
    $('mOutHr').textContent = st.outHr > 0 ? st.outHr : '—';
    $('mHrsSub').textContent = st.hrsSub ? '已订阅' : '未订阅';

    $('stTrainer').textContent = st.trainerLive ? (st.stale ? '在线(断流)' : '在线')
      : (st.joining ? '连接中...' : (st.offlineSim ? '离线模拟中' : '搜索中'));
    const clients = (st.ep0Conn ? 1 : 0) + (st.ep1Conn ? 1 : 0);
    $('stClients').textContent = `${clients} 个骑行 App + 控制台`;
    $('stEp0').textContent = st.ep0Conn ? (st.ep0Sub ? '已订阅数据' : '已连接') : '未连接';
    $('stEp1').textContent = st.ep1Conn ? (st.ep1Sub ? '已订阅数据' : '已连接') : '未连接';
    $('stOwner').textContent = OWNER_NAMES[st.ctrlOwner] || '无';
    $('stGranted').textContent = st.granted ? '是' : '否';

    $('stActiveMode').textContent = MODE_NAMES[st.activeMode] || `0x${st.activeMode.toString(16)}`;
    $('stActiveErg').textContent = st.activeMode === 5 ? `${st.activeErgW} W` : '—';
    $('stActiveGrade').textContent = st.activeMode === 17 ? `${(st.activeGrade100 / 100).toFixed(2)} %` : '—';
    $('stActiveRes').textContent = st.activeMode === 4 ? `${(st.activeResLevel / 10).toFixed(1)}` : '—';
    $('stRange').textContent = st.trainerHi ? `${st.trainerLo} ~ ${st.trainerHi} W` : '—';

    const caps = [];
    if (st.capErg) caps.push('ERG');
    if (st.capSim) caps.push('SIM');
    if (st.capRes) caps.push('RES');
    $('stCaps').textContent = caps.length ? caps.join(' / ') : '未就绪';

    $('stUptime').textContent = `${CHIP_NAMES[st.chip] || 'ESP32'} · ${formatUptime(st.uptimeS)}`;
    $('stHeap').textContent = `${(st.freeHeap / 1024).toFixed(1)}K / ${(st.minHeap / 1024).toFixed(1)}K`;
    $('stRx').textContent = st.rxFrames;
    $('stTx').textContent = `${st.txEp0} / ${st.txEp1}`;
    $('stOkReq').textContent = `${st.ok} / ${st.req}`;
    $('stErrs').textContent = `${st.drops} / ${st.errors} / ${st.merged}`;
    $('stQLost').textContent = `${st.queueLen} / ${st.disconnects}`;

    const badge = $('liveModeBadge');
    if (st.trainerLive) {
      badge.className = 'badge ok';
      badge.textContent = st.stale ? '真机断流告警' : '真机在线';
    } else if (st.offlineSim) {
      badge.className = 'badge warn';
      badge.textContent = '离线模拟广播中';
    } else {
      badge.className = 'badge';
      badge.textContent = '等待真机上线';
    }

    $('btnTopStop').style.display = (st.trainerLive || st.webManual) ? 'inline-flex' : 'none';
    $('btnSendRes').disabled = st.trainerLive && !st.capRes;
    $('resCapHint').textContent = st.trainerLive
      ? (st.capRes ? '真机已声明支持 0x04 基础阻力等级控制。' : '当前真机 0x2ACC 未声明支持 0x04 基础阻力等级。')
      : '真机上线后自动检测 0x2ACC 是否支持 0x04 基础阻力。';

    updateBanner();
  }

  function syncChoices(containerId, val) {
    document.querySelectorAll(`#${containerId} .choice`).forEach((btn) => {
      btn.classList.toggle('active', Number(btn.dataset.val) === Number(val));
    });
  }

  function renderConfigToUI() {
    syncChoices('ctrlModeChoices', cfg.ctrlMode);
    syncChoices('simModeChoices', cfg.simMode);

    $('inPowerMax').value = cfg.powerMax;
    $('lblPowerMax').textContent = `${cfg.powerMax} W`;
    $('inGradeLim').value = cfg.gradeLimit;
    $('lblGradeLim').textContent = `±${(cfg.gradeLimit / 100).toFixed(2)}%`;
    $('inLimitAction').value = String(cfg.limitAction);
    $('inStaleMs').value = cfg.staleTimeoutMs;
    $('chkAutoReconn').checked = !!(cfg.sysFlags & SYS_FLAG_AUTO_RECONNECT);
    $('chkMergeDups').checked = !!(cfg.sysFlags & SYS_FLAG_MERGE_DUPS);
    $('chkPersistSim').checked = !!(cfg.sysFlags & SYS_FLAG_PERSIST_SIM);

    $('chkScope0').checked = !!(cfg.simScope & 0x01);
    $('chkScope1').checked = !!(cfg.simScope & 0x02);
    $('inSynthW').value = cfg.synthPowerW;
    $('lblSynthW').textContent = `${cfg.synthPowerW} W`;
    $('inSynthCad').value = cfg.synthCadenceRpm;
    $('lblSynthCad').textContent = `${cfg.synthCadenceRpm} rpm`;
    $('inSynthSpd').value = cfg.synthSpeed100;
    $('lblSynthSpd').textContent = `${(cfg.synthSpeed100 / 100).toFixed(1)} km/h`;
    $('inSynthHr').value = cfg.synthHrBpm;
    $('lblSynthHr').textContent = cfg.synthHrBpm > 0 ? `${cfg.synthHrBpm} bpm` : '关闭';

    $('chkJitter').checked = !!(cfg.simFlags & SIM_FLAG_JITTER);
    $('chkAutoSpeed').checked = !!(cfg.simFlags & SIM_FLAG_AUTO_SPEED);
    $('chkErgRev').checked = !!(cfg.simFlags & SIM_FLAG_ERG_REV_SCALE);
    $('chkOfflineAllow').checked = !!(cfg.simFlags & SIM_FLAG_OFFLINE_ALLOW);

    $('inScaleW').value = cfg.powerScalePct;
    $('lblScaleW').textContent = `${(cfg.powerScalePct / 100).toFixed(2)}x (${cfg.powerScalePct}%)`;
    $('inOffW').value = cfg.powerOffsetW;
    $('lblOffW').textContent = `${cfg.powerOffsetW >= 0 ? '+' : ''}${cfg.powerOffsetW} W`;
    $('inScaleCad').value = cfg.cadenceScalePct;
    $('lblScaleCad').textContent = `${(cfg.cadenceScalePct / 100).toFixed(2)}x (${cfg.cadenceScalePct}%)`;
    $('inScaleSpd').value = cfg.speedScalePct;
    $('lblScaleSpd').textContent = `${(cfg.speedScalePct / 100).toFixed(2)}x (${cfg.speedScalePct}%)`;

    $('inTrainerName').value = cfg.trainerName;
    $('inCtrlName').value = cfg.ctrlName;
    $('inLed').value = cfg.ledLevel;
    $('lblLed').textContent = cfg.ledLevel === 0 ? '0 (关闭)' : String(cfg.ledLevel);

    $('cardSynth').style.opacity = cfg.simMode === 2 ? '1' : '0.78';
    $('cardScale').style.opacity = cfg.simMode === 1 ? '1' : '0.78';
    updateBanner();
  }

  function readUIToConfig() {
    cfg.powerMax = Number($('inPowerMax').value);
    cfg.gradeLimit = Number($('inGradeLim').value);
    cfg.limitAction = Number($('inLimitAction').value);
    cfg.staleTimeoutMs = Number($('inStaleMs').value);
    cfg.sysFlags =
      ($('chkAutoReconn').checked ? SYS_FLAG_AUTO_RECONNECT : 0) |
      ($('chkMergeDups').checked ? SYS_FLAG_MERGE_DUPS : 0) |
      ($('chkPersistSim').checked ? SYS_FLAG_PERSIST_SIM : 0);

    cfg.simScope = ($('chkScope0').checked ? 1 : 0) | ($('chkScope1').checked ? 2 : 0);
    cfg.synthPowerW = Number($('inSynthW').value);
    cfg.synthCadenceRpm = Number($('inSynthCad').value);
    cfg.synthSpeed100 = Number($('inSynthSpd').value);
    cfg.synthHrBpm = Number($('inSynthHr').value);
    cfg.simFlags =
      ($('chkJitter').checked ? SIM_FLAG_JITTER : 0) |
      ($('chkAutoSpeed').checked ? SIM_FLAG_AUTO_SPEED : 0) |
      ($('chkErgRev').checked ? SIM_FLAG_ERG_REV_SCALE : 0) |
      ($('chkOfflineAllow').checked ? SIM_FLAG_OFFLINE_ALLOW : 0);

    cfg.powerScalePct = Number($('inScaleW').value);
    cfg.powerOffsetW = Number($('inOffW').value);
    cfg.cadenceScalePct = Number($('inScaleCad').value);
    cfg.speedScalePct = Number($('inScaleSpd').value);

    cfg.trainerName = $('inTrainerName').value.trim() || 'Think XX01-1004014';
    cfg.ctrlName = $('inCtrlName').value.trim() || 'XXPRO-CTRL';
    cfg.ledLevel = Number($('inLed').value);
  }

  async function writeConfig() {
    readUIToConfig();
    if (demoMode) {
      demoState.webManual = (cfg.ctrlMode === 2);
      appendLog(`CFG demo applied mode=${cfg.ctrlMode} sim=${cfg.simMode}`);
      toast('演示模式配置已应用');
      updateBanner();
      return;
    }
    if (!chars.cfg) { toast('请先连接 XXPRO-CFG'); return; }
    try {
      const payload = encodeConfig(cfg);
      await chars.cfg.writeValueWithResponse(payload);
      // Read back sanitized config
      const rb = await chars.cfg.readValue();
      const dec = decodeConfig(rb);
      if (dec) cfg = dec;
      renderConfigToUI();
      toast('配置已写入板卡并生效');
    } catch (e) {
      appendLog(`ERR writeConfig: ${e.message}`);
      toast('写入配置失败');
    }
  }

  async function sendCmd(bytes, desc) {
    if (demoMode) {
      const cmd = bytes[0];
      if (cmd === 0x1F) {
        demoState.webManual = false;
        cfg.ctrlMode = 0;
        demoState.activeMode = 0;
        renderConfigToUI();
        appendLog('MANUAL EMERGENCY UNLOAD (demo)');
      } else if (cmd === 0x11) {
        const w = bytes[1] | (bytes[2] << 8);
        demoState.webManual = true;
        cfg.ctrlMode = 2;
        demoState.activeMode = 5;
        demoState.activeErgW = w;
        demoState.req++; demoState.ok++;
        renderConfigToUI();
        appendLog(`MANUAL tx 05${bytes[1].toString(16).padStart(2,'0')}${bytes[2].toString(16).padStart(2,'0')} -> ERG ${w}W`);
      } else if (cmd === 0x12) {
        const dv = new DataView(new Uint8Array(bytes).buffer);
        const g = dv.getInt16(3, true);
        demoState.webManual = true;
        cfg.ctrlMode = 2;
        demoState.activeMode = 17;
        demoState.activeGrade100 = g;
        demoState.req++; demoState.ok++;
        renderConfigToUI();
        appendLog(`MANUAL SIM grade=${(g / 100).toFixed(2)}%`);
      } else if (cmd === 0x02) {
        cfg = defaultConfig();
        renderConfigToUI();
        appendLog('CFG factory reset (demo)');
      } else if (cmd !== 0x10) {
        appendLog(`CMD 0x${cmd.toString(16)} ${desc || ''}`);
      }
      if (desc) toast(desc);
      return;
    }
    if (!chars.cmd) { toast('请先连接 XXPRO-CFG'); return; }
    try {
      await chars.cmd.writeValueWithResponse(new Uint8Array(bytes));
      if (desc) toast(desc);
    } catch (e) {
      appendLog(`ERR cmd 0x${bytes[0].toString(16)}: ${e.message}`);
      toast('指令发送失败');
    }
  }

  function startHeartbeat() {
    stopHeartbeat();
    hbTimer = setInterval(() => {
      if (lastState && lastState.webManual && (chars.cmd || demoMode)) {
        sendCmd([0x10]);
      }
    }, 2000);
  }

  function stopHeartbeat() {
    clearInterval(hbTimer);
    hbTimer = null;
  }

  async function connectBLE() {
    if (!navigator.bluetooth) {
      toast('当前浏览器不支持 Web Bluetooth（请用安卓/PC Chrome 或 Edge）');
      return;
    }
    stopDemo();
    try {
      setConnBadge('warn', '扫描中...');
      bleDev = await navigator.bluetooth.requestDevice({
        filters: [{ services: [ADMIN_SVC_UUID] }],
        optionalServices: [ADMIN_SVC_UUID]
      });
      bleDev.addEventListener('gattserverdisconnected', onDisconnected);
      setConnBadge('warn', '连接中...');
      const server = await bleDev.gatt.connect();
      const svc = await server.getPrimaryService(ADMIN_SVC_UUID);
      chars.state = await svc.getCharacteristic(ADMIN_STATE_UUID);
      chars.cfg = await svc.getCharacteristic(ADMIN_CFG_UUID);
      chars.cmd = await svc.getCharacteristic(ADMIN_CMD_UUID);
      chars.log = await svc.getCharacteristic(ADMIN_LOG_UUID);

      // Read initial config & state
      const cfgVal = await chars.cfg.readValue();
      const decCfg = decodeConfig(cfgVal);
      if (decCfg) cfg = decCfg;
      renderConfigToUI();

      const stVal = await chars.state.readValue();
      const decSt = decodeState(stVal);
      if (decSt) renderState(decSt);

      // Subscribe notifications
      chars.state.addEventListener('characteristicvaluechanged', (ev) => {
        const s = decodeState(ev.target.value);
        if (s) renderState(s);
      });
      await chars.state.startNotifications();

      chars.cmd.addEventListener('characteristicvaluechanged', (ev) => {
        const dv = ev.target.value;
        if (dv.byteLength >= 3) {
          const c = dv.getUint8(1), rc = dv.getUint8(2);
          if (c !== 0x10) appendLog(`ACK cmd=0x${c.toString(16)} rc=${rc}`);
          if (c === 0x02 && rc === 0) {
            chars.cfg.readValue().then((v) => {
              const d = decodeConfig(v);
              if (d) { cfg = d; renderConfigToUI(); }
            });
          }
        }
      });
      await chars.cmd.startNotifications();

      chars.log.addEventListener('characteristicvaluechanged', (ev) => {
        const line = new TextDecoder().decode(ev.target.value);
        appendLog(line);
      });
      await chars.log.startNotifications();

      setConnBadge('ok', bleDev.name || 'XXPRO-CFG');
      $('btnConnect').textContent = '断开连接';
      appendLog(`LINK connected to ${bleDev.name || 'XXPRO-CFG'}`);
      startHeartbeat();
      toast('已连接到 XXPRO-CFG');
    } catch (e) {
      setConnBadge('', '未连接');
      if (e.name !== 'NotFoundError') {
        appendLog(`ERR BLE: ${e.message}`);
        toast('连接失败: ' + e.message);
      }
    }
  }

  function onDisconnected() {
    stopHeartbeat();
    stopRamp();
    chars = {};
    setConnBadge('', '未连接');
    $('btnConnect').textContent = '连接 XXPRO-CFG';
    appendLog('DISC XXPRO-CFG disconnected');
    toast('蓝牙已断开');
  }

  function startDemo() {
    if (bleDev && bleDev.gatt.connected) bleDev.gatt.disconnect();
    demoMode = true;
    setConnBadge('warn', '离线演示');
    $('btnDemo').textContent = '退出演示';
    renderConfigToUI();
    appendLog('INFO 进入离线演示模式（未连接实体板卡）');
    clearInterval(demoTimer);
    demoTimer = setInterval(() => {
      demoState.uptimeS += 1;
      demoState.rxFrames += 4;
      demoState.txEp0 += 4;
      demoState.txEp1 += 4;
      const rawW = Math.max(0, Math.round(165 + Math.sin(demoState.uptimeS / 4) * 18));
      const rawCad = 86 + Math.round(Math.cos(demoState.uptimeS / 5) * 3);
      const rawSpd = Math.round(3050 + rawW * 2);
      let outW = rawW, outCad = rawCad, outSpd = rawSpd, outHr = cfg.synthHrBpm;
      if (cfg.simMode === 1) {
        outW = Math.max(0, Math.round(rawW * cfg.powerScalePct / 100 + cfg.powerOffsetW));
        outCad = Math.round(rawCad * cfg.cadenceScalePct / 100);
        outSpd = Math.round(rawSpd * cfg.speedScalePct / 100);
      } else if (cfg.simMode === 2) {
        const j = (cfg.simFlags & SIM_FLAG_JITTER) ? Math.round(Math.sin(demoState.uptimeS) * 2) : 0;
        outW = Math.max(0, cfg.synthPowerW + j);
        outCad = Math.max(0, cfg.synthCadenceRpm + (j ? Math.sign(j) : 0));
        outSpd = (cfg.simFlags & SIM_FLAG_AUTO_SPEED) ? Math.round(outW * 16 + 400) : cfg.synthSpeed100;
      }
      renderState({
        ver: 1, chip: 2, online: true, trainerLive: true, joining: false, granted: true,
        ep0Conn: true, ep0Sub: true, ep1Conn: true, ep1Sub: true,
        offlineSim: false, webManual: demoState.webManual, stale: false,
        capErg: true, capSim: true, capRes: false, hrsSub: outHr > 0,
        uptimeS: demoState.uptimeS,
        rawSpeed100: rawSpd, rawRpm2: rawCad * 2, rawWatts: rawW,
        outSpeed100: outSpd, outRpm2: outCad * 2, outWatts: outW, outHr,
        activeMode: demoState.activeMode, activeErgW: demoState.activeErgW,
        activeGrade100: demoState.activeGrade100, activeResLevel: demoState.activeResLevel,
        ctrlOwner: demoState.webManual ? 2 : 1,
        rxFrames: demoState.rxFrames, txEp0: demoState.txEp0, txEp1: demoState.txEp1,
        drops: 0, ok: demoState.ok, req: demoState.req, errors: 0, merged: 2,
        queueLen: 0, disconnects: 0, freeHeap: 168400, minHeap: 152100,
        trainerLo: 0, trainerHi: 1500
      });
    }, 500);
    startHeartbeat();
  }

  function stopDemo() {
    if (!demoMode) return;
    demoMode = false;
    clearInterval(demoTimer);
    demoTimer = null;
    stopHeartbeat();
    stopRamp();
    setConnBadge('', '未连接');
    $('btnDemo').textContent = '离线演示';
  }

  function stopRamp() {
    if (rampTimer) {
      clearInterval(rampTimer);
      rampTimer = null;
      $('btnRampTest').textContent = '启动阶梯自动测试';
    }
  }

  function downloadFile(filename, content, mime) {
    const blob = new Blob([content], { type: mime });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = filename;
    a.click();
    URL.revokeObjectURL(url);
  }

  // ---------- Event Wiring ----------
  document.querySelectorAll('.tab').forEach((tab) => {
    tab.addEventListener('click', () => {
      document.querySelectorAll('.tab').forEach((t) => t.classList.remove('active'));
      document.querySelectorAll('.tab-panel').forEach((p) => p.classList.remove('active'));
      tab.classList.add('active');
      $('tab-' + tab.dataset.tab).classList.add('active');
    });
  });

  $('btnConnect').addEventListener('click', () => {
    if (bleDev && bleDev.gatt.connected) bleDev.gatt.disconnect();
    else connectBLE();
  });

  $('btnDemo').addEventListener('click', () => {
    if (demoMode) stopDemo();
    else startDemo();
  });

  $('btnTopStop').addEventListener('click', () => sendCmd([0x1F], '已发送一键卸阻复位'));
  $('btnEmergencyStop').addEventListener('click', () => sendCmd([0x1F], '已发送紧急卸阻复位'));

  document.querySelectorAll('#ctrlModeChoices .choice').forEach((btn) => {
    btn.addEventListener('click', () => {
      cfg.ctrlMode = Number(btn.dataset.val);
      syncChoices('ctrlModeChoices', cfg.ctrlMode);
      updateBanner();
    });
  });

  document.querySelectorAll('#simModeChoices .choice').forEach((btn) => {
    btn.addEventListener('click', () => {
      cfg.simMode = Number(btn.dataset.val);
      syncChoices('simModeChoices', cfg.simMode);
      $('cardSynth').style.opacity = cfg.simMode === 2 ? '1' : '0.78';
      $('cardScale').style.opacity = cfg.simMode === 1 ? '1' : '0.78';
      updateBanner();
    });
  });

  // Live range labels
  $('inPowerMax').addEventListener('input', (e) => $('lblPowerMax').textContent = `${e.target.value} W`);
  $('inGradeLim').addEventListener('input', (e) => $('lblGradeLim').textContent = `±${(e.target.value / 100).toFixed(2)}%`);
  $('inSynthW').addEventListener('input', (e) => $('lblSynthW').textContent = `${e.target.value} W`);
  $('inSynthCad').addEventListener('input', (e) => $('lblSynthCad').textContent = `${e.target.value} rpm`);
  $('inSynthSpd').addEventListener('input', (e) => $('lblSynthSpd').textContent = `${(e.target.value / 100).toFixed(1)} km/h`);
  $('inSynthHr').addEventListener('input', (e) => $('lblSynthHr').textContent = Number(e.target.value) > 0 ? `${e.target.value} bpm` : '关闭');
  $('inScaleW').addEventListener('input', (e) => $('lblScaleW').textContent = `${(e.target.value / 100).toFixed(2)}x (${e.target.value}%)`);
  $('inOffW').addEventListener('input', (e) => $('lblOffW').textContent = `${Number(e.target.value) >= 0 ? '+' : ''}${e.target.value} W`);
  $('inScaleCad').addEventListener('input', (e) => $('lblScaleCad').textContent = `${(e.target.value / 100).toFixed(2)}x (${e.target.value}%)`);
  $('inScaleSpd').addEventListener('input', (e) => $('lblScaleSpd').textContent = `${(e.target.value / 100).toFixed(2)}x (${e.target.value}%)`);
  $('inLed').addEventListener('input', (e) => $('lblLed').textContent = Number(e.target.value) === 0 ? '0 (关闭)' : e.target.value);

  $('inManErg').addEventListener('input', (e) => $('lblManErg').textContent = `${e.target.value} W`);
  $('inManGrade').addEventListener('input', (e) => $('lblManGrade').textContent = `${(e.target.value / 100).toFixed(2)} %`);
  $('inManRes').addEventListener('input', (e) => $('lblManRes').textContent = `${e.target.value} (${(e.target.value / 10).toFixed(1)})`);

  // Apply / Save / Reset buttons
  $('btnApplyPolicy').addEventListener('click', writeConfig);
  $('btnApplyPolicy2').addEventListener('click', writeConfig);
  $('btnApplySim').addEventListener('click', writeConfig);
  $('btnApplyDev').addEventListener('click', writeConfig);
  $('btnSaveNvsPolicy').addEventListener('click', async () => { await writeConfig(); await sendCmd([0x01], '已保存到 Flash (NVS)'); });
  $('btnSaveNvs').addEventListener('click', async () => { await writeConfig(); await sendCmd([0x01], '已保存到 Flash (NVS)'); });
  $('btnResetEps').addEventListener('click', () => sendCmd([0x04], '已断开下游 App 以刷新权限'));
  $('btnReconnectTrainer').addEventListener('click', () => sendCmd([0x05], '已触发上游真机重连'));
  $('btnFactoryReset').addEventListener('click', () => {
    if (confirm('确认清除 NVS 并恢复出厂默认配置？')) sendCmd([0x02], '已恢复出厂默认');
  });
  $('btnReboot').addEventListener('click', () => {
    if (confirm('确认重启 ESP32？')) sendCmd([0x03], '板卡正在重启...');
  });

  // App-sim presets & ramp
  document.querySelectorAll('.preset-synth').forEach((btn) => {
    btn.addEventListener('click', () => {
      cfg.simMode = 2;
      $('inSynthW').value = btn.dataset.w;
      $('inSynthCad').value = btn.dataset.c;
      $('inSynthHr').value = btn.dataset.h;
      syncChoices('simModeChoices', 2);
      $('lblSynthW').textContent = `${btn.dataset.w} W`;
      $('lblSynthCad').textContent = `${btn.dataset.c} rpm`;
      $('lblSynthHr').textContent = Number(btn.dataset.h) > 0 ? `${btn.dataset.h} bpm` : '关闭';
      writeConfig();
    });
  });

  $('btnRestorePass').addEventListener('click', () => {
    stopRamp();
    cfg.simMode = 0;
    cfg.synthHrBpm = 0;
    cfg.powerScalePct = 100;
    cfg.powerOffsetW = 0;
    cfg.cadenceScalePct = 100;
    cfg.speedScalePct = 100;
    renderConfigToUI();
    writeConfig();
  });

  $('btnRampTest').addEventListener('click', () => {
    if (rampTimer) { stopRamp(); toast('阶梯自动测试已停止'); return; }
    const steps = [100, 150, 200, 250, 150, 100];
    let idx = 0;
    const applyStep = () => {
      cfg.simMode = 2;
      $('inSynthW').value = steps[idx];
      $('lblSynthW').textContent = `${steps[idx]} W`;
      syncChoices('simModeChoices', 2);
      writeConfig();
      appendLog(`INFO 阶梯测试第 ${idx + 1}/${steps.length} 段: ${steps[idx]} W`);
      idx = (idx + 1) % steps.length;
    };
    applyStep();
    rampTimer = setInterval(applyStep, 15000);
    $('btnRampTest').textContent = '停止阶梯测试';
  });

  // Manual trainer control buttons
  document.querySelectorAll('.step-erg').forEach((btn) => {
    btn.addEventListener('click', () => {
      const next = Math.max(0, Math.min(2000, Number($('inManErg').value) + Number(btn.dataset.d)));
      $('inManErg').value = next;
      $('lblManErg').textContent = `${next} W`;
    });
  });
  document.querySelectorAll('.set-erg').forEach((btn) => {
    btn.addEventListener('click', () => {
      $('inManErg').value = btn.dataset.w;
      $('lblManErg').textContent = `${btn.dataset.w} W`;
    });
  });
  $('btnSendErg').addEventListener('click', () => {
    const w = Math.max(0, Math.min(2000, Number($('inManErg').value)));
    sendCmd([0x11, w & 0xff, (w >> 8) & 0xff], `已下发 ERG ${w} W`);
  });

  document.querySelectorAll('.step-grade').forEach((btn) => {
    btn.addEventListener('click', () => {
      const d = Number(btn.dataset.d);
      const next = d === 0 ? 0 : Math.max(-2000, Math.min(2000, Number($('inManGrade').value) + d));
      $('inManGrade').value = next;
      $('lblManGrade').textContent = `${(next / 100).toFixed(2)} %`;
    });
  });
  $('btnSendSim').addEventListener('click', () => {
    const wind = Math.round(Number($('inManWind').value) * 1000);
    const grade = Math.round(Number($('inManGrade').value));
    const crr = Math.max(0, Math.min(100, Math.round(Number($('inManCrr').value) * 10000)));
    const cw = Math.max(0, Math.min(100, Math.round(Number($('inManCw').value) * 100)));
    const buf = new ArrayBuffer(7);
    const dv = new DataView(buf);
    dv.setUint8(0, 0x12);
    dv.setInt16(1, Math.max(-5000, Math.min(5000, wind)), true);
    dv.setInt16(3, Math.max(-2000, Math.min(2000, grade)), true);
    dv.setUint8(5, crr);
    dv.setUint8(6, cw);
    sendCmd(new Uint8Array(buf), `已下发 SIM ${(grade / 100).toFixed(2)}%`);
  });

  $('btnSendRes').addEventListener('click', () => {
    const lv = Number($('inManRes').value) & 0xff;
    sendCmd([0x13, lv], `已下发阻力等级 ${(lv / 10).toFixed(1)}`);
  });

  document.querySelectorAll('.raw-ftms').forEach((btn) => {
    btn.addEventListener('click', () => {
      const op = Number(btn.dataset.op);
      const bytes = btn.dataset.p !== undefined ? [0x14, op, Number(btn.dataset.p)] : [0x14, op];
      sendCmd(bytes, `已发送 FTMS 0x${op.toString(16).padStart(2, '0')}`);
    });
  });

  $('btnReleaseManual').addEventListener('click', () => {
    cfg.ctrlMode = 0;
    syncChoices('ctrlModeChoices', 0);
    writeConfig();
  });

  // Logs & Export
  $('logFilter').addEventListener('input', rerenderLogs);
  $('btnPauseLog').addEventListener('click', () => {
    logPaused = !logPaused;
    $('btnPauseLog').textContent = logPaused ? '继续滚动' : '暂停滚动';
  });
  $('btnClearLog').addEventListener('click', () => {
    logs.length = 0;
    $('logBox').innerHTML = '';
  });
  $('btnExportJson').addEventListener('click', () => {
    const payload = {
      exportedAt: new Date().toISOString(),
      config: cfg,
      lastState,
      logs
    };
    downloadFile(`xxpro-log-${Date.now()}.json`, JSON.stringify(payload, null, 2), 'application/json');
    toast('已导出 JSON 日志');
  });
  $('btnExportCsv').addEventListener('click', () => {
    const rows = ['timestamp,tag,message'];
    for (const l of logs) {
      rows.push(`"${l.iso}","${l.tag}","${l.text.replace(/"/g, '""')}"`);
    }
    downloadFile(`xxpro-log-${Date.now()}.csv`, '\ufeff' + rows.join('\n'), 'text/csv;charset=utf-8');
    toast('已导出 CSV 日志');
  });

  renderConfigToUI();

  if ('serviceWorker' in navigator && location.protocol.startsWith('http')) {
    navigator.serviceWorker.register('./sw.js').catch(() => {});
  }
}
