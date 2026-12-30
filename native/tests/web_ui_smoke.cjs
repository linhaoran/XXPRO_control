'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = path.resolve(__dirname, '..', '..');
const htmlSrc = fs.readFileSync(path.join(root, 'docs', 'index.html'), 'utf8');
const jsSrc = fs.readFileSync(path.join(root, 'docs', 'app.js'), 'utf8');

// Build lightweight mock DOM covering every id/class/button in index.html
class MockClassList {
  constructor() { this.set = new Set(); }
  add(...xs) { xs.forEach((x) => this.set.add(x)); }
  remove(...xs) { xs.forEach((x) => this.set.delete(x)); }
  toggle(x, force) {
    const on = force !== undefined ? !!force : !this.set.has(x);
    if (on) this.set.add(x); else this.set.delete(x);
    return on;
  }
  contains(x) { return this.set.has(x); }
}

class MockEl {
  constructor(tag, id) {
    this.tagName = tag.toUpperCase();
    this.id = id || '';
    this.value = '';
    this.checked = false;
    this.disabled = false;
    this.open = false;
    this.textContent = '';
    this._innerHTML = '';
    this.className = '';
    this.classList = new MockClassList();
    this.style = {};
    this.dataset = {};
    this.children = [];
    this.listeners = {};
    this.width = 0;
    this.height = 0;
  }
  get innerHTML() { return this._innerHTML; }
  set innerHTML(v) { this._innerHTML = v; if (v === '') this.children = []; }
  get childElementCount() { return this.children.length; }
  get firstChild() { return this.children[0] || { textContent: '' }; }
  get lastChild() { return this.children[this.children.length - 1] || { textContent: '' }; }
  appendChild(c) { this.children.push(c); return c; }
  removeChild(c) { const i = this.children.indexOf(c); if (i >= 0) this.children.splice(i, 1); }
  addEventListener(ev, fn) { (this.listeners[ev] = this.listeners[ev] || []).push(fn); }
  dispatch(ev, obj) {
    for (const fn of this.listeners[ev] || []) fn(obj || { target: this });
  }
  click() { this.dispatch('click'); }
  getBoundingClientRect() { return { width: 400, height: 185 }; }
  getContext() {
    return {
      setTransform() {}, clearRect() {}, beginPath() {}, moveTo() {}, lineTo() {},
      stroke() {}, fillText() {}, save() {}, restore() {}, setLineDash() {}
    };
  }
}

const byId = new Map();
for (const m of htmlSrc.matchAll(/<(\w+)([^>]*?)\bid="([^"]+)"([^>]*)>/g)) {
  const el = new MockEl(m[1], m[3]);
  const attrs = m[2] + ' ' + m[4];
  const valM = attrs.match(/\bvalue="([^"]*)"/);
  if (valM) el.value = valM[1];
  if (/\bchecked\b/.test(attrs)) el.checked = true;
  byId.set(m[3], el);
}

// Mock Web Bluetooth GATT server
const proto = require(path.join(root, 'docs', 'app.js'));
let serverCfg = proto.encodeConfig(proto.defaultConfig());
const writtenCmds = [];
const charListeners = {};

function makeChar(uuid, readFn, writeFn) {
  return {
    uuid,
    async readValue() { return readFn(); },
    async writeValueWithResponse(u8) { writeFn(new Uint8Array(u8)); },
    async startNotifications() {},
    addEventListener(ev, fn) { (charListeners[uuid] = charListeners[uuid] || []).push(fn); }
  };
}

function emitNotify(uuid, bytes) {
  const u8 = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
  for (const fn of charListeners[uuid] || []) fn({ target: { value: dv } });
}

function makeStateBytes(watts, rssi, rtt) {
  const buf = new ArrayBuffer(72);
  const dv = new DataView(buf);
  dv.setUint8(0, 1); dv.setUint8(1, 2);
  dv.setUint8(2, 0xff); dv.setUint8(3, 0xff);
  dv.setUint32(4, 120, true);
  dv.setUint16(8, 3200, true); dv.setUint16(10, 180, true); dv.setInt16(12, watts, true);
  dv.setUint16(14, 3200, true); dv.setUint16(16, 180, true); dv.setInt16(18, watts, true);
  dv.setUint8(20, 145); dv.setUint8(21, 5); dv.setUint16(22, 200, true);
  dv.setUint32(52, 160000, true); dv.setUint32(56, 150000, true);
  dv.setInt8(64, rssi); dv.setInt8(65, -60); dv.setInt8(66, -62);
  dv.setUint8(67, 4); dv.setUint16(68, rtt, true); dv.setUint8(70, 1); dv.setUint8(71, 2);
  return new Uint8Array(buf);
}

