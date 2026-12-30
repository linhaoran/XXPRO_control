'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..', '..');
const app = require(path.join(root, 'docs', 'app.js'));
const ctrlH = fs.readFileSync(path.join(root, 'native', 'main', 'control.h'), 'utf8');

// 1. Verify C header constants match JS codec constants
function parseDefine(name) {
  const m = ctrlH.match(new RegExp(`#define\\s+${name}\\s+(\\d+)`));
  assert(m, `Missing #define ${name} in control.h`);
  return Number(m[1]);
}
assert.strictEqual(app.STATE_LEN, parseDefine('ADMIN_STATE_LEN'), 'STATE_LEN mismatch');
assert.strictEqual(app.CFG_LEN, parseDefine('ADMIN_CONFIG_LEN'), 'CFG_LEN mismatch');

// 2. Verify manifest.json is valid PWA manifest & every $('id') in app.js exists in index.html
const manifest = JSON.parse(fs.readFileSync(path.join(root, 'docs', 'manifest.json'), 'utf8'));
assert(manifest.name && manifest.start_url === './index.html' && Array.isArray(manifest.icons));

const htmlSrc = fs.readFileSync(path.join(root, 'docs', 'index.html'), 'utf8');
const jsSrc = fs.readFileSync(path.join(root, 'docs', 'app.js'), 'utf8');
const htmlIds = new Set([...htmlSrc.matchAll(/\bid="([^"]+)"/g)].map((m) => m[1]));
for (const m of jsSrc.matchAll(/\$\('([^']+)'\)/g)) {
  assert(htmlIds.has(m[1]), `Missing HTML id="${m[1]}" referenced by app.js`);
}
for (const m of jsSrc.matchAll(/data-tab="([^"]+)"/g)) {
  assert(htmlIds.has('tab-' + m[1]), `Missing tab panel id="tab-${m[1]}"`);
}

// 3. Config binary codec round-trip (defaults + extreme values)
const def = app.defaultConfig();
assert.strictEqual(def.hrOutFlags, app.HR_OUT_PAUSE_WHEN_ZERO);
const defBytes = app.encodeConfig(def);
assert.strictEqual(defBytes.length, app.CFG_LEN);
assert.deepStrictEqual(app.decodeConfig(new DataView(defBytes.buffer)), def);

