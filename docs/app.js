/* XX PRO Web Bluetooth PWA Console (v3.9.4)
 * Protocol matches native/main/control.h & native/main/main.c
 */
'use strict';

const ADMIN_SVC_UUID   = 'f0debc9a-7856-3412-7856-341278560000';
const ADMIN_STATE_UUID = 'f0debc9a-7856-3412-7856-341278560001';
const ADMIN_CFG_UUID   = 'f0debc9a-7856-3412-7856-341278560002';
const ADMIN_CMD_UUID   = 'f0debc9a-7856-3412-7856-341278560003';
const ADMIN_LOG_UUID   = 'f0debc9a-7856-3412-7856-341278560004';

const PROTO_VER = 1;
const STATE_MIN_LEN = 64;
const STATE_LEN = 82;
const CFG_LEN = 169;

const EP_ADMIN = 0;
const EP_ZHIQI = 1;
const EP_FTMS  = 2;
const EP_TACX  = 3;
const EP_HR    = 4;
const DEFAULT_CTRL_PRIO = [EP_FTMS, EP_TACX, EP_ZHIQI];

const SYS_FLAG_AUTO_RECONNECT = 0x01;
const SYS_FLAG_MERGE_DUPS     = 0x02;
const SYS_FLAG_PERSIST_SIM    = 0x04;
const SYS_FLAG_EXPOSE_HRS     = 0x08;
const SYS_FLAG_EP0_DISABLE    = 0x10;
const SYS_FLAG_EP1_DISABLE    = 0x20;
const SYS_FLAG_DEBUG_LOG      = 0x40;

const HR_OUT_BLE_ADV          = 0x01;
const HR_OUT_FTMS_EP0         = 0x02;
const HR_OUT_FTMS_EP1         = 0x04;
const HR_OUT_PAUSE_WHEN_ZERO  = 0x08;

const TACX_FLAG_ENABLE        = 0x01;
const TACX_FLAG_EMBED_HR      = 0x02;
const TACX_MODELS = [
  { id: 0, label: 'Tacx NEO 2T', dis: 'T2875', antId: 2875, defName: 'Tacx Neo 2T 04014' },
  { id: 1, label: 'Tacx FLUX 2', dis: 'T2980', antId: 2980, defName: 'Tacx Flux 2 04014' },
  { id: 2, label: 'Tacx NEO 3M', dis: 'T8000', antId: 2890, defName: 'Tacx Neo 3M 04014' }
];

const SIM_FLAG_JITTER         = 0x01;
const SIM_FLAG_AUTO_SPEED     = 0x02;
const SIM_FLAG_ERG_REV_SCALE  = 0x04;
const SIM_FLAG_OFFLINE_ALLOW  = 0x08;

const CHIP_NAMES = { 0: 'ESP32', 1: 'ESP32-S3', 2: 'ESP32-C3' };
const MODE_NAMES = { 0: '空闲', 4: '基础阻力', 5: 'ERG 定功率', 17: 'SIM 坡度' };
const OWNER_NAMES = { 0: '无', 1: 'EP1 (智骑规范)', 2: 'EP2 (FTMS 规范)', 3: 'EP3 (Tacx 规范)', 4: 'EP0 (控制台)' };
const RESET_REASONS = {
  0: '未知', 1: '上电复位', 2: '外部引脚', 3: '软件重启',
  4: '异常 Panic', 5: '中断 WDT', 6: '任务 WDT', 7: '其他 WDT',
  8: '深睡唤醒', 9: '欠压复位'
};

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
  if (dv.byteLength < STATE_MIN_LEN) return null;
  const f1 = dv.getUint8(2);
  const f2 = dv.getUint8(3);
  const hasV32 = dv.byteLength >= 68;
  const hasV33 = dv.byteLength >= 72;
  const hasV38 = dv.byteLength >= 76;
  const hasV310 = dv.byteLength >= 82;
  const f3 = hasV38 ? dv.getUint8(72) : 0;
  const f4 = hasV310 ? dv.getUint8(76) : 0;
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
    cpsSub: !!(f2 & 0x80),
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
    trainerHi: dv.getUint16(62, true),
    trainerRssi: hasV32 ? dv.getInt8(64) : -127,
    ep0Rssi: hasV32 ? dv.getInt8(65) : -127,
    ep1Rssi: hasV32 ? dv.getInt8(66) : -127,
    fwMinor: hasV32 ? dv.getUint8(67) : 1,
    lastCtrlRttMs: hasV33 ? dv.getUint16(68, true) : 0,
    resetReason: hasV33 ? dv.getUint8(70) : 0,
    btnEvents: hasV33 ? dv.getUint8(71) : 0,
    hrLive: !!(f3 & 0x01),
    hrJoining: !!(f3 & 0x02),
    ep3Adv: !!(f3 & 0x04),
    ep3Conn: !!(f3 & 0x08),
    ep3Sub: !!(f3 & 0x10),
    ep0Adv: !!(f3 & 0x20),
    ep1Adv: !!(f3 & 0x40),
    hrStale: !!(f3 & 0x80),
    hrRssi: hasV38 ? dv.getInt8(73) : -127,
    rawHrBpm: hasV38 ? dv.getUint8(74) : 0,
    ep3Rssi: hasV38 ? dv.getInt8(75) : -127,
    ep4Adv: !!(f4 & 0x01),
    ep4Conn: !!(f4 & 0x02),
    ep4Sub: !!(f4 & 0x04),
    ep4FecSub: !!(f4 & 0x08),
    ep4Rssi: hasV310 ? dv.getInt8(77) : -127,
    txEp4: hasV310 ? dv.getUint32(78, true) : 0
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
    simScope: 7,
    simFlags: SIM_FLAG_AUTO_SPEED,
    synthPowerW: 150,
    synthCadenceRpm: 85,
    synthSpeed100: 3000,
    synthHrBpm: 0,
    powerSmoothS: 0,
    powerScalePct: 100,
    powerOffsetW: 0,
    cadenceScalePct: 100,
    speedScalePct: 100,
    trainerName: 'Think XX01-1004014',
    ctrlName: 'XXPRO-CTRL',
    hrName: '',
    ep0Name: '',
    hrOutFlags: HR_OUT_PAUSE_WHEN_ZERO,
    hrAdvName: 'XXPRO-HR',
    tacxFlags: 0,
    tacxModel: 0,
    tacxName: 'Tacx Neo 2T 04014',
    ctrlPrio: [...DEFAULT_CTRL_PRIO]
  };
}

function sanitizeCtrlPrio(arr) {
  if (!Array.isArray(arr) || arr.length !== 3) return [...DEFAULT_CTRL_PRIO];
  const seen = new Set();
  const out = [];
  for (const x of arr) {
    const v = Number(x);
    if (v !== EP_ZHIQI && v !== EP_FTMS && v !== EP_TACX) return [...DEFAULT_CTRL_PRIO];
    if (seen.has(v)) return [...DEFAULT_CTRL_PRIO];
    seen.add(v);
    out.push(v);
  }
  return out;
}

function resolveCtrlOwner(c, st) {
  if (!c || c.ctrlMode === 3) return 0;
  if (c.ctrlMode === 2 || (st && st.webManual)) return 4;
  if (c.simMode === 2 && st && st.trainerLive) return 4;
  const prio = sanitizeCtrlPrio(c.ctrlPrio);
  const conn = {
    [EP_ZHIQI]: !(c.sysFlags & SYS_FLAG_EP0_DISABLE) && !!(st && st.ep0Conn),
    [EP_FTMS]: !(c.sysFlags & SYS_FLAG_EP1_DISABLE) && !!(st && st.ep1Conn),
    [EP_TACX]: !!(c.tacxFlags & TACX_FLAG_ENABLE) && !!(st && st.ep4Conn)
  };
  for (const ep of prio) {
    if (conn[ep]) return ep;
  }
  return 0;
}