const gattChars = {
  'f0debc9a-7856-3412-7856-341278560001': makeChar(
    'f0debc9a-7856-3412-7856-341278560001',
    () => new DataView(makeStateBytes(185, -55, 240).buffer),
    () => {}
  ),
  'f0debc9a-7856-3412-7856-341278560002': makeChar(
    'f0debc9a-7856-3412-7856-341278560002',
    () => new DataView(serverCfg.buffer.slice(0)),
    (u8) => { serverCfg = u8; }
  ),
  'f0debc9a-7856-3412-7856-341278560003': makeChar(
    'f0debc9a-7856-3412-7856-341278560003',
    () => new DataView(new ArrayBuffer(3)),
    (u8) => { writtenCmds.push([...u8]); }
  ),
  'f0debc9a-7856-3412-7856-341278560004': makeChar(
    'f0debc9a-7856-3412-7856-341278560004',
    () => new DataView(new ArrayBuffer(0)),
    () => {}
  )
};

const storage = new Map();
const mockBody = new MockEl('body', 'body');
let requestedFilters = null;

const sandbox = {
  console, setTimeout, clearTimeout, setInterval: () => 1, clearInterval() {},
  TextEncoder, TextDecoder, Uint8Array, ArrayBuffer, DataView, Date, Math, JSON,
  Number, String, Boolean, Array, Object, Promise, Error, RegExp, parseFloat,
  confirm: () => true,
  Blob: class { constructor(parts) { this.parts = parts; } },
  URL: { createObjectURL: () => 'blob:mock', revokeObjectURL() {} },
  location: { protocol: 'https:' },
  localStorage: {
    getItem: (k) => (storage.has(k) ? storage.get(k) : null),
    setItem: (k, v) => storage.set(k, String(v))
  },
  document: {
    body: mockBody,
    getElementById: (id) => byId.get(id) || null,
    querySelectorAll: () => [],
    createElement: (t) => new MockEl(t)
  },
  window: { devicePixelRatio: 1, addEventListener() {} },
  navigator: {
    bluetooth: {
      async requestDevice(opts) {
        requestedFilters = opts;
        return {
          name: 'XXPRO-CFG',
          addEventListener() {},
          gatt: {
            connected: true,
            async connect() {
              return {
                async getPrimaryService() {
                  return { async getCharacteristic(u) { return gattChars[u]; } };
                }
              };
            },
            disconnect() {}
          }
        };
      }
    }
  }
};

vm.runInNewContext(jsSrc, sandbox);