const custom = {
  ctrlMode: 0,
  limitAction: 1,
  sysFlags: 0x7f,
  powerMax: 1850,
  gradeLimit: 1500,
  staleTimeoutMs: 12000,
  ledLevel: 255,
  simMode: 2,
  simScope: 2,
  simFlags: 0x0f,
  synthPowerW: 345,
  synthCadenceRpm: 102,
  synthSpeed100: 4125,
  synthHrBpm: 168,
  powerSmoothS: 3,
  powerScalePct: 135,
  powerOffsetW: -45,
  cadenceScalePct: 95,
  speedScalePct: 108,
  trainerName: 'Think XX01-9999999',
  ctrlName: 'XXPRO-CUSTOM-1',
  hrName: 'XOSS-X2PRO*',
  ep0Name: 'XXPRO-GARMIN',
  hrOutFlags: 0x0f,
  hrAdvName: 'MY-HR-BELT',
  tacxFlags: 0x01,
  tacxModel: 1,
  tacxName: 'Tacx Flux 2 12345',
  ctrlPrio: [3, 1, 2]
};
const cBytes = app.encodeConfig(custom);
assert.deepStrictEqual(app.decodeConfig(new DataView(cBytes.buffer)), custom);
// Backward compatibility: 100B v3.8.0-3.8.2 config decodes with empty ep0Name & auto-mapped channel 2
const old100 = app.decodeConfig(new DataView(cBytes.buffer.slice(0, 100)));
assert.strictEqual(old100.hrName, 'XOSS-X2PRO*');
assert.strictEqual(old100.ep0Name, '');
assert.strictEqual(old100.hrOutFlags, app.HR_OUT_FTMS_EP0 | app.HR_OUT_FTMS_EP1);
assert.strictEqual(old100.hrAdvName, 'XXPRO-HR');
assert.strictEqual(old100.tacxFlags, 0);
assert.strictEqual(old100.tacxModel, 0);
assert.strictEqual(old100.tacxName, 'Tacx Neo 2T 04014');
assert.deepStrictEqual(old100.ctrlPrio, [2, 3, 1]);
// Backward compatibility: 124B v3.8.3 config preserves ep0Name & defaults hrAdvName
const old124 = app.decodeConfig(new DataView(cBytes.buffer.slice(0, 124)));
assert.strictEqual(old124.ep0Name, 'XXPRO-GARMIN');
assert.strictEqual(old124.hrAdvName, 'XXPRO-HR');
// Backward compatibility: 144B v3.9.x config preserves hrAdvName & defaults Tacx EP3
const old144 = app.decodeConfig(new DataView(cBytes.buffer.slice(0, 144)));
assert.strictEqual(old144.hrAdvName, 'MY-HR-BELT');
assert.strictEqual(old144.tacxFlags, 0);
assert.strictEqual(old144.tacxName, 'Tacx Neo 2T 04014');
// Backward compatibility: 166B v3.10.0 config preserves tacxName & defaults ctrlPrio
const old166 = app.decodeConfig(new DataView(cBytes.buffer.slice(0, 166)));
assert.strictEqual(old166.tacxName, 'Tacx Flux 2 12345');
assert.deepStrictEqual(old166.ctrlPrio, [2, 3, 1]);
// Priority sanitizer & resolveCtrlOwner
assert.deepStrictEqual(app.sanitizeCtrlPrio([2, 2, 1]), [2, 3, 1]);
assert.strictEqual(app.resolveCtrlOwner(
  { ...custom, ctrlMode: 0, simMode: 0, ctrlPrio: [3, 2, 1], sysFlags: 0, tacxFlags: 1 },
  { ep0Conn: true, ep1Conn: true, ep4Conn: true, trainerLive: true }
), 3);
assert.strictEqual(app.resolveCtrlOwner(
  { ...custom, ctrlMode: 0, simMode: 2, ctrlPrio: [3, 2, 1], sysFlags: 0, tacxFlags: 1 },
  { ep0Conn: true, ep1Conn: true, ep4Conn: true, trainerLive: true }
), 4);
assert.strictEqual(app.resolveCtrlOwner(
  { ...custom, ctrlMode: 3, simMode: 0, ctrlPrio: [3, 2, 1], sysFlags: 0, tacxFlags: 1 },
  { ep0Conn: true, ep1Conn: true, ep4Conn: true, trainerLive: true }
), 0);
// Wrong protocol version rejected
cBytes[0] = 99;
assert.strictEqual(app.decodeConfig(new DataView(cBytes.buffer)), null);

// 4. State binary codec: v3.1 (64B backward compatibility) & v3.2 (68B with RSSI + fwMinor)
const buf64 = new ArrayBuffer(64);
const dv64 = new DataView(buf64);
dv64.setUint8(0, 1);
dv64.setUint8(1, 1); // S3
dv64.setUint8(2, 0b11111011);
dv64.setUint8(3, 0b01111010);
dv64.setUint32(4, 3661, true);
dv64.setInt16(12, 220, true);
dv64.setInt16(18, 264, true);
dv64.setUint8(20, 152);
dv64.setUint8(21, 17);
dv64.setInt16(24, -250, true);
dv64.setUint32(52, 180000, true);
const st64 = app.decodeState(dv64);
assert.strictEqual(st64.chip, 1);
assert.strictEqual(st64.trainerRssi, -127);
assert.strictEqual(st64.fwMinor, 1);
assert.strictEqual(st64.activeGrade100, -250);
assert.strictEqual(st64.webManual, true);

const buf68 = new ArrayBuffer(68);
new Uint8Array(buf68).set(new Uint8Array(buf64));
const dv68 = new DataView(buf68);
dv68.setInt8(64, -57);
dv68.setInt8(65, -71);
dv68.setInt8(66, -86);
dv68.setUint8(67, 2);
const st68 = app.decodeState(dv68);
assert.strictEqual(st68.trainerRssi, -57);
assert.strictEqual(st68.ep0Rssi, -71);
assert.strictEqual(st68.ep1Rssi, -86);
assert.strictEqual(st68.fwMinor, 2);