function decodeConfig(dv) {
  if (dv.byteLength < 76 || dv.getUint8(0) !== PROTO_VER) return null;
  const u8 = new Uint8Array(dv.buffer, dv.byteOffset, dv.byteLength);
  const sysFlags = dv.getUint8(3);
  const hasV39 = dv.byteLength >= 144;
  const hasV310 = dv.byteLength >= 166;
  const hasPrio = dv.byteLength >= 169;
  let ctrlMode = dv.getUint8(1);
  let ctrlPrio = hasPrio ? sanitizeCtrlPrio([dv.getUint8(166), dv.getUint8(167), dv.getUint8(168)]) : [...DEFAULT_CTRL_PRIO];
  if (ctrlMode === 4) { ctrlMode = 0; ctrlPrio = [EP_ZHIQI, EP_FTMS, EP_TACX]; }
  else if (ctrlMode === 5) { ctrlMode = 0; ctrlPrio = [EP_TACX, EP_FTMS, EP_ZHIQI]; }
  else if (ctrlMode === 1 || ctrlMode > 3) { ctrlMode = 0; }
  return {
    ctrlMode,
    limitAction: dv.getUint8(2),
    sysFlags,
    powerMax: dv.getUint16(4, true),
    gradeLimit: dv.getUint16(6, true),
    staleTimeoutMs: dv.getUint16(8, true),
    ledLevel: dv.getUint8(10),
    simMode: dv.getUint8(11),
    simScope: hasV310 ? dv.getUint8(12) : (dv.getUint8(12) | 0x04),
    simFlags: dv.getUint8(13),
    synthPowerW: dv.getUint16(14, true),
    synthCadenceRpm: dv.getUint16(16, true),
    synthSpeed100: dv.getUint16(18, true),
    synthHrBpm: dv.getUint8(20),
    powerSmoothS: dv.getUint8(21),
    powerScalePct: dv.getUint16(22, true),
    powerOffsetW: dv.getInt16(24, true),
    cadenceScalePct: dv.getUint16(26, true),
    speedScalePct: dv.getUint16(28, true),
    trainerName: decodeFixedStr(u8, 30, 24),
    ctrlName: decodeFixedStr(u8, 54, 20),
    hrName: dv.byteLength >= 100 ? decodeFixedStr(u8, 76, 24) : '',
    ep0Name: dv.byteLength >= 124 ? decodeFixedStr(u8, 100, 24) : '',
    hrOutFlags: hasV39 ? dv.getUint8(124) : ((sysFlags & SYS_FLAG_EXPOSE_HRS) ? (HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1) : 0),
    hrAdvName: hasV39 ? (decodeFixedStr(u8, 125, 19) || 'XXPRO-HR') : 'XXPRO-HR',
    tacxFlags: hasV310 ? dv.getUint8(144) : 0,
    tacxModel: hasV310 ? Math.min(2, dv.getUint8(145)) : 0,
    tacxName: hasV310 ? (decodeFixedStr(u8, 146, 20) || 'Tacx Neo 2T 04014') : 'Tacx Neo 2T 04014',
    ctrlPrio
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
  dv.setUint8(21, (c.powerSmoothS || 0) & 0xff);
  dv.setUint16(22, c.powerScalePct, true);
  dv.setInt16(24, c.powerOffsetW, true);
  dv.setUint16(26, c.cadenceScalePct, true);
  dv.setUint16(28, c.speedScalePct, true);
  encodeFixedStr(u8, 30, 24, c.trainerName);
  encodeFixedStr(u8, 54, 20, c.ctrlName);
  encodeFixedStr(u8, 76, 24, c.hrName || '');
  encodeFixedStr(u8, 100, 24, c.ep0Name || '');
  dv.setUint8(124, (c.hrOutFlags || 0) & 0x0f);
  encodeFixedStr(u8, 125, 19, c.hrAdvName || 'XXPRO-HR');
  dv.setUint8(144, (c.tacxFlags || 0) & 0x03);
  dv.setUint8(145, Math.min(2, c.tacxModel || 0));
  encodeFixedStr(u8, 146, 20, c.tacxName || 'Tacx Neo 2T 04014');
  const prio = sanitizeCtrlPrio(c.ctrlPrio);
  dv.setUint8(166, prio[0]);
  dv.setUint8(167, prio[1]);
  dv.setUint8(168, prio[2]);
  return u8;
}

function createSerialQueue() {
  let tail = Promise.resolve();
  return function enqueue(fn) {
    const run = tail.then(fn, fn);
    tail = run.catch(() => {});
    return run;
  };
}

function formatRssiText(rssi) {
  if (rssi <= -120 || rssi > 0) return { text: '—', cls: '' };
  if (rssi >= -65) return { text: `${rssi} dBm (极好)`, cls: 'rssi-good' };
  if (rssi >= -80) return { text: `${rssi} dBm (良好)`, cls: 'rssi-mid' };
  return { text: `${rssi} dBm (偏弱)`, cls: 'rssi-bad' };
}

function formatCsvRow(l) {
  return `"${l.iso}","${l.tag}","${String(l.text).replace(/"/g, '""')}"`;
}

function parseWorkoutPlan(text) {
  const steps = [];
  for (const part of String(text || '').split(/[,;\n]+/)) {
    const tokens = part.trim().split(/[\s×x*]+/).filter(Boolean);
    if (tokens.length < 2) continue;
    const watts = Math.max(0, Math.min(2000, Math.round(parseFloat(tokens[0]))));
    const sec = Math.max(5, Math.min(3600, Math.round(parseFloat(tokens[1]))));
    if (Number.isFinite(watts) && Number.isFinite(sec)) steps.push({ watts, sec });
  }
  return steps;
}

function calcWorkoutMetrics(steps, ftp) {
  const f = Math.max(60, Number(ftp) || 220);
  if (!Array.isArray(steps) || !steps.length) {
    return { totalSec: 0, avgW: 0, np: 0, ifactor: 0, tss: 0, workKj: 0 };
  }
  let totalSec = 0, sumW = 0, sumW4 = 0;
  for (const s of steps) {
    const sec = Math.max(0, Number(s.sec) || 0);
    const w = Math.max(0, Number(s.watts) || 0);
    totalSec += sec;
    sumW += w * sec;
    sumW4 += Math.pow(w, 4) * sec;
  }
  if (!totalSec) return { totalSec: 0, avgW: 0, np: 0, ifactor: 0, tss: 0, workKj: 0 };
  const avgW = Math.round(sumW / totalSec);
  const np = Math.round(Math.pow(sumW4 / totalSec, 0.25));
  const ifactor = np / f;
  const tss = Math.round((totalSec * np * ifactor) / (f * 36));
  const workKj = sumW / 1000;
  return { totalSec, avgW, np, ifactor: Number(ifactor.toFixed(2)), tss, workKj: Number(workKj.toFixed(1)) };
}

function getPowerZone(watts, ftp) {
  const f = Math.max(60, Number(ftp) || 220);
  const w = Math.max(0, Number(watts) || 0);
  const pct = Math.round((w * 100) / f);
  if (pct < 55) return { zone: 1, name: 'Z1 恢复', pct, color: '#8ea5be' };
  if (pct <= 75) return { zone: 2, name: 'Z2 有氧', pct, color: '#38a8ff' };
  if (pct <= 90) return { zone: 3, name: 'Z3 节奏', pct, color: '#38f2b7' };
  if (pct <= 105) return { zone: 4, name: 'Z4 阈值', pct, color: '#ffd166' };
  if (pct <= 120) return { zone: 5, name: 'Z5 VO2', pct, color: '#ff9642' };
  if (pct <= 150) return { zone: 6, name: 'Z6 无氧', pct, color: '#ff5b6e' };
  return { zone: 7, name: 'Z7 冲刺', pct, color: '#b884ff' };
}

function parseZwoXml(xmlText, ftp) {
  const f = Math.max(60, Number(ftp) || 220);
  const src = String(xmlText || '');
  const nameM = /<name>([^<]+)<\/name>/i.exec(src);
  const steps = [];
  const getAttr = (attrs, key) => {
    const m = new RegExp(`\\b${key}\\s*=\\s*"([^"]+)"`, 'i').exec(attrs);
    return m ? parseFloat(m[1]) : NaN;
  };
  const addStep = (powerRel, sec) => {
    const d = Math.max(5, Math.min(3600, Math.round(sec || 0)));
    const w = Math.max(0, Math.min(2000, Math.round((Number.isFinite(powerRel) ? powerRel : 0.5) * f)));
    if (d >= 5) steps.push({ watts: w, sec: d });
  };
  const tagRe = /<(Warmup|SteadyState|IntervalsT|Cooldown|FreeRide)\b([^>]*?)\/?\s*>/gi;
  let m;
  while ((m = tagRe.exec(src)) !== null) {
    const tag = m[1].toLowerCase();
    const attrs = m[2];
    if (tag === 'steadystate') {
      addStep(getAttr(attrs, 'Power'), getAttr(attrs, 'Duration'));
    } else if (tag === 'warmup' || tag === 'cooldown') {
      const dur = getAttr(attrs, 'Duration');
      const lo = getAttr(attrs, 'PowerLow');
      const hi = getAttr(attrs, 'PowerHigh');
      if (Number.isFinite(dur) && dur >= 15 && Number.isFinite(lo) && Number.isFinite(hi) && Math.abs(hi - lo) >= 0.05) {
        const chunks = 3;
        const chunkDur = Math.round(dur / chunks);
        for (let i = 0; i < chunks; i++) {
          const p = lo + ((hi - lo) * i) / (chunks - 1);
          addStep(p, chunkDur);
        }
      } else {
        addStep(Number.isFinite(lo) ? lo : hi, dur);
      }
    } else if (tag === 'intervalst') {
      const rep = Math.max(1, Math.min(50, Math.round(getAttr(attrs, 'Repeat') || 1)));
      const onDur = getAttr(attrs, 'OnDuration');
      const offDur = getAttr(attrs, 'OffDuration');
      const onP = getAttr(attrs, 'OnPower');
      const offP = getAttr(attrs, 'OffPower');
      for (let i = 0; i < rep; i++) {
        if (Number.isFinite(onDur)) addStep(onP, onDur);
        if (Number.isFinite(offDur)) addStep(offP, offDur);
      }
    } else if (tag === 'freeride') {
      addStep(0.55, getAttr(attrs, 'Duration'));
    }
  }
  return { name: nameM ? nameM[1].trim() : 'ZWO 课表', steps };
}

function wildcardMatch(pattern, text) {
  const pat = String(pattern || '').trim().toLowerCase();
  if (!pat) return true;
  const txt = String(text || '').toLowerCase();
  let p = 0, t = 0, star = -1, match = 0;
  while (t < txt.length) {
    if (pat[p] === '*') { star = p++; match = t; }
    else if (pat[p] === '?' || pat[p] === txt[t]) { p++; t++; }
    else if (star !== -1) { p = star + 1; t = ++match; }
    else return false;
  }
  while (pat[p] === '*') p++;
  return p === pat.length;
}

function parseScanLine(text) {
  const m = /^SCAN\s+(-?\d+)\s+(\d+)\s+(.+)$/.exec(String(text || '').trim());
  if (!m) return null;
  const svcMask = Number(m[2]);
  return { rssi: Number(m[1]), hasFtms: (svcMask & 1) !== 0, hasHrs: (svcMask & 2) !== 0, name: m[3].trim() };
}

function buildAcceptanceMarkdown(qaItems, qaRecords, state, cfgObj) {
  const lines = [
    '# XX PRO 实机验收报告',
    `- 导出时间: ${new Date().toISOString()}`,
    `- 芯片/版本: ${state ? `${CHIP_NAMES[state.chip] || 'ESP32'} v3.${state.fwMinor}` : '未连接'}`,
    `- 目标真机: \`${cfgObj.trainerName}\` | 可控端: \`${cfgObj.ctrlName}\``,
    `- 安全策略: 上限 ${cfgObj.powerMax}W / ±${(cfgObj.gradeLimit / 100).toFixed(2)}% (${cfgObj.limitAction ? 'Clamp' : 'Reject'})`,
    '',
    '| 编号 | 验收项 | 结论 | 备注 | 现场快照 |',
    '|---|---|---|---|---|'
  ];
  const labels = { pass: '✅ 通过', fail: '❌ 异常', skip: '⏭ 跳过' };
  for (const item of qaItems) {
    const r = qaRecords[item.id] || {};
    const status = labels[r.status] || '⬜ 未测';
    const note = (r.note || '').replace(/\|/g, '\\|');
    const snap = (r.snap || '—').replace(/\|/g, '\\|');
    lines.push(`| ${item.id} | ${item.title} | ${status} | ${note} | ${snap} |`);
  }
  return lines.join('\n');
}

// Ride Session Analytics (duration, avg/max power, 30s Normalized Power, kJ, cadence, distance, 1Hz CSV rows)
function createSessionTracker() {
  let active = false;
  let elapsedS = 0;
  let samples = 0;
  let sumW = 0, maxW = 0, workJ = 0;
  let sumCad = 0, cadSamples = 0, maxCad = 0;
  let maxSpdMs = 0, sumHr = 0, hrSamples = 0, maxHr = 0;
  let distKm = 0;
  let lastTickMs = 0;
  const win30 = [];
  let winAccS = 0;
  let npSum4 = 0, npCount = 0;
  const rows = [];
  const tcxPts = [];

  function reset() {
    elapsedS = 0; samples = 0;
    sumW = 0; maxW = 0; workJ = 0;
    sumCad = 0; cadSamples = 0; maxCad = 0;
    maxSpdMs = 0; sumHr = 0; hrSamples = 0; maxHr = 0;
    distKm = 0; lastTickMs = 0;
    win30.length = 0; winAccS = 0; npSum4 = 0; npCount = 0;
    rows.length = 0;
    tcxPts.length = 0;
  }

  function push(st, nowMs) {
    if (!active) return;
    if (!lastTickMs) { lastTickMs = nowMs; return; }
    const dtS = Math.max(0, Math.min(5, (nowMs - lastTickMs) / 1000));
    lastTickMs = nowMs;
    if (dtS <= 0) return;

    const w = Math.max(0, st.outWatts || 0);
    const cad = (st.outRpm2 || 0) / 2;
    const spdKmh = (st.outSpeed100 || 0) / 100;
    const spdMs = spdKmh / 3.6;
    const hr = st.outHr || 0;

    elapsedS += dtS;
    samples++;
    sumW += w * dtS;
    if (w > maxW) maxW = w;
    workJ += w * dtS;
    if (spdMs > maxSpdMs) maxSpdMs = spdMs;
    if (hr > 0) {
      sumHr += hr * dtS;
      hrSamples += dtS;
      if (hr > maxHr) maxHr = hr;
    }
    if (cad > 0) {
      sumCad += cad * dtS;
      cadSamples += dtS;
      if (cad > maxCad) maxCad = cad;
    }
    distKm += spdKmh * (dtS / 3600);

    winAccS += dtS;
    while (winAccS >= 1.0) {
      winAccS -= 1.0;
      win30.push(w);
      if (win30.length > 30) win30.shift();
      if (win30.length === 30) {
        let s = 0;
        for (let i = 0; i < 30; i++) s += win30[i];
        npSum4 += Math.pow(s / 30, 4);
        npCount++;
      }
      if (rows.length < 14400) {
        rows.push([
          Math.floor(elapsedS),
          st.rawWatts || 0,
          w,
          ((st.rawRpm2 || 0) / 2).toFixed(1),
          cad.toFixed(1),
          ((st.rawSpeed100 || 0) / 100).toFixed(2),
          spdKmh.toFixed(2),
          hr,
          st.activeMode || 0,
          st.activeErgW || 0,
          ((st.activeGrade100 || 0) / 100).toFixed(2),
          st.trainerRssi !== undefined ? st.trainerRssi : -127
        ].join(','));
        tcxPts.push({
          tsIso: new Date(nowMs).toISOString(),
          distM: distKm * 1000,
          watts: Math.round(w),
          cad: Math.round(cad),
          speedMs: spdMs,
          hr
        });
      }
    }
  }

  function snapshot() {
    const avgW = elapsedS > 0 ? Math.round(sumW / elapsedS) : 0;
    const avgCad = cadSamples > 0 ? Math.round(sumCad / cadSamples) : 0;
    const np = npCount > 0 ? Math.round(Math.pow(npSum4 / npCount, 0.25)) : null;
    return {
      active,
      elapsedS: Math.floor(elapsedS),
      avgW, maxW, np,
      workKj: workJ / 1000,
      avgCad, maxCad: Math.round(maxCad),
      distKm,
      sampleRows: rows.length
    };
  }

  function toCsv() {
    return '\ufefftime_s,raw_w,out_w,raw_cad,out_cad,raw_spd,out_spd,hr_bpm,mode,target_w,grade_pct,rssi\n' + rows.join('\n');
  }

  function toTcx(notes) {
    const startIso = tcxPts.length ? tcxPts[0].tsIso : new Date().toISOString();
    const kcal = Math.round(workJ / 1000); // ~1 kJ mechanical ≈ 1 kcal metabolic
    const avgHr = hrSamples > 0 ? Math.round(sumHr / hrSamples) : 0;
    const safeNotes = String(notes || 'XX PRO Indoor Ride').replace(/[<>&]/g, '');
    const ptsXml = tcxPts.map((p) => {
      const hrXml = p.hr > 0 ? `<HeartRateBpm><Value>${p.hr}</Value></HeartRateBpm>` : '';
      return `          <Trackpoint><Time>${p.tsIso}</Time><DistanceMeters>${p.distM.toFixed(1)}</DistanceMeters>${hrXml}<Cadence>${p.cad}</Cadence><Extensions><TPX xmlns="http://www.garmin.com/xmlschemas/ActivityExtension/v2"><Speed>${p.speedMs.toFixed(2)}</Speed><Watts>${p.watts}</Watts></TPX></Extensions></Trackpoint>`;
    }).join('\n');
    const hrLap = avgHr > 0
      ? `        <AverageHeartRateBpm><Value>${avgHr}</Value></AverageHeartRateBpm>\n        <MaximumHeartRateBpm><Value>${Math.round(maxHr)}</Value></MaximumHeartRateBpm>\n`
      : '';
    return `<?xml version="1.0" encoding="UTF-8"?>
<TrainingCenterDatabase xmlns="http://www.garmin.com/xmlschemas/TrainingCenterDatabase/v2" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">
  <Activities>
    <Activity Sport="Biking">
      <Id>${startIso}</Id>
      <Notes>${safeNotes}</Notes>
      <Lap StartTime="${startIso}">
        <TotalTimeSeconds>${elapsedS.toFixed(1)}</TotalTimeSeconds>
        <DistanceMeters>${(distKm * 1000).toFixed(1)}</DistanceMeters>
        <MaximumSpeed>${maxSpdMs.toFixed(2)}</MaximumSpeed>
        <Calories>${kcal}</Calories>
${hrLap}        <Intensity>Active</Intensity>
        <TriggerMethod>Manual</TriggerMethod>
        <Track>
${ptsXml}
        </Track>
      </Lap>
    </Activity>
  </Activities>
</TrainingCenterDatabase>`;
  }

  return {
    setActive(v) { active = !!v; if (!active) lastTickMs = 0; },
    isActive() { return active; },
    reset, push, snapshot, toCsv, toTcx
  };
}

// ---------- Onboard Flash Log (B1 Binary Ring Format) ----------
function crc32(u8) {
  let c = 0xFFFFFFFF;
  for (let i = 0; i < u8.length; i++) {
    c ^= u8[i];
    for (let b = 0; b < 8; b++) {
      c = (c >>> 1) ^ ((c & 1) ? 0xEDB88320 : 0);
    }
  }
  return (c ^ 0xFFFFFFFF) >>> 0;
}

function decodeFlashLogInfo(dv) {
  if (!dv || dv.byteLength < 15) return null;
  return {
    ok: dv.getUint8(2) === 0,
    usedSectors: dv.getUint16(3, true),
    totalSectors: dv.getUint16(5, true),
    usedBytes: dv.getUint32(7, true),
    bootId: dv.getUint32(11, true)
  };
}

function decodeFlashLogRecords(u8) {
  const bytes = u8 instanceof Uint8Array ? u8 : new Uint8Array(u8);
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const dec = new TextDecoder();
  const modeNames = ['-', 'ERG', 'SIM', 'RES'];
  const chipNames = ['UNK', 'ESP32-S3', 'ESP32-C3'];
  const events = [];
  const samples = [];
  let anchor = null;
  let boot = null;
  let badRecords = 0;
  let pos = 0;

  function wallIso(upS) {
    if (!anchor) return '';
    const ms = anchor.unixMs + (upS - anchor.upS) * 1000;
    return new Date(ms).toISOString();
  }

  while (pos + 2 <= bytes.length) {
    const rtype = bytes[pos];
    const plen = bytes[pos + 1];
    pos += 2;
    if (pos + plen > bytes.length) {
      badRecords++;
      break;
    }
    const base = pos;
    pos += plen;

    if (rtype === 0x04 && plen >= 8) {
      const upS = dv.getUint32(base, true);
      const rst = dv.getUint8(base + 4);
      const fwMaj = dv.getUint8(base + 5);
      const fwMin = dv.getUint8(base + 6);
      const chip = dv.getUint8(base + 7);
      boot = { uptimeS: upS, resetReason: rst, fw: `v${fwMaj}.${fwMin}`, chip: chipNames[chip] || String(chip) };
      events.push({ uptimeS: upS, iso: wallIso(upS), kind: 'BOOT', text: `rst=${rst} fw=v${fwMaj}.${fwMin} chip=${boot.chip}` });
    } else if (rtype === 0x03 && plen >= 12) {
      const upS = dv.getUint32(base, true);
      const lo = dv.getUint32(base + 4, true);
      const hi = dv.getUint32(base + 8, true);
      const unixMs = hi * 4294967296 + lo;
      anchor = { upS, unixMs };
      events.push({ uptimeS: upS, iso: wallIso(upS), kind: 'TIME', text: `sync unix_ms=${unixMs}` });
    } else if (rtype === 0x02 && plen > 4) {
      const upS = dv.getUint32(base, true);
      const text = dec.decode(bytes.subarray(base + 4, base + plen));
      events.push({ uptimeS: upS, iso: wallIso(upS), kind: 'EVENT', text });
    } else if (rtype === 0x01 && plen >= 18) {
      const upS = dv.getUint32(base, true);
      const speed100 = dv.getUint16(base + 4, true);
      const rpm2 = dv.getUint16(base + 6, true);
      const rawW = dv.getInt16(base + 8, true);
      const outW = dv.getInt16(base + 10, true);
      const tgtW = dv.getUint16(base + 12, true);
      const grade100 = dv.getInt16(base + 14, true);
      const hr = dv.getUint8(base + 16);
      const flags = dv.getUint8(base + 17);
      const modeCode = (flags >> 3) & 0x07;
      samples.push({
        uptimeS: upS,
        iso: wallIso(upS),
        live: flags & 0x01,
        ep0Sub: (flags >> 1) & 0x01,
        ep1Sub: (flags >> 2) & 0x01,
        mode: modeNames[modeCode] || String(modeCode),
        stale: (flags >> 6) & 0x01,
        webManual: (flags >> 7) & 0x01,
        rawW,
        outW,
        rpm: Number((rpm2 * 0.5).toFixed(1)),
        speedKmh: Number((speed100 * 0.01).toFixed(2)),
        hrBpm: hr,
        targetW: tgtW,
        gradePct: Number((grade100 * 0.01).toFixed(2))
      });
    } else {
      badRecords++;
    }
  }

  const avgW = samples.length ? Number((samples.reduce((a, s) => a + s.outW, 0) / samples.length).toFixed(1)) : 0;
  const maxW = samples.reduce((m, s) => (s.outW > m ? s.outW : m), 0);
  return { boot, events, samples, badRecords, avgW, maxW };
}

function flashRecordsToCsv(decoded) {
  const lines = ['uptime_s,iso,raw_w,out_w,rpm,speed_kmh,hr_bpm,mode,target_w,grade_pct,live,ep0_sub,ep1_sub,stale,web_manual'];
  for (const s of (decoded && decoded.samples) || []) {
    lines.push([
      s.uptimeS, s.iso, s.rawW, s.outW, s.rpm, s.speedKmh, s.hrBpm,
      s.mode, s.targetW, s.gradePct, s.live, s.ep0Sub, s.ep1Sub, s.stale, s.webManual
    ].join(','));
  }
  return lines.join('\n') + '\n';
}

function flashRecordsToText(decoded) {
  const lines = [];
  for (const ev of (decoded && decoded.events) || []) {
    const ts = ev.iso || `+${ev.uptimeS}s`;
    lines.push(`[${ts}] [${ev.uptimeS}s] ${ev.kind}: ${ev.text}`);
  }
  return lines.join('\n') + '\n';
}

if (typeof module !== 'undefined' && module.exports) {
  module.exports = {
    STATE_MIN_LEN, STATE_LEN, CFG_LEN,
    SYS_FLAG_AUTO_RECONNECT, SYS_FLAG_MERGE_DUPS, SYS_FLAG_PERSIST_SIM,
    SYS_FLAG_EXPOSE_HRS, SYS_FLAG_EP0_DISABLE, SYS_FLAG_EP1_DISABLE, SYS_FLAG_DEBUG_LOG,
    HR_OUT_BLE_ADV, HR_OUT_FTMS_EP0, HR_OUT_FTMS_EP1, HR_OUT_PAUSE_WHEN_ZERO,
    TACX_FLAG_ENABLE, TACX_FLAG_EMBED_HR, TACX_MODELS,
    EP_ADMIN, EP_ZHIQI, EP_FTMS, EP_TACX, EP_HR, DEFAULT_CTRL_PRIO,
    sanitizeCtrlPrio, resolveCtrlOwner,
    decodeState, decodeConfig, encodeConfig, defaultConfig,
    createSerialQueue, formatRssiText, formatCsvRow,
    parseWorkoutPlan, calcWorkoutMetrics, getPowerZone, parseZwoXml,
    parseScanLine, wildcardMatch, buildAcceptanceMarkdown, createSessionTracker,
    crc32, decodeFlashLogInfo, decodeFlashLogRecords, flashRecordsToCsv, flashRecordsToText
  };
}

// ---------- Browser Application ----------
if (typeof document !== 'undefined') {
  const $ = (id) => document.getElementById(id);

  let bleDev = null;
  let userDisconnect = false;
  let reconnTimer = null;
  let reconnTries = 0;
  let wakeLock = null;
  let chars = {};
  const enqueueGatt = createSerialQueue();
  const session = createSessionTracker();
  let demoMode = false;
  let demoTimer = null;
  let hbTimer = null;
  let rampTimer = null;
  let rampTickTimer = null;
  let wkTimer = null;
  let logPaused = false;
  let prevWebManual = false;
  let flashDump = null;
  let flashDecoded = null;
  let flashInfo = null;

  let cfg = defaultConfig();
  let lastState = null;
  const logs = [];
  const MAX_LOGS = 2000;
  const scannedDevices = [];
  let hrRecentNames = [];
  let audioCtx = null;
  let ftpWatts = Math.max(60, Math.min(600, Number(localStorage.getItem('xxpro_ftp_v1') || 220) || 220));
  if ($('inFtpW')) $('inFtpW').value = String(ftpWatts);

  const UI_PREFS_KEY = 'xxpro_ui_prefs_v1';
  const clampSimHr = (v) => Math.max(50, Math.min(220, Math.round(Number(v) || 140)));
  function loadUiPrefs() {
    const def = { simHrVal: 140, scanFtmsOnly: true, scanHrsOnly: true, wkBeep: true, workoutPlan: '' };
    try {
      const raw = JSON.parse(localStorage.getItem(UI_PREFS_KEY) || '{}');
      return {
        simHrVal: clampSimHr(raw.simHrVal !== undefined ? raw.simHrVal : def.simHrVal),
        scanFtmsOnly: raw.scanFtmsOnly !== undefined ? !!raw.scanFtmsOnly : def.scanFtmsOnly,
        scanHrsOnly: raw.scanHrsOnly !== undefined ? !!raw.scanHrsOnly : def.scanHrsOnly,
        wkBeep: raw.wkBeep !== undefined ? !!raw.wkBeep : def.wkBeep,
        workoutPlan: typeof raw.workoutPlan === 'string' ? raw.workoutPlan : def.workoutPlan
      };
    } catch {
      return def;
    }
  }
  function saveUiPrefs(patch) {
    try {
      const next = { ...loadUiPrefs(), ...patch };
      next.simHrVal = clampSimHr(next.simHrVal);
      localStorage.setItem(UI_PREFS_KEY, JSON.stringify(next));
    } catch {}
  }
  const initPrefs = loadUiPrefs();
  if ($('chkScanFtmsOnly')) $('chkScanFtmsOnly').checked = initPrefs.scanFtmsOnly;
  if ($('chkScanHrsOnly')) $('chkScanHrsOnly').checked = initPrefs.scanHrsOnly;
  if ($('chkWkBeep')) $('chkWkBeep').checked = initPrefs.wkBeep;
  if ($('inWorkoutPlan') && initPrefs.workoutPlan) $('inWorkoutPlan').value = initPrefs.workoutPlan;

  function renderWorkoutBars(activeIdx) {
    const box = $('wkChart');
    const metaEl = $('wkMeta');
    if (!box) return;
    const steps = parseWorkoutPlan($('inWorkoutPlan').value);
    box.innerHTML = '';
    if (!steps.length) {
      if (metaEl) metaEl.textContent = '';
      return;
    }
    const maxW = Math.max(ftpWatts * 1.3, ...steps.map((s) => s.watts), 100);
    const totalSec = steps.reduce((a, s) => a + s.sec, 0) || 1;
    steps.forEach((s, i) => {
      const bar = document.createElement('div');
      const z = getPowerZone(s.watts, ftpWatts);
      bar.className = 'wk-bar' + (i === activeIdx ? ' active' : '');
      bar.style.flex = `${Math.max(1, s.sec)} 1 0`;
      bar.style.height = `${Math.max(14, Math.round((s.watts / maxW) * 100))}%`;
      bar.style.background = z.color;
      bar.title = `第 ${i + 1} 段: ${s.watts}W (${z.name}) × ${s.sec}s (${Math.round((s.sec * 100) / totalSec)}%)`;
      box.appendChild(bar);
    });
    if (metaEl) {
      const wm = calcWorkoutMetrics(steps, ftpWatts);
      metaEl.textContent = `共 ${steps.length} 段 · 时长 ${formatMmSs(wm.totalSec)} · 均功 ${wm.avgW}W · 预估 NP ${wm.np}W · IF ${wm.ifactor.toFixed(2)} · TSS ${wm.tss} · ${wm.workKj.toFixed(1)} kJ`;
    }
  }

  async function toggleWakeLock() {
    const btn = $('btnWakeLock');
    if (wakeLock) {
      try { await wakeLock.release(); } catch {}
      wakeLock = null;
      if (btn) { btn.textContent = '防息屏: 关'; btn.className = 'btn sm'; }
      toast('已关闭屏幕常亮');
      return;
    }
    if (!navigator.wakeLock || !navigator.wakeLock.request) {
      toast('当前浏览器不支持 Screen Wake Lock API');
      return;
    }
    try {
      wakeLock = await navigator.wakeLock.request('screen');
      wakeLock.addEventListener('release', () => {
        wakeLock = null;
        if (btn) { btn.textContent = '防息屏: 关'; btn.className = 'btn sm'; }
      });
      if (btn) { btn.textContent = '防息屏: 开'; btn.className = 'btn sm primary'; }
      toast('已开启防息屏常亮');
    } catch (e) {
      toast('防息屏请求被拒绝: ' + e.message);
    }
  }

  const QA_ITEMS = [
    { id: 'QA-01', title: '控制台连接 XXPRO-CFG 与历史日志回放' },
    { id: 'QA-02', title: '上游真机 Think XX01-1004014 自动发现并在线' },
    { id: 'QA-03', title: '智骑 App 连接 EP0 并正常显示功率/踏频/速度' },
    { id: 'QA-04', title: 'MyWhoosh 连接 EP1 并完成 ERG 阶梯调阻' },
    { id: 'QA-05', title: '同机双开（智骑 + MyWhoosh）数据同步一致' },
    { id: 'QA-06', title: 'SIM 坡度测试与超限 Clamp 钳位策略生效' },
    { id: 'QA-07', title: '对 App 模拟/缩放及断电重启恢复直通防呆' },
    { id: 'QA-08', title: '网页手动直控 + 一键卸阻 + 断连 6 秒看门狗' },
    { id: 'QA-09', title: '板载 BOOT 物理按键（短按锁阻 / 双击卸阻 / 长按恢复）' },
    { id: 'QA-10', title: '脱离电脑独立供电长骑（≥ 15 分钟无掉线、堆内存稳定）' }
  ];

  function loadQaRecords() {
    try { return JSON.parse(localStorage.getItem('xxpro_qa_v1') || '{}'); }
    catch { return {}; }
  }
  function saveQaRecords(obj) {
    try { localStorage.setItem('xxpro_qa_v1', JSON.stringify(obj)); } catch {}
  }

  function playBeep(freq, durMs) {
    if (!$('chkWkBeep') || !$('chkWkBeep').checked) return;
    try {
      const AC = window.AudioContext || window.webkitAudioContext;
      if (!AC) return;
      if (!audioCtx) audioCtx = new AC();
      const osc = audioCtx.createOscillator();
      const gain = audioCtx.createGain();
      osc.type = 'sine';
      osc.frequency.value = freq;
      gain.gain.value = 0.08;
      osc.connect(gain);
      gain.connect(audioCtx.destination);
      osc.start();
      osc.stop(audioCtx.currentTime + durMs / 1000);
    } catch {}
  }

  function renderScanList() {
    const box = $('scanList');
    if (!box) return;
    box.innerHTML = '';
    const pat = ($('inScanFilter') && $('inScanFilter').value) || '';
    const ftmsOnly = $('chkScanFtmsOnly') ? $('chkScanFtmsOnly').checked : false;
    const list = scannedDevices.filter((dev) => {
      if (ftmsOnly && !dev.hasFtms) return false;
      if (!wildcardMatch(pat, dev.name)) return false;
      return true;
    });
    for (const dev of list) {
      const row = document.createElement('div');
      row.className = 'scan-item';
      const left = document.createElement('div');
      const strong = document.createElement('strong');
      strong.textContent = dev.name;
      left.appendChild(strong);
      if (dev.hasFtms) {
        const pill = document.createElement('span');
        pill.className = 'pill-ftms';
        pill.textContent = 'FTMS';
        left.appendChild(pill);
      }
      const sm = document.createElement('small');
      sm.textContent = `${dev.rssi} dBm`;
      left.appendChild(sm);
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'btn sm primary';
      btn.textContent = '设为目标';
      btn.addEventListener('click', () => {
        $('inTrainerName').value = dev.name;
        cfg.trainerName = dev.name;
        writeConfig();
      });
      row.appendChild(left);
      row.appendChild(btn);
      box.appendChild(row);
    }
    renderHrScanList();
  }

  function renderHrScanList() {
    const box = $('hrScanList');
    if (!box) return;
    box.innerHTML = '';
    const pat = ($('inHrScanFilter') && $('inHrScanFilter').value) || '';
    const hrsOnly = $('chkScanHrsOnly') ? $('chkScanHrsOnly').checked : true;
    const list = scannedDevices
      .filter((dev) => (!hrsOnly || dev.hasHrs) && wildcardMatch(pat, dev.name))
      .sort((a, b) => (b.hasHrs - a.hasHrs) || (b.rssi - a.rssi));
    for (const dev of list) {
      const row = document.createElement('div');
      row.className = 'scan-item';
      const left = document.createElement('div');
      const strong = document.createElement('strong');
      strong.textContent = dev.name;
      left.appendChild(strong);
      if (dev.hasHrs) {
        const pill = document.createElement('span');
        pill.className = 'pill-hrs';
        pill.textContent = 'HRS';
        left.appendChild(pill);
      }
      const sm = document.createElement('small');
      sm.textContent = `${dev.rssi} dBm`;
      left.appendChild(sm);
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'btn sm primary';
      btn.textContent = '选为心率带';
      btn.addEventListener('click', () => {
        $('inHrName').value = dev.name;
        cfg.hrName = dev.name;
        $('chkExposeHrs').checked = true;
        $('chkSimHrEnable').checked = false;
        cfg.synthHrBpm = 0;
        updateHrUiState();
        writeConfig();
      });
      row.appendChild(left);
      row.appendChild(btn);
      box.appendChild(row);
    }
  }

  function updateEpSlotWarn() {
    const el = $('epSlotWarn');
    if (!el) return;
    const n = ($('chkEp0Enable') && $('chkEp0Enable').checked ? 1 : 0)
            + ($('chkEp1Enable') && $('chkEp1Enable').checked ? 1 : 0)
            + ($('chkEp4Enable') && $('chkEp4Enable').checked ? 1 : 0)
            + ($('chkHrAdvEnable') && $('chkHrAdvEnable').checked ? 1 : 0);
    if (n >= 4) {
      el.textContent = '提示：EP1–EP4 全部同时启用时，ESP32-C3 受 10 个 BLE 活动槽位限制，可能在扫描/连接瞬间出现 rc=519，建议按需关闭暂不使用的端点。';
      el.style.display = 'block';
    } else {
      el.textContent = '';
      el.style.display = 'none';
    }
  }

  function updateHrUiState() {
    const hrsOn = $('chkExposeHrs') ? $('chkExposeHrs').checked : false;
    const simOn = $('chkSimHrEnable') ? $('chkSimHrEnable').checked : false;
    const hrSrcOn = hrsOn || simOn;
    const body = $('hrPanelBody');
    if (body) {
      body.style.display = 'block';
      body.style.opacity = hrsOn ? '1' : '0.68';
    }
    if (!hrSrcOn) {
      if ($('chkHrAdvEnable')) $('chkHrAdvEnable').checked = false;
      if ($('chkHrFtmsEp0')) $('chkHrFtmsEp0').checked = false;
      if ($('chkHrFtmsEp1')) $('chkHrFtmsEp1').checked = false;
      if ($('chkHrTacx')) $('chkHrTacx').checked = false;
    }
    for (const id of ['chkHrAdvEnable', 'inHrAdvName', 'chkHrPauseZero', 'chkHrFtmsEp0', 'chkHrFtmsEp1', 'chkHrTacx']) {
      if ($(id)) $(id).disabled = !hrSrcOn;
    }
    if ($('hrChannelsGrid')) $('hrChannelsGrid').classList.toggle('is-disabled', !hrSrcOn);
    if ($('inSynthHr')) $('inSynthHr').disabled = !simOn;
    if ($('lblSynthHr')) {
      $('lblSynthHr').textContent = simOn ? `${$('inSynthHr').value} bpm` : '关闭';
    }
    updateEpSlotWarn();
  }

  function setChip(id, text, cls) {
    const el = $(id);
    if (!el) return;
    el.textContent = text;
    el.className = 'flow-chip' + (cls ? ' ' + cls : '');
  }

  function setBadge(id, text, cls) {
    const el = $(id);
    if (!el) return;
    el.textContent = text;
    el.className = 'badge' + (cls ? ' ' + cls : '');
  }

  function renderStatusPage(st) {
    if (!$('tab-status')) return;
    const ctrlLabels = { 0: '自动优先级', 1: '自动优先级', 2: 'EP0 控制台', 3: '全部只读锁定' };
    const simLabels = { 0: '真实直通', 1: '缩放/偏置', 2: '纯模拟发射' };
    const ep0Off = !!(cfg.sysFlags & SYS_FLAG_EP0_DISABLE);
    const ep1Off = !!(cfg.sysFlags & SYS_FLAG_EP1_DISABLE);
    const hrsOn = !!(cfg.sysFlags & SYS_FLAG_EXPOSE_HRS);
    const simHrOn = cfg.synthHrBpm >= 50;
    const ch1On = !!(cfg.hrOutFlags & HR_OUT_BLE_ADV);
    const ch2Ep0 = !!(cfg.hrOutFlags & HR_OUT_FTMS_EP0);
    const ch2Ep1 = !!(cfg.hrOutFlags & HR_OUT_FTMS_EP1);
    const ch2Tacx = !!(cfg.tacxFlags & TACX_FLAG_EMBED_HR);
    const pauseZero = !!(cfg.hrOutFlags & HR_OUT_PAUSE_WHEN_ZERO);
    const effHrBpm = simHrOn ? cfg.synthHrBpm : ((hrsOn && st && st.hrLive) ? st.rawHrBpm : 0);
    const hrSrcTxt = simHrOn ? `模拟 (${cfg.synthHrBpm} bpm)`
      : ((hrsOn && st && st.hrLive && st.rawHrBpm > 0) ? `心率源 (${st.rawHrBpm} bpm)`
        : (st && st.outHr > 0 ? `真机兜底 (${st.outHr} bpm)` : '无'));

    if ($('ovFw')) $('ovFw').textContent = st ? `${CHIP_NAMES[st.chip] || 'ESP32'} · v3.${st.fwMinor}` : '—';
    if ($('ovUptime')) $('ovUptime').textContent = st ? formatUptime(st.uptimeS) : '—';
    if ($('ovOwner')) $('ovOwner').textContent = st ? (OWNER_NAMES[st.ctrlOwner] || '无') : '无';
    if ($('ovGranted')) $('ovGranted').textContent = st && st.granted ? '是' : '否';
    if ($('ovHeap')) $('ovHeap').textContent = st ? `${(st.freeHeap / 1024).toFixed(1)}K / ${(st.minHeap / 1024).toFixed(1)}K` : '—';
    if ($('ovHrSrc')) $('ovHrSrc').textContent = hrSrcTxt;

    if (!st) {
      setBadge('ovStateBadge', '等待连接', '');
      return;
    }

    if (st.trainerLive) setBadge('ovStateBadge', st.stale ? '真机断流' : '运行正常', st.stale ? 'warn' : 'ok');
    else if (st.offlineSim) setBadge('ovStateBadge', '离线模拟', 'warn');
    else setBadge('ovStateBadge', '待机/搜索中', '');

    // Flow strip
    setChip('flowUpTrainer', st.trainerLive ? (st.stale ? '骑行台: 断流' : `骑行台: ${st.rawWatts}W`) : (st.offlineSim ? '骑行台: 离线模拟' : '骑行台: 离线'),
      st.trainerLive ? (st.stale ? 'warn' : 'ok') : (st.offlineSim ? 'warn' : 'off'));
    setChip('flowUpHr', simHrOn ? `心率源: 模拟 ${cfg.synthHrBpm}` : (!hrsOn ? '心率源: 未启用' : (st.hrLive ? `心率源: ${st.rawHrBpm}bpm` : (st.hrStale ? '心率源: 超时' : '心率源: 搜索'))),
      simHrOn ? 'warn' : (!hrsOn ? 'off' : (st.hrLive ? 'ok' : (st.hrStale ? 'bad' : 'warn'))));
    setChip('flowEngineMode', `${simLabels[cfg.simMode] || '直通'}${cfg.simMode === 1 ? ` ${ (cfg.powerScalePct / 100).toFixed(2) }x` : ''}`, cfg.simMode === 0 ? 'ok' : 'warn');
    const prio = sanitizeCtrlPrio(cfg.ctrlPrio);
    const activeOwner = st ? st.ctrlOwner : resolveCtrlOwner(cfg, st);
    const ctrlLabel = cfg.ctrlMode === 3 ? '全部锁定'
      : (cfg.ctrlMode === 2 ? 'EP0 手动'
        : (cfg.simMode === 2 && st && st.trainerLive ? 'EP0 模拟' : `优先级 ${prio.map((x) => `EP${x}`).join('>')}`));
    setChip('flowEngineCtrl', `控阻: ${ctrlLabel}`, (cfg.ctrlMode === 3 || cfg.ctrlMode === 2) ? 'bad' : 'ok');
    setChip('flowDnEp2', demoMode ? 'EP0: 演示' : (chars.cfg ? 'EP0: 已连' : 'EP0: 未连'), (demoMode || chars.cfg) ? 'ok' : 'off');
    setChip('flowDnEp0', ep0Off ? 'EP1: 停用' : (st.ep0Conn ? (st.ep0Sub ? 'EP1: 推送中' : 'EP1: 已连') : (st.ep0Adv ? 'EP1: 广播中' : 'EP1: 离线')),
      ep0Off ? 'off' : (st.ep0Sub ? 'ok' : (st.ep0Conn || st.ep0Adv ? 'warn' : 'off')));
    setChip('flowDnEp1', ep1Off ? 'EP2: 停用' : (st.ep1Conn ? (st.ep1Sub ? 'EP2: 推送中' : 'EP2: 已连') : (st.ep1Adv ? 'EP2: 广播中' : 'EP2: 离线')),
      ep1Off ? 'off' : (st.ep1Sub ? 'ok' : (st.ep1Conn || st.ep1Adv ? 'warn' : 'off')));
    const ep4On = !!(cfg.tacxFlags & TACX_FLAG_ENABLE);
    setChip('flowDnEp4', !ep4On ? 'EP3: 关闭' : ((st.ep4FecSub || st.ep4Sub) ? 'EP3: 推送中' : (st.ep4Conn ? 'EP3: 已连' : (st.ep4Adv ? 'EP3: 广播' : 'EP3: 待机'))),
      !ep4On ? 'off' : ((st.ep4FecSub || st.ep4Sub) ? 'ok' : (st.ep4Conn || st.ep4Adv ? 'warn' : 'off')));
    setChip('flowDnEp3', !ch1On ? 'EP4: 关闭' : (st.ep3Sub ? `EP4: ${effHrBpm || '静默'}` : (st.ep3Conn ? 'EP4: 已连' : (st.ep3Adv ? 'EP4: 广播' : 'EP4: 暂停'))),
      !ch1On ? 'off' : (st.ep3Sub && effHrBpm > 0 ? 'ok' : (st.ep3Conn || st.ep3Adv ? 'warn' : 'off')));
    const ch2Any = ch2Ep0 || ch2Ep1 || ch2Tacx;
    setChip('flowDnCh2', !ch2Any ? '通道②: 关闭' : (effHrBpm > 0 ? `通道②: ${effHrBpm}bpm` : '通道②: 静默'),
      !ch2Any ? 'off' : (effHrBpm > 0 ? 'ok' : 'warn'));

    // Upstream Trainer card
    const modeTxt = MODE_NAMES[st.activeMode] || `0x${st.activeMode.toString(16)}`;
    const caps = [];
    if (st.capErg) caps.push('ERG');
    if (st.capSim) caps.push('SIM');
    if (st.capRes) caps.push('RES');
    setBadge('upTrBadge', st.trainerLive ? (st.stale ? '断流' : '在线') : (st.joining ? '连接中' : '离线'), st.trainerLive ? (st.stale ? 'warn' : 'ok') : '');
    if ($('cardUpTrainer')) $('cardUpTrainer').className = 'status-ep-card' + (st.trainerLive ? ' live' : ' off');
    if ($('upTrRule')) $('upTrRule').textContent = cfg.trainerName || '—';
    if ($('upTrRssi')) $('upTrRssi').textContent = formatRssiText(st.trainerRssi).text;
    if ($('upTrPW')) $('upTrPW').textContent = `${st.rawWatts} W / ${(st.rawRpm2 / 2).toFixed(1)} rpm`;
    if ($('upTrSH')) $('upTrSH').textContent = `${(st.rawSpeed100 / 100).toFixed(1)} km/h / ${st.outHr > 0 ? st.outHr + ' bpm' : '—'}`;
    if ($('upTrRxLost')) $('upTrRxLost').textContent = `${st.rxFrames} / ${st.disconnects}`;
    if ($('upTrCaps')) $('upTrCaps').textContent = `${caps.length ? caps.join('/') : '—'} · ${st.trainerHi ? `${st.trainerLo}-${st.trainerHi}W` : '—'}`;
    if ($('upTrRtt')) $('upTrRtt').textContent = st.lastCtrlRttMs > 0 ? `${st.lastCtrlRttMs} ms` : '—';
    if ($('upTrTarget')) $('upTrTarget').textContent = st.activeMode === 5 ? `ERG ${st.activeErgW}W`
      : (st.activeMode === 17 ? `SIM ${(st.activeGrade100 / 100).toFixed(2)}%`
        : (st.activeMode === 4 ? `RES ${(st.activeResLevel / 10).toFixed(1)}` : modeTxt));

    // Upstream HR card
    setBadge('upHrBadge', simHrOn ? '模拟中' : (!hrsOn ? '未启用' : (st.hrLive ? '在线' : (st.hrStale ? '5s超时' : (st.hrJoining ? '连接中' : '搜索中')))),
      simHrOn ? 'warn' : (!hrsOn ? '' : (st.hrLive ? 'ok' : (st.hrStale ? 'danger' : 'warn'))));
    if ($('cardUpHr')) $('cardUpHr').className = 'status-ep-card' + ((hrsOn && st.hrLive) || simHrOn ? ' live' : ' off');
    if ($('upHrRule')) $('upHrRule').textContent = simHrOn ? '模拟覆盖中' : (cfg.hrName || '未设置');
    if ($('upHrRssi')) $('upHrRssi').textContent = formatRssiText(st.hrRssi).text;
    if ($('upHrBpm')) $('upHrBpm').textContent = st.rawHrBpm > 0 ? `${st.rawHrBpm} bpm` : '—';
    if ($('upHrEff')) $('upHrEff').textContent = effHrBpm > 0 ? `${effHrBpm} bpm` : '— (静默)';
    if ($('upHrSrc')) $('upHrSrc').textContent = hrSrcTxt;
    if ($('upHrStale')) $('upHrStale').textContent = st.hrStale ? '已触发 (>5s 无包)' : '正常';

    // Policy card
    setBadge('upPolBadge', simLabels[cfg.simMode] || '直通', cfg.simMode === 0 ? 'ok' : 'warn');
    if ($('upPolMode')) $('upPolMode').textContent = simLabels[cfg.simMode] || '真实直通';
    if ($('upPolScale')) $('upPolScale').textContent = `${(cfg.powerScalePct / 100).toFixed(2)}x / ${cfg.powerOffsetW >= 0 ? '+' : ''}${cfg.powerOffsetW}W`;
    if ($('upPolSmooth')) $('upPolSmooth').textContent = cfg.powerSmoothS > 0 ? `${cfg.powerSmoothS}s` : '关闭';
    if ($('upPolCtrl')) $('upPolCtrl').textContent = `${ctrlLabel} (${cfg.limitAction ? 'Clamp' : 'Reject'})`;
    if ($('upPolLimit')) $('upPolLimit').textContent = `${cfg.powerMax}W / ±${(cfg.gradeLimit / 100).toFixed(1)}%`;
    if ($('upPolQ')) $('upPolQ').textContent = `${st.queueLen} / ${st.merged} / ${st.errors}`;

    // Downstream EP0
    setBadge('dnEp0Badge', ep0Off ? '已停用' : (st.ep0Sub ? '订阅中' : (st.ep0Conn ? '已连接' : (st.ep0Adv ? '广播中' : '离线'))),
      ep0Off ? '' : (st.ep0Sub ? 'ok' : (st.ep0Conn || st.ep0Adv ? 'warn' : '')));
    if ($('cardDnEp0')) $('cardDnEp0').className = 'status-ep-card' + (ep0Off ? ' off' : (st.ep0Sub || st.ep0Conn ? ' live' : ''));
    if ($('dnEp0Name')) $('dnEp0Name').textContent = cfg.ep0Name || cfg.trainerName || 'XXPRO-VIEW';
    if ($('dnEp0State')) $('dnEp0State').textContent = `${st.ep0Adv ? '播' : '停'} / ${st.ep0Conn ? '连' : '断'} / ${st.ep0Sub ? '是' : '否'}`;
    if ($('dnEp0Rssi')) $('dnEp0Rssi').textContent = formatRssiText(st.ep0Rssi).text;
    if ($('dnEp0Tx')) $('dnEp0Tx').textContent = String(st.txEp0);
    if ($('dnEp0Ctrl')) $('dnEp0Ctrl').textContent = activeOwner === EP_ZHIQI ? '★ 当前控阻' : (cfg.ctrlMode === 3 ? '已锁定' : `顺位 #${prio.indexOf(EP_ZHIQI) + 1}`);
    if ($('dnEp0Hr')) $('dnEp0Hr').textContent = ch2Ep0 ? (effHrBpm > 0 ? `嵌入 ${effHrBpm} bpm` : '待机 (8B 无心率)') : '关闭 (8B)';

    // Downstream EP1
    setBadge('dnEp1Badge', ep1Off ? '已停用' : (st.ep1Sub ? '订阅中' : (st.ep1Conn ? '已连接' : (st.ep1Adv ? '广播中' : '离线'))),
      ep1Off ? '' : (st.ep1Sub ? 'ok' : (st.ep1Conn || st.ep1Adv ? 'warn' : '')));
    if ($('cardDnEp1')) $('cardDnEp1').className = 'status-ep-card' + (ep1Off ? ' off' : (st.ep1Sub || st.ep1Conn ? ' live' : ''));
    if ($('dnEp1Name')) $('dnEp1Name').textContent = cfg.ctrlName || 'XXPRO-CTRL';
    if ($('dnEp1State')) $('dnEp1State').textContent = `${st.ep1Adv ? '播' : '停'} / ${st.ep1Conn ? '连' : '断'} / ${st.ep1Sub ? '是' : '否'}`;
    if ($('dnEp1Rssi')) $('dnEp1Rssi').textContent = formatRssiText(st.ep1Rssi).text;
    if ($('dnEp1Tx')) $('dnEp1Tx').textContent = String(st.txEp1);
    if ($('dnEp1Ctrl')) $('dnEp1Ctrl').textContent = activeOwner === EP_FTMS ? '★ 当前控阻' : (cfg.ctrlMode === 3 ? '已锁定' : `顺位 #${prio.indexOf(EP_FTMS) + 1}`);
    if ($('dnEp1Hr')) $('dnEp1Hr').textContent = ch2Ep1 ? (effHrBpm > 0 ? `嵌入 ${effHrBpm} bpm` : '待机 (8B 无心率)') : '关闭 (8B)';

    // Downstream EP2
    setBadge('dnEp2Badge', demoMode ? '离线演示' : (chars.cfg ? '已连接' : '常驻待机'), demoMode ? 'warn' : 'ok');
    if ($('cardDnEp2')) $('cardDnEp2').className = 'status-ep-card live';
    if ($('dnEp2Conn')) $('dnEp2Conn').textContent = demoMode ? '演示模式' : (chars.cfg ? '已连接' : '未连接');
    if ($('dnEp2Err')) $('dnEp2Err').textContent = `${st.drops} / ${st.btnEvents}`;

    // Downstream EP3 (standalone HR)
    setBadge('dnEp3Badge', !ch1On ? '已关闭' : (st.ep3Sub ? '推送中' : (st.ep3Conn ? '已连接' : (st.ep3Adv ? '广播中' : (pauseZero ? '无心率暂停' : '待机')))),
      !ch1On ? '' : (st.ep3Sub && effHrBpm > 0 ? 'ok' : (st.ep3Conn || st.ep3Adv ? 'warn' : '')));
    if ($('cardDnEp3')) $('cardDnEp3').className = 'status-ep-card' + (!ch1On ? ' off' : (st.ep3Sub || st.ep3Conn ? ' live' : ''));
    if ($('dnEp3Name')) $('dnEp3Name').textContent = cfg.hrAdvName || 'XXPRO-HR';
    if ($('dnEp3State')) $('dnEp3State').textContent = `${st.ep3Adv ? '播' : '停'} / ${st.ep3Conn ? '连' : '断'} / ${st.ep3Sub ? '是' : '否'}`;
    if ($('dnEp3Rssi')) $('dnEp3Rssi').textContent = formatRssiText(st.ep3Rssi).text;
    if ($('dnEp3Bpm')) $('dnEp3Bpm').textContent = !ch1On ? '—' : (effHrBpm > 0 ? `${effHrBpm} bpm` : '静默 (无有效心率)');
    if ($('dnEp3Zero')) $('dnEp3Zero').textContent = pauseZero ? '静默 + 暂停广播' : '静默不推送';

    // Downstream EP4 (Garmin Tacx FE-C over BLE)
    setBadge('dnEp4Badge', !ep4On ? '已关闭' : ((st.ep4FecSub || st.ep4Sub) ? '推送中' : (st.ep4Conn ? '已连接' : (st.ep4Adv ? '广播中' : '待机'))),
      !ep4On ? '' : ((st.ep4FecSub || st.ep4Sub) ? 'ok' : (st.ep4Conn || st.ep4Adv ? 'warn' : '')));
    if ($('cardDnEp4')) $('cardDnEp4').className = 'status-ep-card' + (!ep4On ? ' off' : (st.ep4Conn || st.ep4FecSub || st.ep4Sub ? ' live' : ''));
    const tModel = TACX_MODELS[cfg.tacxModel] || TACX_MODELS[0];
    if ($('dnEp4Name')) $('dnEp4Name').textContent = `${tModel.dis} · ${cfg.tacxName || tModel.defName}`;
    if ($('dnEp4State')) $('dnEp4State').textContent = `${st.ep4Adv ? '播' : '停'} / ${st.ep4Conn ? '连' : '断'} / ${(st.ep4FecSub || st.ep4Sub) ? '是' : '否'}`;
    if ($('dnEp4Rssi')) $('dnEp4Rssi').textContent = formatRssiText(st.ep4Rssi).text;
    if ($('dnEp4Tx')) $('dnEp4Tx').textContent = String(st.txEp4 || 0);
    if ($('dnEp4Ctrl')) $('dnEp4Ctrl').textContent = activeOwner === EP_TACX ? '★ 当前控阻' : (cfg.ctrlMode === 3 ? '已锁定' : `顺位 #${prio.indexOf(EP_TACX) + 1}`);
    renderCtrlPrioList(st);

    // Downstream Channel 2 (FTMS/HRS embedded HR monitoring card)
    setBadge('dnCh2Badge', !ch2Any ? '已关闭' : (effHrBpm > 0 ? '透传中' : '待机 (静默)'),
      !ch2Any ? '' : (effHrBpm > 0 ? 'ok' : 'warn'));
    if ($('cardDnHrCh2')) $('cardDnHrCh2').className = 'status-ep-card' + (!ch2Any ? ' off' : (effHrBpm > 0 ? ' live' : ''));
    if ($('dnCh2Ep0')) $('dnCh2Ep0').textContent = ch2Ep0 ? (effHrBpm > 0 ? `嵌入 ${effHrBpm} bpm` : '待机 (8B 无心率)') : '关闭';
    if ($('dnCh2Ep1')) $('dnCh2Ep1').textContent = ch2Ep1 ? (effHrBpm > 0 ? `嵌入 ${effHrBpm} bpm` : '待机 (8B 无心率)') : '关闭';
    if ($('dnCh2Src')) $('dnCh2Src').textContent = hrSrcTxt;
    if ($('dnCh2Bpm')) $('dnCh2Bpm').textContent = !ch2Any ? '—' : (effHrBpm > 0 ? `${effHrBpm} bpm` : '静默 (无有效心率)');
    if ($('dnCh2HrsSub')) $('dnCh2HrsSub').textContent = st.hrsSub ? '已订阅' : '否';
    if ($('dnCh2Ep3Link')) $('dnCh2Ep3Link').textContent = ch1On ? '已联动开启' : '未启用';
  }

  function renderQaList() {
    const box = $('qaList');
    if (!box) return;
    const recs = loadQaRecords();
    let doneCount = 0;
    box.innerHTML = '';
    for (const item of QA_ITEMS) {
      const r = recs[item.id] || {};
      if (r.status) doneCount++;
      const div = document.createElement('div');
      div.className = 'qa-item' + (r.status ? ` st-${r.status}` : '');

      const head = document.createElement('div');
      head.className = 'qa-head';
      const title = document.createElement('strong');
      title.textContent = `${item.id} · ${item.title}`;
      const btns = document.createElement('div');
      btns.className = 'btn-row';
      for (const [st, lbl, cls] of [['pass', '通过', 'primary'], ['fail', '异常', 'danger'], ['skip', '跳过', '']]) {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = `btn sm ${r.status === st ? cls : ''}`;
        b.textContent = lbl;
        b.addEventListener('click', () => {
          const all = loadQaRecords();
          const snap = lastState
            ? `up=${lastState.uptimeS}s heap=${Math.round(lastState.freeHeap / 1024)}K drop=${lastState.drops} err=${lastState.errors} rssi=${lastState.trainerRssi} rtt=${lastState.lastCtrlRttMs}ms`
            : '离线标记';
          all[item.id] = { status: st, note: (all[item.id] && all[item.id].note) || '', snap, at: new Date().toISOString() };
          saveQaRecords(all);
          renderQaList();
          toast(`${item.id} 已标记为「${lbl}」`);
        });
        btns.appendChild(b);
      }
      head.appendChild(title);
      head.appendChild(btns);

      const meta = document.createElement('div');
      meta.className = 'qa-meta';
      meta.textContent = r.snap ? `快照: ${r.snap}` : '尚未记录现场快照';

      const noteIn = document.createElement('input');
      noteIn.type = 'text';
      noteIn.placeholder = '备注（例如：180W 阻力体感明显 / 坡度 5% 正常钳位至 3%）';
      noteIn.value = r.note || '';
      noteIn.addEventListener('change', () => {
        const all = loadQaRecords();
        all[item.id] = { ...(all[item.id] || {}), note: noteIn.value.trim() };
        saveQaRecords(all);
      });

      div.appendChild(head);
      div.appendChild(meta);
      div.appendChild(noteIn);
      box.appendChild(div);
    }
    $('qaSummaryBadge').textContent = `${doneCount} / ${QA_ITEMS.length} 已完成`;
  }

  const chartPts = [];
  const CHART_MAX = 180;

  let demoState = {
    uptimeS: 0, rxFrames: 0, txEp0: 0, txEp1: 0, ok: 3, req: 3,
    activeMode: 5, activeErgW: 160, activeGrade100: 0, activeResLevel: 20,
    webManual: false, lastCtrlRttMs: 245, btnEvents: 0
  };

  const BUILTIN_PROFILES = [
    {
      id: 'builtin-daily',
      name: '日常双开（500W / ±10% 钳位）',
      desc: 'EP1 控阻 · 超限自动钳位 · 真实直通',
      builtin: true,
      patch: { ctrlMode: 0, limitAction: 1, powerMax: 500, gradeLimit: 1000, simMode: 0, synthHrBpm: 0 }
    },
    {
      id: 'builtin-strict',
      name: '保守安全（500W / ±3% 拒绝）',
      desc: 'EP1 控阻 · 超限拒绝 · 真实直通',
      builtin: true,
      patch: { ctrlMode: 0, limitAction: 0, powerMax: 500, gradeLimit: 300, simMode: 0, synthHrBpm: 0 }
    },
    {
      id: 'builtin-desk',
      name: '桌面无真机联调（180W / 88rpm / 142bpm）',
      desc: '纯模拟 + 无真机离线广播 + 心率模拟 + 自然波动',
      builtin: true,
      patch: {
        ctrlMode: 0, simMode: 2, simScope: 3,
        sysFlags: SYS_FLAG_AUTO_RECONNECT | SYS_FLAG_MERGE_DUPS,
        simFlags: SIM_FLAG_JITTER | SIM_FLAG_AUTO_SPEED | SIM_FLAG_OFFLINE_ALLOW,
        synthPowerW: 180, synthCadenceRpm: 88, synthHrBpm: 142
      }
    }
  ];

  function loadUserProfiles() {
    try { return JSON.parse(localStorage.getItem('xxpro_profiles_v1') || '[]'); }
    catch { return []; }
  }

  function saveUserProfiles(list) {
    try { localStorage.setItem('xxpro_profiles_v1', JSON.stringify(list)); } catch {}
  }

  function toast(msg) {
    const el = $('toast');
    el.textContent = msg;
    el.classList.add('show');
    clearTimeout(toast._t);
    toast._t = setTimeout(() => el.classList.remove('show'), 2200);
  }

  function classifyLog(text) {
    const up = text.toUpperCase();
    const head = (up.split(/\s+/)[0] || '');
    if (up.startsWith('CTRL PRE_REJ') || up.startsWith('FEC REJ')) return 'REJECT';
    if (up.startsWith('FEC BAD') || up.startsWith('FEC IGN')) return 'WARN';
    if (['TX', 'RX', 'REJECT', 'CLAMP', 'ERR', 'WARN', 'MANUAL', 'CFG', 'HIST'].includes(head)) return head;
    if (head === 'EXPIRED') return 'WARN';
    if (head === 'BTN') return 'MANUAL';
    return 'INFO';
  }

  function renderHrRecentList() {
    const box = $('hrRecentList');
    if (!box) return;
    box.innerHTML = '';
    if (!hrRecentNames.length) {
      const sm = document.createElement('small');
      sm.className = 'hint';
      sm.style.margin = '0';
      sm.textContent = '暂无历史记录（成功连接心率源后自动保存）';
      box.appendChild(sm);
      return;
    }
    hrRecentNames.forEach((nm, idx) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'btn sm';
      b.textContent = `${idx + 1}. ${nm}`;
      b.addEventListener('click', () => {
        $('inHrName').value = nm;
        cfg.hrName = nm;
        $('chkExposeHrs').checked = true;
        $('chkSimHrEnable').checked = false;
        cfg.synthHrBpm = 0;
        updateHrUiState();
        writeConfig();
      });
      box.appendChild(b);
    });
  }

  function appendLog(text) {
    const histM = text.match(/^HR HIST\s+(.*)$/);
    if (histM) {
      hrRecentNames = histM[1].split('|').map((s) => s.trim()).filter(Boolean).slice(0, 3);
      renderHrRecentList();
    }
    const sc = parseScanLine(text);
    if (sc) {
      const idx = scannedDevices.findIndex((d) => d.name === sc.name);
      if (idx >= 0) scannedDevices[idx] = sc;
      else scannedDevices.push(sc);
      scannedDevices.sort((a, b) => (b.hasFtms - a.hasFtms) || (b.rssi - a.rssi));
      renderScanList();
    } else if (/^SCAN DONE/i.test(text)) {
      toast(`扫描完成，发现 ${scannedDevices.length} 台蓝牙设备`);
    }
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

  function drawChart() {
    const canvas = $('liveChart');
    if (!canvas) return;
    const rect = canvas.getBoundingClientRect();
    if (!rect.width || !rect.height) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const w = Math.round(rect.width * dpr);
    const h = Math.round(rect.height * dpr);
    if (canvas.width !== w || canvas.height !== h) {
      canvas.width = w;
      canvas.height = h;
    }
    const ctx = canvas.getContext('2d');
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const W = rect.width, H = rect.height;
    ctx.clearRect(0, 0, W, H);

    const padL = 36, padR = 10, padT = 12, padB = 20;
    const plotW = W - padL - padR;
    const plotH = H - padT - padB;

    let maxW = 300;
    for (const p of chartPts) {
      if (p.outW > maxW) maxW = p.outW;
      if (p.rawW > maxW) maxW = p.rawW;
    }
    maxW = Math.ceil(maxW / 50) * 50;

    ctx.strokeStyle = 'rgba(255,255,255,0.07)';
    ctx.fillStyle = '#6e849d';
    ctx.font = '11px ui-monospace, monospace';
    ctx.lineWidth = 1;
    for (let i = 0; i <= 4; i++) {
      const y = padT + (plotH * i) / 4;
      const val = Math.round(maxW * (1 - i / 4));
      ctx.beginPath();
      ctx.moveTo(padL, y);
      ctx.lineTo(W - padR, y);
      ctx.stroke();
      ctx.fillText(String(val), 4, y + 4);
    }

    if (chartPts.length < 2) {
      ctx.fillStyle = '#6e849d';
      ctx.fillText('等待数据...', padL + 10, padT + plotH / 2);
      return;
    }

    const plotLine = (getter, maxVal, color, dash) => {
      ctx.save();
      ctx.strokeStyle = color;
      ctx.lineWidth = dash ? 1.5 : 2;
      if (dash) ctx.setLineDash(dash);
      ctx.beginPath();
      const startIdx = Math.max(0, CHART_MAX - chartPts.length);
      for (let i = 0; i < chartPts.length; i++) {
        const x = padL + ((startIdx + i) / (CHART_MAX - 1)) * plotW;
        const v = Math.max(0, Math.min(maxVal, getter(chartPts[i])));
        const y = padT + plotH * (1 - v / maxVal);
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.stroke();
      ctx.restore();
    };

    plotLine((p) => p.cad, 160, '#ffb648', [3, 3]);
    plotLine((p) => p.rawW, maxW, '#38a8ff', [5, 4]);
    plotLine((p) => p.outW, maxW, '#38f2b7', null);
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

  function formatMmSs(s) {
    const m = Math.floor(s / 60);
    const sec = s % 60;
    return `${String(m).padStart(2, '0')}:${String(sec).padStart(2, '0')}`;
  }

  function renderSessionUI(st) {
    const snap = session.snapshot();
    $('ssDur').textContent = formatMmSs(snap.elapsedS);
    $('ssPow').textContent = `${snap.avgW} / ${snap.maxW} W`;
    $('ssNp').textContent = snap.np !== null ? `${snap.np} W` : '— W';
    const ifEl = $('ssIfTss');
    if (ifEl) {
      const refW = snap.np !== null ? snap.np : snap.avgW;
      if (snap.elapsedS >= 10 && refW > 0) {
        const ifVal = refW / Math.max(60, ftpWatts);
        const tssVal = Math.round((snap.elapsedS * refW * ifVal) / (Math.max(60, ftpWatts) * 36));
        ifEl.textContent = `${ifVal.toFixed(2)} / ${tssVal}`;
      } else {
        ifEl.textContent = '— / —';
      }
    }
    $('ssKj').textContent = `${snap.workKj.toFixed(1)} kJ`;
    $('ssCad').textContent = `${snap.avgCad} / ${snap.maxCad} rpm`;
    $('ssDist').textContent = `${snap.distKm.toFixed(2)} km`;
    if (st) {
      const totalTx = st.txEp0 + st.txEp1 + st.drops;
      const dropPct = totalTx > 0 ? ((st.drops * 100) / totalTx).toFixed(2) : '0.00';
      $('ssDropRate').textContent = `${dropPct}%`;
      $('ssRtt').textContent = st.lastCtrlRttMs > 0 ? `${st.lastCtrlRttMs} ms` : '— ms';
    }
  }

  function renderState(st) {
    if (prevWebManual && !st.webManual && chars.cfg && !demoMode) {
      refreshConfigFromDevice();
    }
    prevWebManual = st.webManual;
    lastState = st;

    session.push(st, Date.now());
    renderSessionUI(st);

    $('mOutWatts').textContent = st.outWatts;
    $('mRawWatts').textContent = st.rawWatts;
    const pz = getPowerZone(st.outWatts, ftpWatts);
    const pzEl = $('mPowerZone');
    if (pzEl) {
      pzEl.textContent = `${pz.name} · ${pz.pct}%`;
      pzEl.style.color = pz.color;
      pzEl.style.background = `${pz.color}26`;
    }
    $('mOutCad').textContent = (st.outRpm2 / 2).toFixed(1);
    $('mRawCad').textContent = (st.rawRpm2 / 2).toFixed(1);
    $('mOutSpd').textContent = (st.outSpeed100 / 100).toFixed(1);
    $('mRawSpd').textContent = (st.rawSpeed100 / 100).toFixed(1);
    const dispHr = st.outHr > 0 ? st.outHr : (((cfg.sysFlags & SYS_FLAG_EXPOSE_HRS) && st.hrLive && st.rawHrBpm > 0) ? st.rawHrBpm : 0);
    $('mOutHr').textContent = dispHr > 0 ? dispHr : '—';
    $('mHrsSub').textContent = st.hrsSub ? '已订阅' : '否';
    $('mCpsSub').textContent = st.cpsSub ? '已订阅' : '否';

    $('stTrainer').textContent = st.trainerLive ? (st.stale ? '在线(断流)' : '在线')
      : (st.joining ? '连接中...' : (st.offlineSim ? '离线模拟中' : '搜索中'));

    const trRssi = formatRssiText(st.trainerRssi);
    const trEl = $('stRssiTrainer');
    trEl.textContent = trRssi.text;
    trEl.className = trRssi.cls;

    $('stOwner').textContent = OWNER_NAMES[st.ctrlOwner] || '无';

    const modeTxt = MODE_NAMES[st.activeMode] || `0x${st.activeMode.toString(16)}`;
    $('stActiveMode').textContent = modeTxt;

    $('manLiveW').textContent = `${st.rawWatts} W`;
    $('manLiveCad').textContent = `${(st.rawRpm2 / 2).toFixed(1)} rpm`;
    $('manLiveMode').textContent = modeTxt;
    $('manLiveTarget').textContent = st.activeMode === 5 ? `${st.activeErgW} W`
      : (st.activeMode === 17 ? `${(st.activeGrade100 / 100).toFixed(2)} %`
        : (st.activeMode === 4 ? `Lv ${(st.activeResLevel / 10).toFixed(1)}` : '—'));

    $('stUptime').textContent = `${CHIP_NAMES[st.chip] || 'ESP32'} v3.${st.fwMinor} · ${formatUptime(st.uptimeS)}`;
    $('stReset').textContent = RESET_REASONS[st.resetReason] || `Code ${st.resetReason}`;
    $('stHeap').textContent = `${(st.freeHeap / 1024).toFixed(1)}K / ${(st.minHeap / 1024).toFixed(1)}K`;
    $('stRx').textContent = st.rxFrames;
    $('stTx').textContent = `${st.txEp0} / ${st.txEp1}`;
    $('stOkReq').textContent = `${st.ok} / ${st.req}`;
    $('stErrs').textContent = `${st.drops} / ${st.errors} / ${st.merged}`;
    $('stQLost').textContent = `${st.queueLen} / ${st.disconnects} / ${st.btnEvents}`;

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

    chartPts.push({ outW: st.outWatts, rawW: st.rawWatts, cad: st.outRpm2 / 2 });
    if (chartPts.length > CHART_MAX) chartPts.shift();
    drawChart();
    renderStatusPage(st);
    updateBanner();
  }

  function syncChoices(containerId, val) {
    document.querySelectorAll(`#${containerId} .choice`).forEach((btn) => {
      btn.classList.toggle('active', Number(btn.dataset.val) === Number(val));
    });
  }

  let dragPrioIdx = -1;
  function renderCtrlPrioList(st) {
    const box = $('ctrlPrioList');
    if (!box) return;
    const prio = sanitizeCtrlPrio(cfg.ctrlPrio);
    const activeOwner = resolveCtrlOwner(cfg, st || lastState);
    const meta = {
      [EP_ZHIQI]: {
        title: 'EP1 · 智骑规范（透传）',
        sub: cfg.ep0Name || cfg.trainerName || 'Think XX01',
        en: !(cfg.sysFlags & SYS_FLAG_EP0_DISABLE),
        conn: !!(st && st.ep0Conn),
        adv: !!(st && st.ep0Adv)
      },
      [EP_FTMS]: {
        title: 'EP2 · FTMS 规范',
        sub: cfg.ctrlName || 'XXPRO-CTRL',
        en: !(cfg.sysFlags & SYS_FLAG_EP1_DISABLE),
        conn: !!(st && st.ep1Conn),
        adv: !!(st && st.ep1Adv)
      },
      [EP_TACX]: {
        title: 'EP3 · Tacx 规范 (FE-C)',
        sub: cfg.tacxName || 'Tacx Neo 2T 04014',
        en: !!(cfg.tacxFlags & TACX_FLAG_ENABLE),
        conn: !!(st && st.ep4Conn),
        adv: !!(st && st.ep4Adv)
      }
    };
    const movePrio = (from, to) => {
      if (to < 0 || to >= prio.length || from === to) return;
      const next = [...prio];
      const [item] = next.splice(from, 1);
      next.splice(to, 0, item);
      cfg.ctrlPrio = next;
      markCfgDirty();
      renderCtrlPrioList(lastState);
      updateBanner();
    };
    box.innerHTML = '';
    prio.forEach((ep, idx) => {
      const m = meta[ep];
      const isActive = (cfg.ctrlMode !== 3) && (activeOwner === ep);
      const row = document.createElement('div');
      row.className = 'prio-item' + (isActive ? ' is-active' : '') + (!m.en ? ' is-off' : '');
      row.draggable = true;
      row.dataset.ep = String(ep);
      row.addEventListener('dragstart', () => { dragPrioIdx = idx; row.classList.add('dragging'); });
      row.addEventListener('dragend', () => { dragPrioIdx = -1; row.classList.remove('dragging'); });
      row.addEventListener('dragover', (e) => { if (e.preventDefault) e.preventDefault(); });
      row.addEventListener('drop', (e) => {
        if (e.preventDefault) e.preventDefault();
        if (dragPrioIdx >= 0 && dragPrioIdx !== idx) movePrio(dragPrioIdx, idx);
      });

      const handle = document.createElement('span');
      handle.className = 'prio-handle';
      handle.textContent = '☰';

      const rank = document.createElement('span');
      rank.className = 'prio-rank';
      rank.textContent = `#${idx + 1}`;

      const info = document.createElement('div');
      info.className = 'prio-info';
      const title = document.createElement('strong');
      title.textContent = m.title + ' ';
      const stBadge = document.createElement('span');
      stBadge.className = 'badge' + (!m.en ? '' : (m.conn ? ' ok' : (m.adv ? ' warn' : '')));
      stBadge.textContent = !m.en ? '已停用' : (m.conn ? '已连接' : (m.adv ? '广播中' : '离线'));
      title.appendChild(stBadge);
      if (isActive) {
        const ab = document.createElement('span');
        ab.className = 'badge ok';
        ab.textContent = '★ 当前控阻';
        title.appendChild(ab);
      }
      const sub = document.createElement('small');
      sub.textContent = m.sub;
      info.appendChild(title);
      info.appendChild(sub);

      const btns = document.createElement('div');
      btns.className = 'prio-btns';
      const up = document.createElement('button');
      up.type = 'button';
      up.className = 'btn sm prio-up';
      up.textContent = '↑';
      up.disabled = idx === 0;
      up.addEventListener('click', () => movePrio(idx, idx - 1));
      const dn = document.createElement('button');
      dn.type = 'button';
      dn.className = 'btn sm prio-dn';
      dn.textContent = '↓';
      dn.disabled = idx === prio.length - 1;
      dn.addEventListener('click', () => movePrio(idx, idx + 1));
      btns.appendChild(up);
      btns.appendChild(dn);

      row.appendChild(handle);
      row.appendChild(rank);
      row.appendChild(info);
      row.appendChild(btns);
      box.appendChild(row);
    });
  }

  function renderConfigToUI() {
    cfg.ctrlPrio = sanitizeCtrlPrio(cfg.ctrlPrio);
    if ($('chkCtrlLocked')) $('chkCtrlLocked').checked = (cfg.ctrlMode === 3);
    renderCtrlPrioList(lastState);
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
    $('chkExposeHrs').checked = !!(cfg.sysFlags & SYS_FLAG_EXPOSE_HRS);
    $('chkEp0Enable').checked = !(cfg.sysFlags & SYS_FLAG_EP0_DISABLE);
    $('chkEp1Enable').checked = !(cfg.sysFlags & SYS_FLAG_EP1_DISABLE);
    if ($('chkDebugLog')) $('chkDebugLog').checked = !!(cfg.sysFlags & SYS_FLAG_DEBUG_LOG);
    updateDebugLogUi();
    if ($('chkHrAdvEnable')) $('chkHrAdvEnable').checked = !!(cfg.hrOutFlags & HR_OUT_BLE_ADV);
    if ($('chkHrFtmsEp0')) $('chkHrFtmsEp0').checked = !!(cfg.hrOutFlags & HR_OUT_FTMS_EP0);
    if ($('chkHrFtmsEp1')) $('chkHrFtmsEp1').checked = !!(cfg.hrOutFlags & HR_OUT_FTMS_EP1);
    if ($('chkHrTacx')) $('chkHrTacx').checked = !!(cfg.tacxFlags & TACX_FLAG_EMBED_HR);
    if ($('chkHrPauseZero')) $('chkHrPauseZero').checked = !!(cfg.hrOutFlags & HR_OUT_PAUSE_WHEN_ZERO);
    if ($('inHrAdvName')) $('inHrAdvName').value = cfg.hrAdvName || 'XXPRO-HR';
    if ($('inEp0Name')) $('inEp0Name').value = cfg.ep0Name || '';
    updateEp0EffName();

    $('chkScope0').checked = !!(cfg.simScope & 0x01);
    $('chkScope1').checked = !!(cfg.simScope & 0x02);
    if ($('chkScope4')) $('chkScope4').checked = !!(cfg.simScope & 0x04);
    if ($('chkEp4Enable')) $('chkEp4Enable').checked = !!(cfg.tacxFlags & TACX_FLAG_ENABLE);
    if ($('inTacxModel')) $('inTacxModel').value = String(cfg.tacxModel || 0);
    if ($('inTacxName')) $('inTacxName').value = cfg.tacxName || 'Tacx Neo 2T 04014';
    $('inSynthW').value = cfg.synthPowerW;
    $('lblSynthW').textContent = `${cfg.synthPowerW} W`;
    $('inSynthCad').value = cfg.synthCadenceRpm;
    $('lblSynthCad').textContent = `${cfg.synthCadenceRpm} rpm`;
    $('inSynthSpd').value = cfg.synthSpeed100;
    $('lblSynthSpd').textContent = `${(cfg.synthSpeed100 / 100).toFixed(1)} km/h`;
    $('inHrName').value = cfg.hrName || '';
    const simHrOn = cfg.synthHrBpm >= 50;
    $('chkSimHrEnable').checked = simHrOn;
    if (simHrOn) {
      const clampedHr = clampSimHr(cfg.synthHrBpm);
      $('inSynthHr').value = clampedHr;
      saveUiPrefs({ simHrVal: clampedHr });
    } else {
      $('inSynthHr').value = loadUiPrefs().simHrVal;
    }
    updateHrUiState();
    $('inSmoothS').value = cfg.powerSmoothS || 0;
    $('lblSmoothS').textContent = (cfg.powerSmoothS || 0) > 0 ? `${cfg.powerSmoothS} 秒平滑` : '0 秒 (关闭)';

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
    updateEp0EffName();

    $('cardSynth').style.opacity = cfg.simMode === 2 ? '1' : '0.78';
    $('cardScale').style.opacity = cfg.simMode === 1 ? '1' : '0.78';
    if ($('simDebugBadge')) {
      $('simDebugBadge').textContent = cfg.simMode === 2 ? '纯模拟发射' : (cfg.simMode === 1 ? '真实缩放' : '真实直通');
      $('simDebugBadge').className = 'badge' + (cfg.simMode === 0 ? '' : ' warn');
    }
    if ($('secSimDebug') && cfg.simMode !== 0) $('secSimDebug').open = true;
    setDirty(false);
    updateBanner();
  }

  function updateDebugLogUi() {
    const on = $('chkDebugLog') ? $('chkDebugLog').checked : !!(cfg.sysFlags & SYS_FLAG_DEBUG_LOG);
    const badge = $('debugModeBadge');
    if (badge) {
      badge.textContent = on ? 'Debug 全量' : '仅控阻端';
      badge.className = 'badge' + (on ? ' warn' : '');
    }
    if ($('topDebugBadge')) {
      $('topDebugBadge').style.display = on ? 'inline-flex' : 'none';
    }
  }

  let cfgDirty = false;
  function setDirty(flag) {
    cfgDirty = !!flag;
    if ($('dirtyBar')) $('dirtyBar').classList.toggle('show', cfgDirty);
    if (document.body && document.body.classList) document.body.classList.toggle('has-dirty', cfgDirty);
  }
  function markCfgDirty() {
    setDirty(true);
  }

  function readUIToConfig() {
    cfg.powerMax = Number($('inPowerMax').value);
    cfg.gradeLimit = Number($('inGradeLim').value);
    cfg.limitAction = Number($('inLimitAction').value);
    cfg.staleTimeoutMs = Number($('inStaleMs').value);
    const simHrOn = $('chkSimHrEnable').checked;
    const hrsOn = !simHrOn && $('chkExposeHrs').checked;
    cfg.sysFlags =
      ($('chkAutoReconn').checked ? SYS_FLAG_AUTO_RECONNECT : 0) |
      ($('chkMergeDups').checked ? SYS_FLAG_MERGE_DUPS : 0) |
      ($('chkPersistSim').checked ? SYS_FLAG_PERSIST_SIM : 0) |
      (hrsOn ? SYS_FLAG_EXPOSE_HRS : 0) |
      ($('chkEp0Enable').checked ? 0 : SYS_FLAG_EP0_DISABLE) |
      ($('chkEp1Enable').checked ? 0 : SYS_FLAG_EP1_DISABLE) |
      ($('chkDebugLog') && $('chkDebugLog').checked ? SYS_FLAG_DEBUG_LOG : 0);

    cfg.simScope = ($('chkScope0').checked ? 1 : 0) | ($('chkScope1').checked ? 2 : 0) | (($('chkScope4') && $('chkScope4').checked) ? 4 : 0);
    cfg.synthPowerW = Number($('inSynthW').value);
    cfg.synthCadenceRpm = Number($('inSynthCad').value);
    cfg.synthSpeed100 = Number($('inSynthSpd').value);
    cfg.synthHrBpm = simHrOn ? Math.min(220, Math.max(50, Number($('inSynthHr').value))) : 0;
    cfg.hrName = $('inHrName').value.trim().slice(0, 23);
    cfg.powerSmoothS = Number($('inSmoothS').value);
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
    cfg.ep0Name = $('inEp0Name') ? $('inEp0Name').value.trim().slice(0, 22) : '';
    const hrSrcOn = hrsOn || simHrOn;
    cfg.hrOutFlags =
      (hrSrcOn && $('chkHrAdvEnable') && $('chkHrAdvEnable').checked ? HR_OUT_BLE_ADV : 0) |
      (hrSrcOn && $('chkHrFtmsEp0') && $('chkHrFtmsEp0').checked ? HR_OUT_FTMS_EP0 : 0) |
      (hrSrcOn && $('chkHrFtmsEp1') && $('chkHrFtmsEp1').checked ? HR_OUT_FTMS_EP1 : 0) |
      ($('chkHrPauseZero') && $('chkHrPauseZero').checked ? HR_OUT_PAUSE_WHEN_ZERO : 0);
    cfg.hrAdvName = ($('inHrAdvName') && $('inHrAdvName').value.trim().slice(0, 18)) || 'XXPRO-HR';
    cfg.tacxFlags = ($('chkEp4Enable') && $('chkEp4Enable').checked ? TACX_FLAG_ENABLE : 0) |
                    (hrSrcOn && $('chkHrTacx') && $('chkHrTacx').checked ? TACX_FLAG_EMBED_HR : 0);
    cfg.tacxModel = $('inTacxModel') ? Number($('inTacxModel').value) : (cfg.tacxModel || 0);
    const tDef = (TACX_MODELS[cfg.tacxModel] || TACX_MODELS[0]).defName;
    cfg.tacxName = ($('inTacxName') && $('inTacxName').value.trim().slice(0, 18)) || tDef;
    cfg.ledLevel = Number($('inLed').value);
  }

  function updateEp0EffName() {
    const el = $('ep0EffName');
    if (!el) return;
    const customName = $('inEp0Name') ? $('inEp0Name').value.trim().slice(0, 22) : (cfg.ep0Name || '');
    if (customName) {
      el.textContent = customName;
      return;
    }
    const trainerVal = ($('inTrainerName') && $('inTrainerName').value.trim()) || cfg.trainerName || 'Think XX01-1004014';
    const hasWc = trainerVal.includes('*') || trainerVal.includes('?');
    el.textContent = hasWc ? `自动镜像 (${trainerVal})` : `${trainerVal} (同上行)`;
  }

  function refreshConfigFromDevice() {
    if (!chars.cfg) return Promise.resolve();
    return enqueueGatt(async () => {
      if (!chars.cfg) return;
      const rb = await chars.cfg.readValue();
      const dec = decodeConfig(rb);
      if (dec) { cfg = dec; renderConfigToUI(); }
    }).catch(() => {});
  }

  async function writeConfig(silent) {
    readUIToConfig();
    if (demoMode) {
      demoState.webManual = (cfg.ctrlMode === 2);
      setDirty(false);
      appendLog(`CFG demo applied mode=${cfg.ctrlMode} sim=${cfg.simMode}`);
      if (!silent) toast('演示模式配置已应用');
      updateBanner();
      return;
    }
    if (!chars.cfg) { if (!silent) toast('请先连接 XXPRO-CFG'); return; }
    try {
      await enqueueGatt(async () => {
        if (!chars.cfg) return;
        const payload = encodeConfig(cfg);
        try {
          await chars.cfg.writeValueWithResponse(payload);
        } catch (firstErr) {
          if (bleDev && bleDev.gatt && bleDev.gatt.connected) {
            appendLog(`WARN writeConfig retry after re-acquiring GATT handles: ${firstErr.message}`);
            const svc = await bleDev.gatt.getPrimaryService(ADMIN_SVC_UUID);
            chars.state = await svc.getCharacteristic(ADMIN_STATE_UUID);
            chars.cfg = await svc.getCharacteristic(ADMIN_CFG_UUID);
            chars.cmd = await svc.getCharacteristic(ADMIN_CMD_UUID);
            chars.log = await svc.getCharacteristic(ADMIN_LOG_UUID);
            await chars.cfg.writeValueWithResponse(payload);
          } else {
            throw firstErr;
          }
        }
        const rb = await chars.cfg.readValue();
        const dec = decodeConfig(rb);
        if (dec) cfg = dec;
        renderConfigToUI();
      });
      if (!silent) toast('配置已写入板卡并生效');
    } catch (e) {
      appendLog(`ERR writeConfig: ${e.message}`);
      if (!silent) toast(`写入配置失败: ${e.message}`);
    }
  }

  async function sendCmd(bytes, desc) {
    if (demoMode) {
      const cmd = bytes[0];
      if (cmd === 0x1F) {
        demoState.webManual = false;
        cfg.ctrlMode = 0;
        demoState.activeMode = 0;
        stopWorkout(false);
        renderConfigToUI();
        appendLog('MANUAL EMERGENCY UNLOAD (demo)');
      } else if (cmd === 0x11) {
        const w = bytes[1] | (bytes[2] << 8);
        demoState.webManual = true;
        cfg.ctrlMode = 2;
        demoState.activeMode = 5;
        demoState.activeErgW = w;
        demoState.lastCtrlRttMs = 210 + Math.round(Math.random() * 60);
        demoState.req++; demoState.ok++;
        renderConfigToUI();
        appendLog(`MANUAL tx 05${bytes[1].toString(16).padStart(2,'0')}${bytes[2].toString(16).padStart(2,'0')} -> ERG ${w}W (${demoState.lastCtrlRttMs}ms)`);
      } else if (cmd === 0x12) {
        const dv = new DataView(new Uint8Array(bytes).buffer);
        const g = dv.getInt16(3, true);
        demoState.webManual = true;
        cfg.ctrlMode = 2;
        demoState.activeMode = 17;
        demoState.activeGrade100 = g;
        demoState.lastCtrlRttMs = 230 + Math.round(Math.random() * 50);
        demoState.req++; demoState.ok++;
        renderConfigToUI();
        appendLog(`MANUAL SIM grade=${(g / 100).toFixed(2)}%`);
      } else if (cmd === 0x06) {
        appendLog('HIST [0s] BOOT v3.8.1 rst=1');
        appendLog('HIST [12s] LIVE FTMS caps=2008 lo=0 hi=1500');
      } else if (cmd === 0x20) {
        renderFlashLogInfo({ ok: true, usedSectors: 12, totalSectors: 512, usedBytes: 48200, bootId: 7 });
      } else if (cmd === 0x21) {
        appendLog('INFO time synced (demo)');
      } else if (cmd === 0x22) {
        const samples = [];
        const baseMs = Date.now() - 30000;
        for (let i = 0; i < 30; i++) {
          samples.push({
            uptimeS: i + 1, iso: new Date(baseMs + i * 1000).toISOString(),
            live: 1, ep0Sub: 1, ep1Sub: 1, mode: 'ERG', stale: 0, webManual: 0,
            rawW: 180 + (i % 5) * 4, outW: 180 + (i % 5) * 4, rpm: 88, speedKmh: 33.2,
            hrBpm: 146, targetW: 185, gradePct: 0
          });
        }
        flashDecoded = {
          boot: { uptimeS: 0, resetReason: 1, fw: 'v3.7', chip: 'ESP32-C3' },
          events: [{ uptimeS: 0, iso: new Date(baseMs).toISOString(), kind: 'BOOT', text: 'rst=1 fw=v3.7 chip=ESP32-C3 (demo)' }],
          samples, badRecords: 0, avgW: 188, maxW: 196
        };
        $('flashLogBar').style.width = '100%';
        $('flashLogMeta').textContent = `演示拉取完成：${samples.length} 秒采样 / 1 条事件（平均 188 W）`;
        $('btnFlashSaveCsv').disabled = false;
        $('btnFlashSaveTxt').disabled = false;
      } else if (cmd === 0x23) {
        $('btnFlashAbort').disabled = true;
      } else if (cmd === 0x24) {
        renderFlashLogInfo({ ok: true, usedSectors: 0, totalSectors: 512, usedBytes: 0, bootId: 7 });
        flashDecoded = null;
        $('btnFlashSaveCsv').disabled = true;
        $('btnFlashSaveTxt').disabled = true;
      } else if (cmd === 0x08) {
        demoState.rxFrames = demoState.txEp0 = demoState.txEp1 = 0;
        demoState.ok = demoState.req = demoState.btnEvents = 0;
        appendLog('STAT counters cleared (demo)');
      } else if (cmd === 0x09) {
        appendLog('HR manual reconnect (demo)');
      } else if (cmd === 0x07) {
        scannedDevices.length = 0;
        renderScanList();
        appendLog('SCAN START 5s');
        setTimeout(() => appendLog('SCAN -56 1 Think XX01-1004014'), 250);
        setTimeout(() => appendLog('SCAN -71 1 Wahoo KICKR DEMO'), 550);
        setTimeout(() => appendLog('SCAN -58 2 XOSS-X2PRO'), 700);
        setTimeout(() => appendLog('SCAN -64 2 Forerunner 255'), 850);
        setTimeout(() => appendLog('SCAN DONE 4'), 1000);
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
    if (!chars.cmd) { if (desc) toast('请先连接 XXPRO-CFG'); return; }
    try {
      await enqueueGatt(async () => {
        if (!chars.cmd) return;
        await chars.cmd.writeValueWithResponse(new Uint8Array(bytes));
      });
      if (desc) toast(desc);
    } catch (e) {
      if (bytes[0] !== 0x10) {
        appendLog(`ERR cmd 0x${bytes[0].toString(16)}: ${e.message}`);
        if (desc) toast('指令发送失败');
      }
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

  function stopWorkout(sendUnload) {
    if (wkTimer) {
      clearInterval(wkTimer);
      wkTimer = null;
    }
    $('btnWkStart').disabled = false;
    $('btnWkStop').disabled = true;
    $('wkStatus').className = 'ramp-status';
    $('wkProgress').style.width = '0%';
    renderWorkoutBars(-1);
    if (sendUnload) sendCmd([0x1F], '已停止间歇训练并卸阻');
  }

  function startWorkout() {
    const steps = parseWorkoutPlan($('inWorkoutPlan').value);
    if (!steps.length) { toast('训练格式无效，请输入如: 100 20, 180 30'); return; }
    stopWorkout(false);
    const totalSec = steps.reduce((a, s) => a + s.sec, 0);
    let stepIdx = 0;
    let stepLeft = steps[0].sec;
    let elapsed = 0;

    const pushStep = (s) => {
      $('inManErg').value = s.watts;
      $('lblManErg').textContent = `${s.watts} W`;
      sendCmd([0x11, s.watts & 0xff, (s.watts >> 8) & 0xff]);
      appendLog(`MANUAL workout step ${stepIdx + 1}/${steps.length}: ${s.watts}W x ${s.sec}s`);
    };

    const renderWk = () => {
      const cur = steps[stepIdx];
      $('wkStatus').textContent = `间歇训练运行中：第 ${stepIdx + 1}/${steps.length} 段 · 目标 ${cur.watts} W · 本段剩余 ${stepLeft}s · 总进度 ${Math.round((elapsed * 100) / totalSec)}%`;
      $('wkStatus').className = 'ramp-status show';
      $('wkProgress').style.width = `${Math.min(100, (elapsed * 100) / totalSec)}%`;
      renderWorkoutBars(stepIdx);
    };

    $('btnWkStart').disabled = true;
    $('btnWkStop').disabled = false;
    pushStep(steps[0]);
    renderWk();

    wkTimer = setInterval(() => {
      elapsed++;
      stepLeft--;
      if (stepLeft >= 1 && stepLeft <= 3) playBeep(660, 90);
      if (stepLeft <= 0) {
        stepIdx++;
        if (stepIdx >= steps.length) {
          playBeep(1040, 260);
          stopWorkout(true);
          toast('ERG 间歇训练已完成并自动卸阻！');
          return;
        }
        playBeep(880, 160);
        stepLeft = steps[stepIdx].sec;
        pushStep(steps[stepIdx]);
      }
      renderWk();
    }, 1000);
  }

  function renderFlashLogInfo(info) {
    flashInfo = info;
    if (!info || !info.ok) {
      $('flashLogMeta').textContent = '当前固件未启用板载 Flash 日志分区（ESP32-S3 或旧版固件）。';
      $('flashLogBar').style.width = '0%';
      return;
    }
    const kb = (info.usedBytes / 1024).toFixed(1);
    const totalKb = (info.totalSectors * 4096 / 1024).toFixed(0);
    const pct = info.totalSectors ? Math.min(100, Math.round(info.usedSectors * 100 / info.totalSectors)) : 0;
    $('flashLogMeta').textContent = `已用 ${kb} KB / ${totalKb} KB (${info.usedSectors}/${info.totalSectors} 扇区, ${pct}%) · boot #${info.bootId}`;
    $('flashLogBar').style.width = `${pct}%`;
  }

  function handleFlashLogPacket(dv) {
    const kind = dv.getUint8(1);
    if (kind === 0x01 && dv.byteLength >= 14) {
      const totalBytes = dv.getUint32(2, true);
      const totalChunks = dv.getUint32(6, true);
      const bootId = dv.getUint32(10, true);
      flashDump = { totalBytes, totalChunks, bootId, received: 0, chunks: [] };
      $('btnFlashAbort').disabled = false;
      $('btnFlashSaveCsv').disabled = true;
      $('btnFlashSaveTxt').disabled = true;
      $('flashLogBar').style.width = '0%';
      $('flashLogMeta').textContent = `正在拉取 boot #${bootId} 日志：0 / ${(totalBytes / 1024).toFixed(1)} KB (0%)`;
    } else if (kind === 0x02 && dv.byteLength >= 4 && flashDump) {
      const payload = new Uint8Array(dv.buffer, dv.byteOffset + 4, dv.byteLength - 4);
      const copy = new Uint8Array(payload.length);
      copy.set(payload);
      flashDump.chunks.push(copy);
      flashDump.received += copy.length;
      const pct = flashDump.totalBytes ? Math.min(100, Math.round(flashDump.received * 100 / flashDump.totalBytes)) : 100;
      $('flashLogBar').style.width = `${pct}%`;
      $('flashLogMeta').textContent = `正在拉取：${(flashDump.received / 1024).toFixed(1)} / ${(flashDump.totalBytes / 1024).toFixed(1)} KB (${pct}%)`;
    } else if (kind === 0x03 && dv.byteLength >= 10 && flashDump) {
      const expBytes = dv.getUint32(2, true);
      const expCrc = dv.getUint32(6, true);
      const merged = new Uint8Array(flashDump.received);
      let off = 0;
      for (const ch of flashDump.chunks) {
        merged.set(ch, off);
        off += ch.length;
      }
      const actCrc = crc32(merged);
      $('btnFlashAbort').disabled = true;
      if (merged.length !== expBytes || actCrc !== expCrc) {
        $('flashLogMeta').textContent = `校验失败：收到 ${merged.length}B (预期 ${expBytes}B), CRC ${actCrc.toString(16)} != ${expCrc.toString(16)}`;
        toast('板载日志校验失败，请重试');
        flashDump = null;
        return;
      }
      flashDecoded = decodeFlashLogRecords(merged);
      $('flashLogBar').style.width = '100%';
      $('flashLogMeta').textContent = `拉取完成：${(merged.length / 1024).toFixed(1)} KB · ${flashDecoded.samples.length} 秒采样 / ${flashDecoded.events.length} 条事件 · 均功 ${flashDecoded.avgW} W / 最大 ${flashDecoded.maxW} W`;
      $('btnFlashSaveCsv').disabled = flashDecoded.samples.length === 0;
      $('btnFlashSaveTxt').disabled = flashDecoded.events.length === 0;
      toast(`已拉取 ${flashDecoded.samples.length} 秒骑行日志`);
      flashDump = null;
    }
  }

  async function attachGatt(dev) {
    setConnBadge('warn', '连接中...');
    const server = await dev.gatt.connect();
    const svc = await server.getPrimaryService(ADMIN_SVC_UUID);
    chars.state = await svc.getCharacteristic(ADMIN_STATE_UUID);
    chars.cfg = await svc.getCharacteristic(ADMIN_CFG_UUID);
    chars.cmd = await svc.getCharacteristic(ADMIN_CMD_UUID);
    chars.log = await svc.getCharacteristic(ADMIN_LOG_UUID);

    const cfgVal = await enqueueGatt(() => chars.cfg.readValue());
    const decCfg = decodeConfig(cfgVal);
    if (decCfg) cfg = decCfg;
    renderConfigToUI();

    const stVal = await enqueueGatt(() => chars.state.readValue());
    const decSt = decodeState(stVal);
    if (decSt) renderState(decSt);

    chars.state.addEventListener('characteristicvaluechanged', (ev) => {
      const s = decodeState(ev.target.value);
      if (s) renderState(s);
    });
    await enqueueGatt(() => chars.state.startNotifications());

    chars.cmd.addEventListener('characteristicvaluechanged', (ev) => {
      const dv = ev.target.value;
      if (dv.byteLength >= 3) {
        const c = dv.getUint8(1), rc = dv.getUint8(2);
        if (c === 0x20 && dv.byteLength >= 15) {
          renderFlashLogInfo(decodeFlashLogInfo(dv));
          return;
        }
        if (c === 0x24 && rc === 0) {
          flashDecoded = null;
          $('btnFlashSaveCsv').disabled = true;
          $('btnFlashSaveTxt').disabled = true;
          toast('板载日志清空指令已提交');
          setTimeout(() => sendCmd([0x20]), 1200);
          return;
        }
        if (c !== 0x10 && c !== 0x21) appendLog(`ACK cmd=0x${c.toString(16)} rc=${rc}`);
        if (c === 0x02 && rc === 0) refreshConfigFromDevice();
      }
    });
    await enqueueGatt(() => chars.cmd.startNotifications());

    chars.log.addEventListener('characteristicvaluechanged', (ev) => {
      const dv = ev.target.value;
      if (dv && dv.byteLength >= 2 && dv.getUint8(0) === 0xFF) {
        handleFlashLogPacket(dv);
        return;
      }
      const line = new TextDecoder().decode(dv);
      appendLog(line);
    });
    await enqueueGatt(() => chars.log.startNotifications());

    reconnTries = 0;
    setConnBadge('ok', dev.name || 'XXPRO-CFG');
    $('btnConnect').textContent = '断开连接';
    appendLog(`LINK connected to ${dev.name || 'XXPRO-CFG'}`);
    startHeartbeat();
    await sendCmd([0x06]);
    const unixS = Math.floor(Date.now() / 1000) >>> 0;
    await sendCmd([0x21, unixS & 0xff, (unixS >>> 8) & 0xff, (unixS >>> 16) & 0xff, (unixS >>> 24) & 0xff]);
    await sendCmd([0x20]);
  }

  async function connectBLE() {
    if (!navigator.bluetooth) {
      toast('当前浏览器不支持 Web Bluetooth（请用安卓/PC Chrome 或 Edge）');
      return;
    }
    stopDemo();
    clearTimeout(reconnTimer);
    reconnTimer = null;
    userDisconnect = false;
    try {
      setConnBadge('warn', '扫描中...');
      bleDev = await navigator.bluetooth.requestDevice({
        filters: [{ services: [ADMIN_SVC_UUID] }],
        optionalServices: [ADMIN_SVC_UUID]
      });
      bleDev.addEventListener('gattserverdisconnected', onDisconnected);
      await attachGatt(bleDev);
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
    stopWorkout(false);
    chars = {};
    prevWebManual = false;
    setConnBadge('', '未连接');
    $('btnConnect').textContent = '连接 XXPRO-CFG';
    appendLog('DISC XXPRO-CFG disconnected');
    if (!userDisconnect && bleDev && reconnTries < 5) {
      reconnTries++;
      const delayMs = reconnTries * 2000;
      setConnBadge('warn', `重连中 (${reconnTries}/5)...`);
      appendLog(`INFO 自动重连第 ${reconnTries}/5 次 (${delayMs / 1000}s 后)...`);
      clearTimeout(reconnTimer);
      reconnTimer = setTimeout(async () => {
        if (userDisconnect || !bleDev || demoMode) return;
        try {
          await attachGatt(bleDev);
          toast('XXPRO-CFG 自动重连成功');
        } catch (err) {
          appendLog(`WARN 自动重连失败: ${err.message}`);
          onDisconnected();
        }
      }, delayMs);
    } else {
      toast('蓝牙已断开');
    }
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
      const baseW = demoState.webManual && demoState.activeMode === 5 ? demoState.activeErgW : 165;
      const rawW = Math.max(0, Math.round(baseW + Math.sin(demoState.uptimeS / 4) * 14));
      const rawCad = 86 + Math.round(Math.cos(demoState.uptimeS / 5) * 3);
      const rawSpd = Math.round(2850 + rawW * 2.5);
      const simHrOn = cfg.synthHrBpm >= 50;
      const strapOn = !simHrOn && !!(cfg.sysFlags & SYS_FLAG_EXPOSE_HRS) && !!cfg.hrName;
      const ch1On = !!(cfg.hrOutFlags & HR_OUT_BLE_ADV);
      const ch2Any = !!(cfg.hrOutFlags & (HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1));
      const effHr = simHrOn ? cfg.synthHrBpm : (strapOn ? 142 : 0);
      let outW = rawW, outCad = rawCad, outSpd = rawSpd, outHr = ch2Any ? effHr : 0;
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
        capErg: true, capSim: true, capRes: false, hrsSub: outHr > 0, cpsSub: true,
        uptimeS: demoState.uptimeS,
        rawSpeed100: rawSpd, rawRpm2: rawCad * 2, rawWatts: rawW,
        outSpeed100: outSpd, outRpm2: outCad * 2, outWatts: outW, outHr,
        activeMode: demoState.activeMode, activeErgW: demoState.activeErgW,
        activeGrade100: demoState.activeGrade100, activeResLevel: demoState.activeResLevel,
        ctrlOwner: demoState.webManual ? 2 : 1,
        rxFrames: demoState.rxFrames, txEp0: demoState.txEp0, txEp1: demoState.txEp1,
        drops: 0, ok: demoState.ok, req: demoState.req, errors: 0, merged: 2,
        queueLen: 0, disconnects: 0, freeHeap: 164800, minHeap: 149200,
        trainerLo: 0, trainerHi: 1500,
        trainerRssi: -58 + Math.round(Math.sin(demoState.uptimeS / 3) * 3),
        ep0Rssi: -62, ep1Rssi: -64, fwMinor: 9,
        lastCtrlRttMs: demoState.lastCtrlRttMs, resetReason: 1, btnEvents: demoState.btnEvents,
        hrLive: strapOn,
        hrJoining: false, hrRssi: strapOn ? -58 : -127, rawHrBpm: strapOn ? 142 : 0,
        ep3Adv: ch1On, ep3Conn: ch1On && effHr > 0, ep3Sub: ch1On && effHr > 0,
        ep0Adv: !(cfg.sysFlags & SYS_FLAG_EP0_DISABLE), ep1Adv: !(cfg.sysFlags & SYS_FLAG_EP1_DISABLE),
        hrStale: false, ep3Rssi: (ch1On && effHr > 0) ? -61 : -127,
        ep4Adv: !!(cfg.tacxFlags & TACX_FLAG_ENABLE), ep4Conn: false, ep4Sub: false, ep4FecSub: false,
        ep4Rssi: -127, txEp4: 0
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
    stopWorkout(false);
    setConnBadge('', '未连接');
    $('btnDemo').textContent = '离线演示';
  }

  function stopRamp() {
    if (rampTimer) {
      clearInterval(rampTimer);
      clearInterval(rampTickTimer);
      rampTimer = null;
      rampTickTimer = null;
      $('btnRampTest').textContent = '启动阶梯自动测试';
      $('rampStatus').className = 'ramp-status';
    }
  }

  function renderProfiles() {
    const container = $('profileList');
    container.innerHTML = '';
    const all = [...BUILTIN_PROFILES, ...loadUserProfiles()];
    for (const p of all) {
      const row = document.createElement('div');
      row.className = 'profile-item';
      const info = document.createElement('div');
      info.innerHTML = `<strong></strong><small></small>`;
      info.firstChild.textContent = p.name;
      info.lastChild.textContent = p.desc || '自定义保存方案';
      const btns = document.createElement('div');
      btns.className = 'btn-row';
      const applyBtn = document.createElement('button');
      applyBtn.className = 'btn sm primary';
      applyBtn.textContent = '应用';
      applyBtn.addEventListener('click', () => {
        cfg = { ...cfg, ...p.patch };
        renderConfigToUI();
        writeConfig();
      });
      btns.appendChild(applyBtn);
      if (!p.builtin) {
        const delBtn = document.createElement('button');
        delBtn.className = 'btn sm danger';
        delBtn.textContent = '删除';
        delBtn.addEventListener('click', () => {
          const list = loadUserProfiles().filter((x) => x.id !== p.id);
          saveUserProfiles(list);
          renderProfiles();
          toast('已删除方案');
        });
        btns.appendChild(delBtn);
      }
      row.appendChild(info);
      row.appendChild(btns);
      container.appendChild(row);
    }
  }

  function sendErgCurrent() {
    const w = Math.max(0, Math.min(2000, Number($('inManErg').value)));
    return sendCmd([0x11, w & 0xff, (w >> 8) & 0xff], `已下发 ERG ${w} W`);
  }

  function sendSimCurrent() {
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
    return sendCmd(new Uint8Array(buf), `已下发 SIM ${(grade / 100).toFixed(2)}%`);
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
  function switchTab(tabName) {
    const target = $('tab-' + tabName);
    if (!target) return;
    document.querySelectorAll('.tab').forEach((t) => t.classList.toggle('active', t.dataset.tab === tabName));
    document.querySelectorAll('.tab-panel').forEach((p) => p.classList.remove('active'));
    target.classList.add('active');
    if (tabName === 'live') drawChart();
  }
  document.querySelectorAll('.tab').forEach((tab) => {
    tab.addEventListener('click', () => switchTab(tab.dataset.tab));
  });
  if ($('btnGotoStatus')) $('btnGotoStatus').addEventListener('click', () => switchTab('status'));
  if ($('btnStatusGotoRouting')) $('btnStatusGotoRouting').addEventListener('click', () => switchTab('routing'));
  if ($('btnStatusReconnectTrainer')) $('btnStatusReconnectTrainer').addEventListener('click', () => sendCmd([0x05], '已触发上游真机重连'));

  window.addEventListener('resize', drawChart);

  $('btnClearChart').addEventListener('click', () => { chartPts.length = 0; drawChart(); });

  $('inFtpW').addEventListener('change', (e) => {
    ftpWatts = Math.max(60, Math.min(600, Math.round(Number(e.target.value) || 220)));
    e.target.value = String(ftpWatts);
    try { localStorage.setItem('xxpro_ftp_v1', String(ftpWatts)); } catch {}
    renderWorkoutBars(-1);
    if (lastState) renderState(lastState);
    toast(`FTP 已更新为 ${ftpWatts} W`);
  });

  $('btnWakeLock').addEventListener('click', toggleWakeLock);
  $('btnResetCounters').addEventListener('click', () => sendCmd([0x08], '已清零板卡统计计数'));

  $('btnHudMode').addEventListener('click', () => {
    const on = document.body.classList.toggle('hud-mode');
    $('btnHudMode').textContent = on ? '退出全屏' : '全屏仪表';
    drawChart();
  });

  window.addEventListener('keydown', (e) => {
    const tag = (e.target && e.target.tagName) ? e.target.tagName.toUpperCase() : '';
    if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT') return;
    if (e.key === 'Escape' && document.body.classList.contains('hud-mode')) {
      document.body.classList.remove('hud-mode');
      $('btnHudMode').textContent = '全屏仪表';
      drawChart();
    } else if (e.key === 'f' || e.key === 'F') {
      $('btnHudMode').click();
    } else if (e.key === '[' || e.key === ']') {
      const delta = e.key === ']' ? 5 : -5;
      const next = Math.max(0, Math.min(2000, Number($('inManErg').value) + delta));
      $('inManErg').value = next;
      $('lblManErg').textContent = `${next} W`;
      if ($('chkInstantManual').checked) sendErgCurrent();
    }
  });

  $('btnSessToggle').addEventListener('click', () => {
    const next = !session.isActive();
    session.setActive(next);
    $('btnSessToggle').textContent = next ? '暂停记录' : '开始记录';
    $('btnSessToggle').className = next ? 'btn warn sm' : 'btn primary sm';
    toast(next ? '已开始骑行会话统计' : '已暂停会话统计');
  });
  $('btnSessTcx').addEventListener('click', () => {
    const snap = session.snapshot();
    if (!snap.sampleRows) { toast('暂无骑行采样，请先点「开始记录」'); return; }
    downloadFile(`xxpro-ride-${Date.now()}.tcx`, session.toTcx(`XX PRO (${cfg.trainerName})`), 'application/vnd.garmin.tcx+xml;charset=utf-8');
    toast(`已导出 ${snap.sampleRows} 秒 .tcx（可上传 Strava/Garmin）`);
  });
  $('btnSessCsv').addEventListener('click', () => {
    const snap = session.snapshot();
    if (!snap.sampleRows) { toast('暂无骑行采样，请先点「开始记录」'); return; }
    downloadFile(`xxpro-ride-${Date.now()}.csv`, session.toCsv(), 'text/csv;charset=utf-8');
    toast(`已导出 ${snap.sampleRows} 秒骑行 CSV`);
  });
  $('btnSessReset').addEventListener('click', () => {
    session.reset();
    renderSessionUI(lastState);
    toast('会话统计已清零');
  });

  $('btnConnect').addEventListener('click', () => {
    if (bleDev && bleDev.gatt.connected) {
      userDisconnect = true;
      clearTimeout(reconnTimer);
      bleDev.gatt.disconnect();
    } else {
      connectBLE();
    }
  });

  $('btnDemo').addEventListener('click', () => {
    if (demoMode) stopDemo();
    else startDemo();
  });

  $('btnTopStop').addEventListener('click', () => sendCmd([0x1F], '已发送一键卸阻复位'));
  $('btnEmergencyStop').addEventListener('click', () => sendCmd([0x1F], '已发送紧急卸阻复位'));

  if ($('chkCtrlLocked')) {
    $('chkCtrlLocked').addEventListener('change', (e) => {
      cfg.ctrlMode = e.target.checked ? 3 : 0;
      renderCtrlPrioList(lastState);
      markCfgDirty();
      updateBanner();
    });
  }

  document.querySelectorAll('#simModeChoices .choice').forEach((btn) => {
    btn.addEventListener('click', () => {
      cfg.simMode = Number(btn.dataset.val);
      syncChoices('simModeChoices', cfg.simMode);
      $('cardSynth').style.opacity = cfg.simMode === 2 ? '1' : '0.78';
      $('cardScale').style.opacity = cfg.simMode === 1 ? '1' : '0.78';
      if ($('simDebugBadge')) {
        $('simDebugBadge').textContent = cfg.simMode === 2 ? '纯模拟发射' : (cfg.simMode === 1 ? '真实缩放' : '真实直通');
        $('simDebugBadge').className = 'badge' + (cfg.simMode === 0 ? '' : ' warn');
      }
      markCfgDirty();
      updateBanner();
    });
  });

  $('inPowerMax').addEventListener('input', (e) => { $('lblPowerMax').textContent = `${e.target.value} W`; markCfgDirty(); });
  $('inGradeLim').addEventListener('input', (e) => { $('lblGradeLim').textContent = `±${(e.target.value / 100).toFixed(2)}%`; markCfgDirty(); });
  $('inSynthW').addEventListener('input', (e) => { $('lblSynthW').textContent = `${e.target.value} W`; markCfgDirty(); });
  $('inSynthCad').addEventListener('input', (e) => { $('lblSynthCad').textContent = `${e.target.value} rpm`; markCfgDirty(); });
  $('inSynthSpd').addEventListener('input', (e) => { $('lblSynthSpd').textContent = `${(e.target.value / 100).toFixed(1)} km/h`; markCfgDirty(); });
  $('inSynthHr').addEventListener('input', () => {
    saveUiPrefs({ simHrVal: clampSimHr($('inSynthHr').value) });
    updateHrUiState();
    if ($('chkSimHrEnable').checked) markCfgDirty();
  });
  $('chkExposeHrs').addEventListener('change', () => {
    const turningOn = $('chkExposeHrs').checked;
    const closedSim = turningOn && $('chkSimHrEnable').checked;
    if (closedSim) $('chkSimHrEnable').checked = false;
    const hadChOn = ($('chkHrAdvEnable') && $('chkHrAdvEnable').checked) ||
                    ($('chkHrFtmsEp0') && $('chkHrFtmsEp0').checked) ||
                    ($('chkHrFtmsEp1') && $('chkHrFtmsEp1').checked) ||
                    ($('chkHrTacx') && $('chkHrTacx').checked);
    const closingAll = !turningOn && !$('chkSimHrEnable').checked && hadChOn;
    updateHrUiState();
    if (chars.cfg || demoMode) {
      writeConfig(true);
      if (closedSim) toast('已开启上行心率连接，自动关闭下行心率模拟');
      else if (closingAll) toast('已停用心率源，通道 ①/② 已自动关闭');
    } else {
      markCfgDirty();
      if (closedSim) toast('已自动关闭下行心率模拟');
      else if (closingAll) toast('已停用心率源，通道 ①/② 已自动关闭');
    }
  });
  $('chkSimHrEnable').addEventListener('change', () => {
    const turningOn = $('chkSimHrEnable').checked;
    const closedUp = turningOn && $('chkExposeHrs').checked;
    if (closedUp) $('chkExposeHrs').checked = false;
    const hadChOn = ($('chkHrAdvEnable') && $('chkHrAdvEnable').checked) ||
                    ($('chkHrFtmsEp0') && $('chkHrFtmsEp0').checked) ||
                    ($('chkHrFtmsEp1') && $('chkHrFtmsEp1').checked) ||
                    ($('chkHrTacx') && $('chkHrTacx').checked);
    const closingAll = !turningOn && !$('chkExposeHrs').checked && hadChOn;
    updateHrUiState();
    if (chars.cfg || demoMode) {
      writeConfig(true);
      if (closedUp) toast('已开启心率模拟，自动关闭上行心率连接');
      else if (closingAll) toast('已停用心率源，通道 ①/② 已自动关闭');
    } else {
      markCfgDirty();
      if (closedUp) toast('已自动关闭上行心率连接');
      else if (closingAll) toast('已停用心率源，通道 ①/② 已自动关闭');
    }
  });
  $('inHrScanFilter').addEventListener('input', renderHrScanList);
  $('chkScanHrsOnly').addEventListener('change', () => {
    saveUiPrefs({ scanHrsOnly: $('chkScanHrsOnly').checked });
    renderHrScanList();
  });
  $('btnScanHr').addEventListener('click', () => {
    scannedDevices.length = 0;
    renderScanList();
    sendCmd([0x07], '正在扫描附近心率广播 (5秒)...');
  });
  const onCh2Toggle = (el) => {
    if (el && el.checked && $('chkHrAdvEnable') && !$('chkHrAdvEnable').checked) {
      $('chkHrAdvEnable').checked = true;
      toast('已自动勾选通道 ① (EP4 独立心率广播)');
    }
    markCfgDirty();
  };
  if ($('chkHrFtmsEp0')) $('chkHrFtmsEp0').addEventListener('change', (e) => onCh2Toggle(e.target));
  if ($('chkHrFtmsEp1')) $('chkHrFtmsEp1').addEventListener('change', (e) => onCh2Toggle(e.target));
  if ($('chkOfflineAllow')) {
    $('chkOfflineAllow').addEventListener('change', () => {
      if ($('chkOfflineAllow').checked && cfg.simMode !== 2) {
        cfg.simMode = 2;
        syncChoices('simModeChoices', 2);
        $('cardSynth').style.opacity = '1';
        $('cardScale').style.opacity = '0.78';
        if ($('simDebugBadge')) {
          $('simDebugBadge').textContent = '纯模拟发射';
          $('simDebugBadge').className = 'badge warn';
        }
        updateBanner();
        toast('已自动切换为「纯模拟发射」模式');
      }
      markCfgDirty();
    });
  }
  if ($('btnReconnectHr')) $('btnReconnectHr').addEventListener('click', () => sendCmd([0x09], '已触发心率源重连'));
  if ($('btnStatusReconnectHr')) $('btnStatusReconnectHr').addEventListener('click', () => sendCmd([0x09], '已触发心率源重连'));
  $('inSmoothS').addEventListener('input', (e) => { $('lblSmoothS').textContent = Number(e.target.value) > 0 ? `${e.target.value} 秒平滑` : '0 秒 (关闭)'; markCfgDirty(); });
  $('inScaleW').addEventListener('input', (e) => { $('lblScaleW').textContent = `${(e.target.value / 100).toFixed(2)}x (${e.target.value}%)`; markCfgDirty(); });
  $('inOffW').addEventListener('input', (e) => { $('lblOffW').textContent = `${Number(e.target.value) >= 0 ? '+' : ''}${e.target.value} W`; markCfgDirty(); });
  $('inScaleCad').addEventListener('input', (e) => { $('lblScaleCad').textContent = `${(e.target.value / 100).toFixed(2)}x (${e.target.value}%)`; markCfgDirty(); });
  $('inScaleSpd').addEventListener('input', (e) => { $('lblScaleSpd').textContent = `${(e.target.value / 100).toFixed(2)}x (${e.target.value}%)`; markCfgDirty(); });
  $('inLed').addEventListener('input', (e) => { $('lblLed').textContent = Number(e.target.value) === 0 ? '0 (关闭)' : e.target.value; markCfgDirty(); });

  $('inManErg').addEventListener('input', (e) => $('lblManErg').textContent = `${e.target.value} W`);
  $('inManErg').addEventListener('change', () => { if ($('chkInstantManual').checked) sendErgCurrent(); });
  $('inManGrade').addEventListener('input', (e) => $('lblManGrade').textContent = `${(e.target.value / 100).toFixed(2)} %`);
  $('inManGrade').addEventListener('change', () => { if ($('chkInstantManual').checked) sendSimCurrent(); });
  $('inManRes').addEventListener('input', (e) => $('lblManRes').textContent = `${e.target.value} (${(e.target.value / 10).toFixed(1)})`);

  // Dirty-state bindings for all remaining config inputs
  [
    'inStaleMs', 'chkAutoReconn', 'chkEp0Enable', 'chkEp1Enable', 'inCtrlName',
    'chkEp4Enable', 'inTacxModel', 'inTacxName',
    'inHrName', 'chkHrAdvEnable', 'inHrAdvName', 'chkHrPauseZero', 'chkHrTacx',
    'inLimitAction', 'chkMergeDups', 'chkErgRev', 'chkPersistSim',
    'chkScope0', 'chkScope1', 'chkScope4', 'chkJitter', 'chkAutoSpeed', 'chkDebugLog'
  ].forEach((id) => {
    const el = $(id);
    if (!el) return;
    const ev = (el.type === 'text' || el.type === 'number') ? 'input' : 'change';
    el.addEventListener(ev, () => {
      if (id === 'chkEp0Enable' || id === 'chkEp1Enable' || id === 'chkEp4Enable' || id === 'chkHrAdvEnable') {
        updateEpSlotWarn();
      }
      if (id === 'chkDebugLog') updateDebugLogUi();
      markCfgDirty();
    });
  });

  if ($('inTacxModel')) {
    $('inTacxModel').addEventListener('change', (e) => {
      const m = TACX_MODELS[Number(e.target.value)] || TACX_MODELS[0];
      const nameEl = $('inTacxName');
      if (nameEl) {
        const cur = nameEl.value.trim();
        const isDefault = !cur || TACX_MODELS.some((x) => x.defName === cur);
        if (isDefault) nameEl.value = m.defName;
      }
      markCfgDirty();
    });
  }

  if ($('btnApplyAll')) {
    $('btnApplyAll').addEventListener('click', () => {
      if ($('chkOfflineAllow') && $('chkOfflineAllow').checked && cfg.simMode !== 2) {
        cfg.simMode = 2;
        syncChoices('simModeChoices', 2);
        $('cardSynth').style.opacity = '1';
        $('cardScale').style.opacity = '0.78';
      }
      writeConfig();
    });
  }
  if ($('btnDiscardCfg')) {
    $('btnDiscardCfg').addEventListener('click', () => {
      renderConfigToUI();
      toast('已还原未应用的更改');
    });
  }

  $('inScanFilter').addEventListener('input', renderScanList);
  $('chkScanFtmsOnly').addEventListener('change', () => {
    saveUiPrefs({ scanFtmsOnly: $('chkScanFtmsOnly').checked });
    renderScanList();
  });
  $('inTrainerName').addEventListener('input', () => { updateEp0EffName(); markCfgDirty(); });
  $('inEp0Name').addEventListener('input', () => { updateEp0EffName(); markCfgDirty(); });
  $('btnSaveNvs').addEventListener('click', async () => { await writeConfig(true); await sendCmd([0x01], '已保存到 Flash (NVS)'); });
  $('btnResetEps').addEventListener('click', () => sendCmd([0x04], '已断开下游 App 以刷新权限'));
  $('btnReconnectTrainer').addEventListener('click', () => sendCmd([0x05], '已触发上游真机重连'));
  $('btnFactoryReset').addEventListener('click', () => {
    if (confirm('确认清除 NVS 并恢复出厂默认配置？')) sendCmd([0x02], '已恢复出厂默认');
  });
  $('btnReboot').addEventListener('click', () => {
    if (confirm('确认重启 ESP32？')) sendCmd([0x03], '板卡正在重启...');
  });

  // Config Backup & Restore JSON
  $('btnExportCfg').addEventListener('click', () => {
    readUIToConfig();
    const pkg = { schema: 'xxpro-config-v1', exportedAt: new Date().toISOString(), config: cfg, userProfiles: loadUserProfiles() };
    downloadFile(`xxpro-config-${Date.now()}.json`, JSON.stringify(pkg, null, 2), 'application/json');
    toast('已导出配置备份 JSON');
  });
  $('btnImportCfg').addEventListener('click', () => $('inImportFile').click());
  $('inImportFile').addEventListener('change', async (e) => {
    const file = e.target.files && e.target.files[0];
    e.target.value = '';
    if (!file) return;
    try {
      const data = JSON.parse(await file.text());
      if (!data || !data.config) throw new Error('缺少 config 字段');
      cfg = { ...defaultConfig(), ...data.config };
      if (Array.isArray(data.userProfiles)) saveUserProfiles(data.userProfiles);
      renderConfigToUI();
      renderProfiles();
      await writeConfig();
      toast('配置备份已导入并应用');
    } catch (err) {
      toast('导入失败: ' + err.message);
    }
  });

  document.querySelectorAll('.preset-synth').forEach((btn) => {
    btn.addEventListener('click', () => {
      cfg.simMode = 2;
      $('inSynthW').value = btn.dataset.w;
      $('inSynthCad').value = btn.dataset.c;
      const hv = Number(btn.dataset.h);
      if (hv >= 50) {
        const clampedHr = clampSimHr(hv);
        $('chkExposeHrs').checked = false;
        $('chkSimHrEnable').checked = true;
        $('inSynthHr').value = clampedHr;
        saveUiPrefs({ simHrVal: clampedHr });
      }
      updateHrUiState();
      syncChoices('simModeChoices', 2);
      $('lblSynthW').textContent = `${btn.dataset.w} W`;
      $('lblSynthCad').textContent = `${btn.dataset.c} rpm`;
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
    const stepSec = 15;
    let idx = 0;
    let remain = stepSec;
    const renderRamp = () => {
      const curIdx = idx === 0 ? steps.length : idx;
      const el = $('rampStatus');
      el.textContent = `阶梯自动测试运行中：第 ${curIdx}/${steps.length} 段 · 目标 ${steps[curIdx - 1]} W · 距下段 ${remain} 秒`;
      el.className = 'ramp-status show';
    };
    const applyStep = () => {
      cfg.simMode = 2;
      $('inSynthW').value = steps[idx];
      $('lblSynthW').textContent = `${steps[idx]} W`;
      syncChoices('simModeChoices', 2);
      writeConfig(true);
      appendLog(`INFO 阶梯测试第 ${idx + 1}/${steps.length} 段: ${steps[idx]} W`);
      idx = (idx + 1) % steps.length;
      remain = stepSec;
      renderRamp();
    };
    applyStep();
    rampTimer = setInterval(applyStep, stepSec * 1000);
    rampTickTimer = setInterval(() => { if (remain > 1) remain--; renderRamp(); }, 1000);
    $('btnRampTest').textContent = '停止阶梯测试';
  });

  // ERG Interval Workout controls & ZWO import
  document.querySelectorAll('.wk-preset').forEach((btn) => {
    btn.addEventListener('click', () => {
      $('inWorkoutPlan').value = btn.dataset.plan;
      saveUiPrefs({ workoutPlan: btn.dataset.plan });
      renderWorkoutBars(-1);
    });
  });
  $('inWorkoutPlan').addEventListener('input', () => {
    saveUiPrefs({ workoutPlan: $('inWorkoutPlan').value });
    renderWorkoutBars(-1);
  });
  if ($('chkWkBeep')) {
    $('chkWkBeep').addEventListener('change', () => saveUiPrefs({ wkBeep: $('chkWkBeep').checked }));
  }
  $('btnImportZwo').addEventListener('click', () => $('inZwoFile').click());
  $('inZwoFile').addEventListener('change', async (e) => {
    const file = e.target.files && e.target.files[0];
    e.target.value = '';
    if (!file) return;
    try {
      const parsed = parseZwoXml(await file.text(), ftpWatts);
      if (!parsed.steps.length) throw new Error('未识别到有效训练段落');
      const planStr = parsed.steps.map((s) => `${s.watts} ${s.sec}`).join(', ');
      $('inWorkoutPlan').value = planStr;
      saveUiPrefs({ workoutPlan: planStr });
      renderWorkoutBars(-1);
      toast(`已导入「${parsed.name}」(${parsed.steps.length} 段，基于 FTP ${ftpWatts}W)`);
    } catch (err) {
      toast('导入 .zwo 失败: ' + err.message);
    }
  });
  $('btnWkStart').addEventListener('click', startWorkout);
  $('btnWkStop').addEventListener('click', () => stopWorkout(true));

  document.querySelectorAll('.step-erg').forEach((btn) => {
    btn.addEventListener('click', () => {
      const next = Math.max(0, Math.min(2000, Number($('inManErg').value) + Number(btn.dataset.d)));
      $('inManErg').value = next;
      $('lblManErg').textContent = `${next} W`;
      if ($('chkInstantManual').checked) sendErgCurrent();
    });
  });
  document.querySelectorAll('.set-erg').forEach((btn) => {
    btn.addEventListener('click', () => {
      $('inManErg').value = btn.dataset.w;
      $('lblManErg').textContent = `${btn.dataset.w} W`;
      if ($('chkInstantManual').checked) sendErgCurrent();
    });
  });
  $('btnSendErg').addEventListener('click', sendErgCurrent);

  document.querySelectorAll('.step-grade').forEach((btn) => {
    btn.addEventListener('click', () => {
      const d = Number(btn.dataset.d);
      const next = d === 0 ? 0 : Math.max(-2000, Math.min(2000, Number($('inManGrade').value) + d));
      $('inManGrade').value = next;
      $('lblManGrade').textContent = `${(next / 100).toFixed(2)} %`;
      if ($('chkInstantManual').checked) sendSimCurrent();
    });
  });
  $('btnSendSim').addEventListener('click', sendSimCurrent);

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
    stopWorkout(false);
    cfg.ctrlMode = 0;
    if ($('chkCtrlLocked')) $('chkCtrlLocked').checked = false;
    renderCtrlPrioList(lastState);
    writeConfig();
  });

  $('btnReplayLog').addEventListener('click', () => sendCmd([0x06], '正在拉取板卡历史日志'));
  $('btnFlashInfo').addEventListener('click', () => sendCmd([0x20], '已请求刷新板载日志状态'));
  $('btnFlashDump').addEventListener('click', () => {
    const val = $('selFlashScope').value;
    if (val === '0') sendCmd([0x22, 0], '正在拉取最近一次日志...');
    else if (val === 'all') sendCmd([0x22, 1], '正在拉取全部板载日志...');
    else {
      const m = Math.max(1, Math.min(10080, Number(val) || 60));
      sendCmd([0x22, 2, m & 0xff, (m >> 8) & 0xff], `正在拉取最近 ${m} 分钟日志...`);
    }
  });
  $('btnFlashAbort').addEventListener('click', () => {
    flashDump = null;
    $('btnFlashAbort').disabled = true;
    sendCmd([0x23], '已取消拉取');
  });
  $('btnFlashSaveCsv').addEventListener('click', () => {
    if (!flashDecoded) return;
    downloadFile(`xxpro-flash-ride-${Date.now()}.csv`, '\ufeff' + flashRecordsToCsv(flashDecoded), 'text/csv;charset=utf-8');
    toast('已下载骑行 CSV');
  });
  $('btnFlashSaveTxt').addEventListener('click', () => {
    if (!flashDecoded) return;
    downloadFile(`xxpro-flash-events-${Date.now()}.txt`, flashRecordsToText(flashDecoded), 'text/plain;charset=utf-8');
    toast('已下载事件日志');
  });
  $('btnFlashClear').addEventListener('click', () => {
    if (confirm('确认清空板载 2 MB Flash 日志分区？此操作不可恢复。')) {
      sendCmd([0x24], '正在清空板载日志...');
    }
  });
  $('btnScanBle').addEventListener('click', () => {
    scannedDevices.length = 0;
    renderScanList();
    sendCmd([0x07], '正在扫描附近蓝牙设备 (5秒)...');
  });
  $('btnQaExportMd').addEventListener('click', () => {
    const md = buildAcceptanceMarkdown(QA_ITEMS, loadQaRecords(), lastState, cfg);
    downloadFile(`xxpro-acceptance-${Date.now()}.md`, md, 'text/markdown;charset=utf-8');
    toast('已导出 Markdown 实机验收报告');
  });
  $('btnQaReset').addEventListener('click', () => {
    if (confirm('确认清空全部实机验收记录？')) {
      saveQaRecords({});
      renderQaList();
      toast('验收记录已清空');
    }
  });
  $('logFilter').addEventListener('input', rerenderLogs);
  $('btnPauseLog').addEventListener('click', () => {
    logPaused = !logPaused;
    $('btnPauseLog').textContent = logPaused ? '继续滚动' : '暂停滚动';
  });
  $('btnClearLog').addEventListener('click', () => { logs.length = 0; $('logBox').innerHTML = ''; });
  $('btnExportJson').addEventListener('click', () => {
    const payload = {
      exportedAt: new Date().toISOString(),
      config: cfg,
      session: session.snapshot(),
      lastState,
      logs
    };
    downloadFile(`xxpro-log-${Date.now()}.json`, JSON.stringify(payload, null, 2), 'application/json');
    toast('已导出 JSON 日志');
  });
  $('btnExportCsv').addEventListener('click', () => {
    const rows = ['timestamp,tag,message', ...logs.map(formatCsvRow)];
    downloadFile(`xxpro-log-${Date.now()}.csv`, '\ufeff' + rows.join('\n'), 'text/csv;charset=utf-8');
    toast('已导出 CSV 日志');
  });

  $('btnSaveProfile').addEventListener('click', () => {
    const name = $('inProfileName').value.trim();
    if (!name) { toast('请先输入方案名称'); return; }
    readUIToConfig();
    const list = loadUserProfiles();
    list.push({
      id: 'user-' + Date.now(),
      name,
      desc: `模式=${cfg.ctrlMode} 上限=${cfg.powerMax}W/±${(cfg.gradeLimit / 100).toFixed(1)}% 模拟=${cfg.simMode}`,
      patch: { ...cfg }
    });
    saveUserProfiles(list);
    $('inProfileName').value = '';
    renderProfiles();
    toast(`已保存方案「${name}」`);
  });

  renderConfigToUI();
  renderProfiles();
  renderQaList();
  renderWorkoutBars(-1);
  renderSessionUI(null);
  renderHrRecentList();
  drawChart();

  if ('serviceWorker' in navigator && location.protocol.startsWith('http')) {
    navigator.serviceWorker.register('./sw.js').catch(() => {});
  }
}