(async () => {
  // 1. Connect BLE & verify initial read + auto CMD 0x06 history replay + 0x21 time sync + 0x20 log info
  byId.get('btnConnect').click();
  await new Promise((r) => setTimeout(r, 40));
  assert.strictEqual(requestedFilters.filters[0].services[0], 'f0debc9a-7856-3412-7856-341278560000');
  assert.strictEqual(byId.get('mOutWatts').textContent, 185);
  assert(byId.get('stRssiTrainer').textContent.includes('-55 dBm'));
  assert.strictEqual(byId.get('ssRtt').textContent, '240 ms');
  assert.deepStrictEqual(writtenCmds[0], [0x06]);
  assert.strictEqual(writtenCmds[1][0], 0x21);
  assert.strictEqual(writtenCmds[1].length, 5);
  assert.deepStrictEqual(writtenCmds[2], [0x20]);

  // 1b. Emit Flash log info response & chunked binary dump over ADMIN_LOG
  const infoRsp = new Uint8Array(15);
  const infoDv = new DataView(infoRsp.buffer);
  infoDv.setUint8(0, 0x80); infoDv.setUint8(1, 0x20); infoDv.setUint8(2, 0);
  infoDv.setUint16(3, 5, true); infoDv.setUint16(5, 512, true);
  infoDv.setUint32(7, 19200, true); infoDv.setUint32(11, 3, true);
  emitNotify('f0debc9a-7856-3412-7856-341278560003', infoRsp);
  assert(byId.get('flashLogMeta').textContent.includes('boot #3'));

  byId.get('selFlashScope').value = '0';
  byId.get('btnFlashDump').click();
  await new Promise((r) => setTimeout(r, 20));
  assert.deepStrictEqual(writtenCmds[3], [0x22, 0]);
  const smPayload = new Uint8Array(20);
  smPayload[0] = 0x01; smPayload[1] = 18;
  const smDv = new DataView(smPayload.buffer, 2, 18);
  smDv.setUint32(0, 42, true); smDv.setUint16(4, 3000, true); smDv.setUint16(6, 180, true);
  smDv.setInt16(8, 190, true); smDv.setInt16(10, 195, true); smDv.setUint16(12, 200, true);
  smDv.setInt16(14, 0, true); smDv.setUint8(16, 144); smDv.setUint8(17, 0x0F);
  const hdrPkt = new Uint8Array(14);
  const hdrDv = new DataView(hdrPkt.buffer);
  hdrDv.setUint8(0, 0xFF); hdrDv.setUint8(1, 0x01);
  hdrDv.setUint32(2, smPayload.length, true); hdrDv.setUint32(6, 1, true); hdrDv.setUint32(10, 3, true);
  emitNotify('f0debc9a-7856-3412-7856-341278560004', hdrPkt);
  const dataPkt = new Uint8Array(4 + smPayload.length);
  dataPkt[0] = 0xFF; dataPkt[1] = 0x02;
  dataPkt.set(smPayload, 4);
  emitNotify('f0debc9a-7856-3412-7856-341278560004', dataPkt);
  const endPkt = new Uint8Array(10);
  const endDv = new DataView(endPkt.buffer);
  endDv.setUint8(0, 0xFF); endDv.setUint8(1, 0x03);
  endDv.setUint32(2, smPayload.length, true);
  endDv.setUint32(6, proto.crc32(smPayload), true);
  emitNotify('f0debc9a-7856-3412-7856-341278560004', endPkt);
  assert(byId.get('flashLogMeta').textContent.includes('1 秒采样'));
  assert.strictEqual(byId.get('btnFlashSaveCsv').disabled, false);

  // 2. Trigger BLE scan (CMD 0x07) and emit discovered FTMS device over ADMIN_LOG
  byId.get('btnScanBle').click();
  await new Promise((r) => setTimeout(r, 20));
  assert.deepStrictEqual(writtenCmds[4], [0x07]);
  emitNotify('f0debc9a-7856-3412-7856-341278560004', new TextEncoder().encode('SCAN -54 1 Think XX01-1004014'));
  assert.strictEqual(byId.get('scanList').childElementCount, 1);

  // 3. Send manual ERG 210W (CMD 0x11) and Emergency Unload (CMD 0x1F)
  byId.get('inManErg').value = '210';
  byId.get('btnSendErg').click();
  await new Promise((r) => setTimeout(r, 20));
  assert.deepStrictEqual(writtenCmds[5], [0x11, 210, 0]);
  byId.get('btnEmergencyStop').click();
  await new Promise((r) => setTimeout(r, 20));
  assert.deepStrictEqual(writtenCmds[6], [0x1F]);

  // 4. Toggle HUD fullscreen mode
  byId.get('btnHudMode').click();
  assert(mockBody.classList.contains('hud-mode'));
  byId.get('btnHudMode').click();
  assert(!mockBody.classList.contains('hud-mode'));

  // 5. Push live state notification with 250W (owner=3 EP0) and verify DOM + Power Zone updates
  const st250 = makeStateBytes(250, -61, 195);
  st250[27] = 1; // OWNER_EP1 (智骑规范)
  emitNotify('f0debc9a-7856-3412-7856-341278560001', st250);
  assert.strictEqual(byId.get('mOutWatts').textContent, 250);
  assert.strictEqual(byId.get('ssRtt').textContent, '195 ms');
  assert.strictEqual(byId.get('stOwner').textContent, 'EP1 (智骑规范)');
  assert(byId.get('mPowerZone').textContent.includes('Z5'));
  assert(byId.get('wkChart').childElementCount >= 5);
  assert(byId.get('wkMeta').textContent.includes('TSS'));

  // 6. Reset firmware counters button sends CMD 0x08
  byId.get('btnResetCounters').click();
  await new Promise((r) => setTimeout(r, 20));
  assert.deepStrictEqual(writtenCmds[7], [0x08]);

  // 7. Upstream HR scan/select & Downstream HR simulation mutual exclusion
  byId.get('btnScanHr').click();
  await new Promise((r) => setTimeout(r, 20));
  assert.deepStrictEqual(writtenCmds[8], [0x07]);
  emitNotify('f0debc9a-7856-3412-7856-341278560004', new TextEncoder().encode('SCAN -58 2 XOSS-X2PRO'));
  assert.strictEqual(byId.get('hrScanList').childElementCount, 1);
  // Click the select button inside the rendered HR scan item
  byId.get('hrScanList').children[0].children[1].click();
  await new Promise((r) => setTimeout(r, 30));
  assert.strictEqual(byId.get('inHrName').value, 'XOSS-X2PRO');
  assert.strictEqual(byId.get('chkExposeHrs').checked, true);
  assert.strictEqual(byId.get('chkSimHrEnable').checked, false);
  let decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual((decodedCfg.sysFlags & 0x08) !== 0, true);
  assert.strictEqual(decodedCfg.synthHrBpm, 0);
  assert.strictEqual(decodedCfg.hrName, 'XOSS-X2PRO');

  // Turning on HR simulation automatically turns off upstream HR connection
  byId.get('chkSimHrEnable').checked = true;
  byId.get('chkSimHrEnable').dispatch('change');
  await new Promise((r) => setTimeout(r, 30));
  assert.strictEqual(byId.get('chkExposeHrs').checked, false);
  assert.strictEqual(byId.get('inSynthHr').disabled, false);
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual((decodedCfg.sysFlags & 0x08), 0);
  assert(decodedCfg.synthHrBpm >= 50);

  // Turning on upstream HR connection automatically turns off HR simulation
  byId.get('chkExposeHrs').checked = true;
  byId.get('chkExposeHrs').dispatch('change');
  await new Promise((r) => setTimeout(r, 30));
  assert.strictEqual(byId.get('chkSimHrEnable').checked, false);
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual((decodedCfg.sysFlags & 0x08) !== 0, true);
  assert.strictEqual(decodedCfg.synthHrBpm, 0);

  // 8. EP0 custom broadcast name + sticky dirty bar (edit -> dirty -> discard -> edit -> apply)
  assert.strictEqual(byId.get('inEp0Name').value, '');
  assert(byId.get('ep0EffName').textContent.includes('Think XX01-1004014'));
  assert.strictEqual(byId.get('dirtyBar').classList.contains('show'), false);
  byId.get('inEp0Name').value = 'TEMP-UNSAVED';
  byId.get('inEp0Name').dispatch('input');
  assert.strictEqual(byId.get('dirtyBar').classList.contains('show'), true);
  byId.get('btnDiscardCfg').click();
  assert.strictEqual(byId.get('inEp0Name').value, '');
  assert.strictEqual(byId.get('dirtyBar').classList.contains('show'), false);

  byId.get('inEp0Name').value = 'XXPRO-GARMIN';
  byId.get('inEp0Name').dispatch('input');
  assert.strictEqual(byId.get('ep0EffName').textContent, 'XXPRO-GARMIN');
  assert.strictEqual(byId.get('dirtyBar').classList.contains('show'), true);
  byId.get('btnApplyAll').click();
  await new Promise((r) => setTimeout(r, 30));
  assert.strictEqual(byId.get('dirtyBar').classList.contains('show'), false);
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual(decodedCfg.ep0Name, 'XXPRO-GARMIN');
  byId.get('inEp0Name').value = '';
  byId.get('inEp0Name').dispatch('input');
  assert(byId.get('ep0EffName').textContent.includes('Think XX01-1004014'));
  byId.get('btnApplyAll').click();
  await new Promise((r) => setTimeout(r, 30));
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual(decodedCfg.ep0Name, '');

  // 9. v3.9.0 HR Relay dual-channel controls, CMD 0x09 reconnect & unified Status page
  byId.get('chkHrAdvEnable').checked = true;
  byId.get('chkHrFtmsEp0').checked = true;
  byId.get('chkHrFtmsEp1').checked = false;
  byId.get('chkHrPauseZero').checked = true;
  byId.get('inHrAdvName').value = 'XXPRO-HR-1';
  byId.get('btnApplyAll').click();
  await new Promise((r) => setTimeout(r, 30));
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual(decodedCfg.hrOutFlags, 0x0b); // BLE_ADV | FTMS_EP0 | PAUSE_WHEN_ZERO
  assert.strictEqual(decodedCfg.hrAdvName, 'XXPRO-HR-1');

  const st76 = new Uint8Array(76);
  st76.set(makeStateBytes(200, -58, 210), 0);
  st76[72] = 0x01 | 0x04 | 0x08 | 0x10 | 0x20 | 0x40;
  st76[73] = (-60) & 0xff;
  st76[74] = 148;
  st76[75] = (-64) & 0xff;
  emitNotify('f0debc9a-7856-3412-7856-341278560001', st76);
  assert.strictEqual(byId.get('dnEp3Name').textContent, 'XXPRO-HR-1');
  assert(byId.get('dnEp3Bpm').textContent.includes('148'));
  assert(byId.get('dnEp3Rssi').textContent.includes('-64 dBm'));
  assert(byId.get('upHrBpm').textContent.includes('148'));
  assert(byId.get('dnEp0Hr').textContent.includes('148'));
  assert(byId.get('dnEp1Hr').textContent.includes('关闭'));

  const cmdCountBefore = writtenCmds.length;
  byId.get('btnStatusReconnectHr').click();
  await new Promise((r) => setTimeout(r, 20));
  assert.deepStrictEqual(writtenCmds[cmdCountBefore], [0x09]);

  // 10. Channel 2 status card, auto-check channel 1, and auto-switch synthetic mode on offline allow
  assert.strictEqual(byId.get('dnCh2Badge').textContent, '透传中');
  assert(byId.get('dnCh2Ep0').textContent.includes('148'));
  assert.strictEqual(byId.get('dnCh2Ep1').textContent, '关闭');
  assert.strictEqual(byId.get('dnCh2Ep3Link').textContent, '已联动开启');

  byId.get('chkHrAdvEnable').checked = false;
  byId.get('chkHrFtmsEp1').checked = true;
  byId.get('chkHrFtmsEp1').dispatch('change');
  assert.strictEqual(byId.get('chkHrAdvEnable').checked, true);

  byId.get('chkOfflineAllow').checked = true;
  byId.get('chkOfflineAllow').dispatch('change');
  byId.get('btnApplyAll').click();
  await new Promise((r) => setTimeout(r, 30));
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual(decodedCfg.simMode, 2);

  // 11. v3.9.3 Recent 3 HR history log parsing & UI rendering
  emitNotify('f0debc9a-7856-3412-7856-341278560004', new TextEncoder().encode('HR HIST Forerunner|Polar-H10|Magene-H64'));
  assert.strictEqual(byId.get('hrRecentList').childElementCount, 3);
  assert(byId.get('hrRecentList').children[0].textContent.includes('Forerunner'));

  // 12. v3.9.4 Local UI prefs persistence (sim HR value saved while switch stays OFF, scan filters, beep, workout plan)
  byId.get('inSynthHr').value = '168';
  byId.get('inSynthHr').dispatch('input');
  let prefs = JSON.parse(storage.get('xxpro_ui_prefs_v1'));
  assert.strictEqual(prefs.simHrVal, 168);

  // Turning sim HR switch OFF via config refresh (synthHrBpm=0) keeps saved bpm 168 in slider
  const offCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  offCfg.synthHrBpm = 0;
  serverCfg = proto.encodeConfig(offCfg);
  byId.get('chkSimHrEnable').checked = false;
  byId.get('chkSimHrEnable').dispatch('change');
  await new Promise((r) => setTimeout(r, 30));
  assert.strictEqual(byId.get('chkSimHrEnable').checked, false);
  assert.strictEqual(Number(byId.get('inSynthHr').value), 168);

  // Simulate fresh reload with synthHrBpm=0 and verify restored slider value & UI prefs
  byId.get('chkScanFtmsOnly').checked = false;
  byId.get('chkScanFtmsOnly').dispatch('change');
  byId.get('chkScanHrsOnly').checked = false;
  byId.get('chkScanHrsOnly').dispatch('change');
  byId.get('chkWkBeep').checked = false;
  byId.get('chkWkBeep').dispatch('change');
  byId.get('inWorkoutPlan').value = '120 60, 200 120';
  byId.get('inWorkoutPlan').dispatch('input');
  prefs = JSON.parse(storage.get('xxpro_ui_prefs_v1'));
  assert.strictEqual(prefs.scanFtmsOnly, false);
  assert.strictEqual(prefs.scanHrsOnly, false);
  assert.strictEqual(prefs.wkBeep, false);
  assert.strictEqual(prefs.workoutPlan, '120 60, 200 120');

  // Re-run script in fresh sandbox sharing same storage to confirm reload restoration
  byId.get('chkScanFtmsOnly').checked = true;
  byId.get('chkScanHrsOnly').checked = true;
  byId.get('chkWkBeep').checked = true;
  byId.get('inWorkoutPlan').value = '';
  byId.get('inSynthHr').value = '140';
  const freshSandbox = { ...sandbox };
  vm.runInNewContext(jsSrc, freshSandbox);
  assert.strictEqual(byId.get('chkScanFtmsOnly').checked, false);
  assert.strictEqual(byId.get('chkScanHrsOnly').checked, false);
  assert.strictEqual(byId.get('chkWkBeep').checked, false);
  assert.strictEqual(byId.get('inWorkoutPlan').value, '120 60, 200 120');
  assert.strictEqual(byId.get('chkSimHrEnable').checked, false);
  assert.strictEqual(Number(byId.get('inSynthHr').value), 168);

  // 13. v3.10.0 EP4 Tacx status rendering (82B state) & model preset switching
  const st82 = new Uint8Array(82);
  st82.set(st76);
  st82[76] = 0x01 | 0x02 | 0x08;
  st82[77] = (-62) & 0xff;
  new DataView(st82.buffer).setUint32(78, 321, true);
  byId.get('chkEp4Enable').checked = true;
  byId.get('chkEp4Enable').dispatch('change');
  byId.get('inTacxModel').value = '2';
  byId.get('inTacxModel').dispatch('change');
  assert.strictEqual(byId.get('inTacxName').value, 'Tacx Neo 3M 04014');
  byId.get('btnApplyAll').click();
  await new Promise((r) => setTimeout(r, 30));
  emitNotify('f0debc9a-7856-3412-7856-341278560001', st82);
  assert.strictEqual(byId.get('dnEp4Badge').textContent, '推送中');
  assert.strictEqual(byId.get('dnEp4Tx').textContent, '321');
  assert(byId.get('dnEp4Name').textContent.includes('T8000'));
  assert(byId.get('dnEp4Rssi').textContent.includes('-62 dBm'));

  // 14. v3.10.1 Draggable priority list rendered (3 rows) & lock toggle updates config
  assert.strictEqual(byId.get('ctrlPrioList').childElementCount, 3);
  byId.get('chkCtrlLocked').checked = true;
  byId.get('chkCtrlLocked').dispatch('change');
  byId.get('btnApplyAll').click();
  await new Promise((r) => setTimeout(r, 30));
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual(decodedCfg.ctrlMode, 3);

  // 15. HR source <-> Channel 1/2 coupling & disable-when-both-off
  byId.get('chkExposeHrs').checked = true;
  byId.get('chkExposeHrs').dispatch('change');
  await new Promise((r) => setTimeout(r, 30));
  assert.strictEqual(byId.get('chkSimHrEnable').checked, false);
  assert.strictEqual(byId.get('chkHrAdvEnable').disabled, false);
  assert.strictEqual(byId.get('hrChannelsGrid').classList.contains('is-disabled'), false);
  byId.get('chkHrAdvEnable').checked = true;
  byId.get('chkHrFtmsEp0').checked = true;
  byId.get('chkHrFtmsEp1').checked = true;
  // Turn off the only active HR source -> both off -> channels auto-uncheck, disabled & dimmed, written as 0
  byId.get('chkExposeHrs').checked = false;
  byId.get('chkExposeHrs').dispatch('change');
  await new Promise((r) => setTimeout(r, 30));
  assert.strictEqual(byId.get('chkHrAdvEnable').checked, false);
  assert.strictEqual(byId.get('chkHrFtmsEp0').checked, false);
  assert.strictEqual(byId.get('chkHrFtmsEp1').checked, false);
  assert.strictEqual(byId.get('chkHrAdvEnable').disabled, true);
  assert.strictEqual(byId.get('chkHrFtmsEp0').disabled, true);
  assert.strictEqual(byId.get('chkHrFtmsEp1').disabled, true);
  assert.strictEqual(byId.get('hrChannelsGrid').classList.contains('is-disabled'), true);
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual(decodedCfg.hrOutFlags & 0x07, 0);
  // Turn on simulated HR -> channels re-enabled while upstream stays off
  byId.get('chkSimHrEnable').checked = true;
  byId.get('chkSimHrEnable').dispatch('change');
  await new Promise((r) => setTimeout(r, 30));
  assert.strictEqual(byId.get('chkExposeHrs').checked, false);
  assert.strictEqual(byId.get('chkHrAdvEnable').disabled, false);
  assert.strictEqual(byId.get('chkHrTacx').disabled, false);
  assert.strictEqual(byId.get('hrChannelsGrid').classList.contains('is-disabled'), false);
  // EP3 Tacx embedded HR toggle persists TACX_FLAG_EMBED_HR and clears when both HR sources turn off
  byId.get('chkHrTacx').checked = true;
  byId.get('chkHrTacx').dispatch('change');
  byId.get('btnApplyAll').click();
  await new Promise((r) => setTimeout(r, 30));
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual((decodedCfg.tacxFlags & 0x02) !== 0, true);
  byId.get('chkSimHrEnable').checked = false;
  byId.get('chkSimHrEnable').dispatch('change');
  await new Promise((r) => setTimeout(r, 30));
  assert.strictEqual(byId.get('chkHrTacx').checked, false);
  assert.strictEqual(byId.get('chkHrTacx').disabled, true);
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual(decodedCfg.tacxFlags & 0x02, 0);

  // 16. ESP32-C3 4-endpoint concurrent slot warning
  byId.get('chkEp0Enable').checked = true;
  byId.get('chkEp1Enable').checked = true;
  byId.get('chkEp4Enable').checked = true;
  byId.get('chkSimHrEnable').checked = true;
  byId.get('chkSimHrEnable').dispatch('change');
  byId.get('chkHrAdvEnable').checked = true;
  byId.get('chkHrAdvEnable').dispatch('change');
  assert.strictEqual(byId.get('epSlotWarn').style.display, 'block');
  byId.get('chkEp1Enable').checked = false;
  byId.get('chkEp1Enable').dispatch('change');
  assert.strictEqual(byId.get('epSlotWarn').style.display, 'none');

  // 17. v3.10.3/v3.10.4 Debug log mode toggle, badges & SYS_FLAG_DEBUG_LOG (0x40) persistence
  assert.strictEqual(byId.get('chkDebugLog').checked, false);
  assert.strictEqual(byId.get('debugModeBadge').textContent, '仅控阻端');
  assert.strictEqual(byId.get('topDebugBadge').style.display, 'none');
  byId.get('chkDebugLog').checked = true;
  byId.get('chkDebugLog').dispatch('change');
  assert.strictEqual(byId.get('debugModeBadge').textContent, 'Debug 全量');
  assert.strictEqual(byId.get('topDebugBadge').style.display, 'inline-flex');
  byId.get('btnApplyAll').click();
  await new Promise((r) => setTimeout(r, 30));
  decodedCfg = proto.decodeConfig(new DataView(serverCfg.buffer.slice(0)));
  assert.strictEqual((decodedCfg.sysFlags & proto.SYS_FLAG_DEBUG_LOG) !== 0, true);
  byId.get('chkDebugLog').checked = false;
  byId.get('chkDebugLog').dispatch('change');
  assert.strictEqual(byId.get('debugModeBadge').textContent, '仅控阻端');
  assert.strictEqual(byId.get('topDebugBadge').style.display, 'none');

  console.log('PASS: web_ui_smoke.cjs (E2E mock WebBLE connect, 82B state w/ EP0-EP4, priority list + lock, Status page, HR relay auto-link, MRU HR history, offline->synth, UI prefs persistence, CMD 0x06-0x09/0x11/0x1F/0x20-0x22, HUD, Zones, TSS)');
})().catch((e) => {
  console.error(e);
  process.exit(1);
});