const buf72 = new ArrayBuffer(72);
new Uint8Array(buf72).set(new Uint8Array(buf68));
const dv72 = new DataView(buf72);
dv72.setUint8(3, 0xff); // cpsSub bit 7
dv72.setUint8(67, 3);
dv72.setUint16(68, 285, true); // RTT 285ms
dv72.setUint8(70, 6); // Task WDT reset
dv72.setUint8(71, 4); // 4 button events
const st72 = app.decodeState(dv72);
assert.strictEqual(st72.cpsSub, true);
assert.strictEqual(st72.fwMinor, 3);
assert.strictEqual(st72.lastCtrlRttMs, 285);
assert.strictEqual(st72.resetReason, 6);
assert.strictEqual(st72.btnEvents, 4);

const buf76 = new ArrayBuffer(76);
new Uint8Array(buf76).set(new Uint8Array(buf72));
const dv76 = new DataView(buf76);
dv76.setUint8(72, 0x01 | 0x04 | 0x08 | 0x10 | 0x20 | 0x40 | 0x80); // hrLive + ep3 + ep0/1 adv + hrStale
dv76.setInt8(73, -59);
dv76.setUint8(74, 146);
dv76.setInt8(75, -63);
const st76 = app.decodeState(dv76);
assert.strictEqual(st76.hrLive, true);
assert.strictEqual(st76.hrJoining, false);
assert.strictEqual(st76.ep3Adv, true);
assert.strictEqual(st76.ep3Conn, true);
assert.strictEqual(st76.ep3Sub, true);
assert.strictEqual(st76.ep0Adv, true);
assert.strictEqual(st76.ep1Adv, true);
assert.strictEqual(st76.hrStale, true);
assert.strictEqual(st76.hrRssi, -59);
assert.strictEqual(st76.rawHrBpm, 146);
assert.strictEqual(st76.ep3Rssi, -63);

const buf82 = new ArrayBuffer(82);
new Uint8Array(buf82).set(new Uint8Array(buf76));
const dv82 = new DataView(buf82);
dv82.setUint8(76, 0x01 | 0x02 | 0x08); // ep4Adv + ep4Conn + ep4FecSub
dv82.setInt8(77, -61);
dv82.setUint32(78, 1234, true);
const st82 = app.decodeState(dv82);
assert.strictEqual(st82.ep4Adv, true);
assert.strictEqual(st82.ep4Conn, true);
assert.strictEqual(st82.ep4Sub, false);
assert.strictEqual(st82.ep4FecSub, true);
assert.strictEqual(st82.ep4Rssi, -61);
assert.strictEqual(st82.txEp4, 1234);

// 5. Workout plan parser & Ride Session NP/kJ/distance tracker
const wk = app.parseWorkoutPlan('100 20, 180x30; 240*15\n9999 2');
assert.strictEqual(wk.length, 4);
assert.deepStrictEqual(wk[0], { watts: 100, sec: 20 });
assert.deepStrictEqual(wk[1], { watts: 180, sec: 30 });
assert.deepStrictEqual(wk[3], { watts: 2000, sec: 5 });

const sess = app.createSessionTracker();
sess.setActive(true);
for (let s = 0; s <= 60; s++) {
  sess.push({ outWatts: 200, outRpm2: 180, outSpeed100: 3600, outHr: 148 }, 100000 + s * 1000);
}
const snap = sess.snapshot();
assert.strictEqual(snap.elapsedS, 60);
assert.strictEqual(snap.avgW, 200);
assert.strictEqual(snap.maxW, 200);
assert.strictEqual(snap.np, 200);
assert(Math.abs(snap.workKj - 12.0) < 0.01);
assert.strictEqual(snap.avgCad, 90);
assert(Math.abs(snap.distKm - 0.60) < 0.01);
assert.strictEqual(snap.sampleRows, 60);
const rideCsv = sess.toCsv().trim().split('\n');
assert.strictEqual(rideCsv.length, 61);
assert(rideCsv[0].includes('time_s,raw_w,out_w'));

// 5a. Standard Garmin TCX export, FTP Power Zones & ZWO XML workout importer
const tcx = sess.toTcx('XX PRO Test');
assert(tcx.includes('<TrainingCenterDatabase') && tcx.includes('<Activity Sport="Biking">'));
assert(tcx.includes('<Watts>200</Watts>') && tcx.includes('<Cadence>90</Cadence>') && tcx.includes('<Value>148</Value>'));
assert.strictEqual(app.getPowerZone(100, 200).zone, 1);
assert.strictEqual(app.getPowerZone(180, 200).zone, 3);
assert.strictEqual(app.getPowerZone(200, 200).zone, 4);
assert.strictEqual(app.getPowerZone(320, 200).zone, 7);

const zwo = app.parseZwoXml(`
  <workout_file>
    <name>SweetSpot 2x</name>
    <workout>
      <Warmup Duration="30" PowerLow="0.5" PowerHigh="0.8"/>
      <IntervalsT Repeat="2" OnDuration="60" OffDuration="30" OnPower="0.9" OffPower="0.5"/>
      <SteadyState Duration="45" Power="0.75"/>
      <Cooldown Duration="30" PowerLow="0.6" PowerHigh="0.4"/>
    </workout>
  </workout_file>`, 200);
assert.strictEqual(zwo.name, 'SweetSpot 2x');
assert.strictEqual(zwo.steps.length, 3 + 4 + 1 + 3);
assert.deepStrictEqual(zwo.steps[0], { watts: 100, sec: 10 });
assert.deepStrictEqual(zwo.steps[3], { watts: 180, sec: 60 });
assert.deepStrictEqual(zwo.steps[7], { watts: 150, sec: 45 });

// 5a2. Workout IF/TSS/kJ metrics calculator
const wm = app.calcWorkoutMetrics([{ watts: 200, sec: 1800 }, { watts: 200, sec: 1800 }], 200);
assert.strictEqual(wm.totalSec, 3600);
assert.strictEqual(wm.avgW, 200);
assert.strictEqual(wm.np, 200);
assert.strictEqual(wm.ifactor, 1);
assert.strictEqual(wm.tss, 100);
assert.strictEqual(wm.workKj, 720);

// 5b. BLE scan line parser, wildcard matcher & Markdown acceptance report
assert.deepStrictEqual(app.parseScanLine('SCAN -56 1 Think XX01-1004014'), { rssi: -56, hasFtms: true, hasHrs: false, name: 'Think XX01-1004014' });
assert.deepStrictEqual(app.parseScanLine('SCAN -58 2 XOSS-X2PRO'), { rssi: -58, hasFtms: false, hasHrs: true, name: 'XOSS-X2PRO' });
assert.deepStrictEqual(app.parseScanLine('SCAN -62 3 DualDev'), { rssi: -62, hasFtms: true, hasHrs: true, name: 'DualDev' });
assert.deepStrictEqual(app.parseScanLine('SCAN -70 0 Forerunner 255'), { rssi: -70, hasFtms: false, hasHrs: false, name: 'Forerunner 255' });
assert.strictEqual(app.parseScanLine('SCAN DONE 2'), null);
assert.strictEqual(app.wildcardMatch('', 'Think XX01-1004014'), true);
assert.strictEqual(app.wildcardMatch('think*', 'Think XX01-1004014'), true);
assert.strictEqual(app.wildcardMatch('*xx01-10040??', 'Think XX01-1004014'), true);
assert.strictEqual(app.wildcardMatch('*kickr*', 'Think XX01-1004014'), false);
const md = app.buildAcceptanceMarkdown(
  [{ id: 'QA-01', title: '连接测试' }],
  { 'QA-01': { status: 'pass', note: '正常', snap: 'heap=160K' } },
  st72, custom
);
assert(md.includes('QA-01') && md.includes('✅ 通过') && md.includes('heap=160K'));

// 6. RSSI & CSV formatting
assert.strictEqual(app.formatRssiText(-127).text, '—');
assert.strictEqual(app.formatRssiText(-57).cls, 'rssi-good');
assert.strictEqual(app.formatRssiText(-72).cls, 'rssi-mid');
assert.strictEqual(app.formatRssiText(-88).cls, 'rssi-bad');
assert.strictEqual(
  app.formatCsvRow({ iso: '2026-12-29T00:00:00Z', tag: 'TX', text: 'say "hi"' }),
  '"2026-12-29T00:00:00Z","TX","say ""hi"""'
);

// 6a. Onboard Flash Log (B1) binary codec, CRC32 & CSV/TXT exporters
assert.strictEqual(app.crc32(new TextEncoder().encode('123456789')), 0xCBF43926);
{
  const infoBuf = new ArrayBuffer(15);
  const idv = new DataView(infoBuf);
  idv.setUint8(0, 0x80); idv.setUint8(1, 0x20); idv.setUint8(2, 0);
  idv.setUint16(3, 10, true); idv.setUint16(5, 512, true);
  idv.setUint32(7, 40123, true); idv.setUint32(11, 9, true);
  assert.deepStrictEqual(app.decodeFlashLogInfo(idv), {
    ok: true, usedSectors: 10, totalSectors: 512, usedBytes: 40123, bootId: 9
  });

  const parts = [];
  const pushRec = (t, bytes) => { parts.push(t, bytes.length, ...bytes); };
  // BOOT
  pushRec(0x04, [0, 0, 0, 0, 1, 3, 7, 2]);
  // TIME_SYNC up=10s, unix_ms=1767000000000
  const tsB = new ArrayBuffer(12);
  const tsDv = new DataView(tsB);
  tsDv.setUint32(0, 10, true);
  const unixMs = 1767000000000;
  tsDv.setUint32(4, unixMs >>> 0, true);
  tsDv.setUint32(8, Math.floor(unixMs / 4294967296), true);
  pushRec(0x03, new Uint8Array(tsB));
  // EVENT up=12s "LIVE FTMS"
  const evTxt = new TextEncoder().encode('LIVE FTMS');
  const evB = new Uint8Array(4 + evTxt.length);
  new DataView(evB.buffer).setUint32(0, 12, true);
  evB.set(evTxt, 4);
  pushRec(0x02, evB);
  // SAMPLE up=15s speed=32.50 rpm=90.5 raw=200 out=205 tgt=210 grade=1.50 hr=150 flags=live|ep0|ep1|ERG
  const smB = new ArrayBuffer(18);
  const smDv = new DataView(smB);
  smDv.setUint32(0, 15, true);
  smDv.setUint16(4, 3250, true);
  smDv.setUint16(6, 181, true);
  smDv.setInt16(8, 200, true);
  smDv.setInt16(10, 205, true);
  smDv.setUint16(12, 210, true);
  smDv.setInt16(14, 150, true);
  smDv.setUint8(16, 150);
  smDv.setUint8(17, 0x01 | 0x02 | 0x04 | (1 << 3));
  pushRec(0x01, new Uint8Array(smB));

  const dec = app.decodeFlashLogRecords(new Uint8Array(parts));
  assert.strictEqual(dec.badRecords, 0);
  assert.strictEqual(dec.boot.chip, 'ESP32-C3');
  assert.strictEqual(dec.events.length, 3);
  assert.strictEqual(dec.samples.length, 1);
  assert.strictEqual(dec.samples[0].outW, 205);
  assert.strictEqual(dec.samples[0].rpm, 90.5);
  assert.strictEqual(dec.samples[0].speedKmh, 32.5);
  assert.strictEqual(dec.samples[0].gradePct, 1.5);
  assert.strictEqual(dec.samples[0].mode, 'ERG');
  assert(dec.samples[0].iso.endsWith('Z'));
  const fcsv = app.flashRecordsToCsv(dec);
  const ftxt = app.flashRecordsToText(dec);
  assert(fcsv.includes('uptime_s,iso,raw_w,out_w') && fcsv.includes(',205,90.5,32.5,150,ERG,210,1.5,'));
  assert(ftxt.includes('LIVE FTMS') && ftxt.includes('BOOT:'));
}

// 6. GATT serial queue guarantees non-overlapping execution even across failures
(async () => {
  const q = app.createSerialQueue();
  const order = [];
  const p1 = q(async () => {
    order.push('1-start');
    await new Promise((r) => setTimeout(r, 15));
    order.push('1-end');
    return 'ok1';
  });
  const p2 = q(async () => {
    order.push('2-start');
    throw new Error('boom');
  });
  const p3 = q(async () => {
    order.push('3-start');
    order.push('3-end');
    return 'ok3';
  });
  assert.strictEqual(await p1, 'ok1');
  await assert.rejects(p2, /boom/);
  assert.strictEqual(await p3, 'ok3');
  assert.deepStrictEqual(order, ['1-start', '1-end', '2-start', '3-start', '3-end']);
  console.log('PASS: web_protocol_test.cjs (C/JS alignment, 64B/68B/72B/76B state w/ EP3+flags3, 144B config + 100B/124B compat, EP0 custom name, HR relay, Flash log B1, RSSI, CSV, GATT queue)');
})().catch((e) => {
  console.error(e);
  process.exit(1);
});
