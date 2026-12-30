'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFileSync } = require('child_process');

const root = path.resolve(__dirname, '..', '..');
const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'xxpro-tests-'));

function findTool(candidates) {
  for (const p of candidates) {
    if (fs.existsSync(p)) return p;
  }
  return null;
}

const clang = findTool([
  'D:\\Tools\\Espressif\\tools\\esp-clang\\esp-19.1.2_20250312\\esp-clang\\bin\\clang.exe',
  'C:\\Espressif\\tools\\esp-clang\\esp-19.1.2_20250312\\esp-clang\\bin\\clang.exe'
]);
const gcc = findTool([
  'D:\\Tools\\Espressif\\tools\\riscv32-esp-elf\\esp-14.2.0_20260121\\riscv32-esp-elf\\bin\\riscv32-esp-elf-gcc.exe',
  'C:\\Espressif\\tools\\riscv32-esp-elf\\esp-14.2.0_20260121\\riscv32-esp-elf\\bin\\riscv32-esp-elf-gcc.exe'
]);

const libcConstexpr = `
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
template<typename T>
constexpr void c_memset(T *d, int v, size_t n) {
  unsigned char *p = reinterpret_cast<unsigned char*>(d);
  for (size_t i = 0; i < n; i++) p[i] = (unsigned char)v;
}
constexpr void c_memcpy_u8(uint8_t *a, const uint8_t *b, size_t n) {
  for (size_t i = 0; i < n; i++) a[i] = b[i];
}
constexpr void c_memcpy_ch(char *a, const char *b, size_t n) {
  for (size_t i = 0; i < n; i++) a[i] = b[i];
}
constexpr void c_memcpy_cu(char *a, const uint8_t *b, size_t n) {
  for (size_t i = 0; i < n; i++) a[i] = (char)b[i];
}
constexpr void c_memcpy_uc(uint8_t *a, const char *b, size_t n) {
  for (size_t i = 0; i < n; i++) a[i] = (uint8_t)b[i];
}
constexpr void c_memmove_u8(uint8_t *a, const uint8_t *b, size_t n) {
  if (a < b) { for (size_t i = 0; i < n; i++) a[i] = b[i]; }
  else { for (size_t i = n; i > 0; i--) a[i - 1] = b[i - 1]; }
}
constexpr int c_memcmp_u8(const uint8_t *a, const uint8_t *b, size_t n) {
  for (size_t i = 0; i < n; i++) if (a[i] != b[i]) return (int)a[i] - (int)b[i];
  return 0;
}
constexpr int c_memcmp_uc(const uint8_t *a, const char *b, size_t n) {
  for (size_t i = 0; i < n; i++) if (a[i] != (uint8_t)b[i]) return (int)a[i] - (int)(uint8_t)b[i];
  return 0;
}
constexpr size_t c_strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
constexpr int c_strcmp(const char *a, const char *b) {
  while (*a && *a == *b) { a++; b++; }
  return (unsigned char)*a - (unsigned char)*b;
}
constexpr void c_memset_u8(uint8_t *p, int v, size_t n) { for (size_t i = 0; i < n; i++) p[i] = (uint8_t)v; }
`;

function prepControlForConstexpr() {
  let h = fs.readFileSync(path.join(root, 'native/main/control.h'), 'utf8')
    .replace(/#pragma once/g, '')
    .replace(/#include .*/g, '')
    .replace(/^(void|bool|uint8_t|uint16_t|int16_t|size_t|button_event_t|int|enum endpoint)\s+(config_|name_|trainer_|adv_|endpoint_|ctrl_|rej_|resolve_|hr_|parse_|validate|process_|estimate_|transform_|button_|pack_|power_)/gm, 'constexpr $1 $2');

  let c = fs.readFileSync(path.join(root, 'native/main/control.c'), 'utf8')
    .replace(/#include .*/g, '')
    .replace(/^static\s+/gm, 'constexpr ')
    .replace(/^(void|bool|uint8_t|uint16_t|int16_t|size_t|button_event_t|int|enum endpoint)\s+(config_|name_|trainer_|adv_|endpoint_|ctrl_|rej_|resolve_|hr_|parse_|validate|process_|estimate_|transform_|button_|pack_|power_)/gm, 'constexpr $1 $2')
    .replace(/static const /g, 'constexpr ')
    .replace(/\(bike_sample_t\)\{0\}/g, 'bike_sample_t{}')
    .replace(/memset\(c,\s*0,\s*sizeof\(\*c\)\)/g, '*c = xxpro_config_t{}')
    .replace(/memset\(out,\s*0,\s*sizeof\(\*out\)\)/g, '*out = xxpro_config_t{}')
    .replace(/memset\(out,\s*0,\s*ADMIN_CONFIG_LEN\)/g, 'c_memset_u8(out, 0, ADMIN_CONFIG_LEN)')
    .replace(/memcpy\(buf,\s*fallback,\s*fl\)/g, 'c_memcpy_ch(buf, fallback, fl)')
    .replace(/memcpy\(c->trainer_name,\s*"Think XX01-1004014",\s*19\)/g, 'c_memcpy_ch(c->trainer_name, "Think XX01-1004014", 19)')
    .replace(/memcpy\(c->ctrl_name,\s*"XXPRO-CTRL",\s*11\)/g, 'c_memcpy_ch(c->ctrl_name, "XXPRO-CTRL", 11)')
    .replace(/memcpy\(out \+ 30,\s*c->trainer_name,\s*TRAINER_NAME_MAX\)/g, 'c_memcpy_uc(out + 30, c->trainer_name, TRAINER_NAME_MAX)')
    .replace(/memcpy\(out \+ 54,\s*c->ctrl_name,\s*CTRL_NAME_MAX\)/g, 'c_memcpy_uc(out + 54, c->ctrl_name, CTRL_NAME_MAX)')
    .replace(/memcpy\(out \+ 76,\s*c->hr_name,\s*HR_NAME_MAX\)/g, 'c_memcpy_uc(out + 76, c->hr_name, HR_NAME_MAX)')
    .replace(/memcpy\(out \+ 100,\s*c->ep0_name,\s*EP0_NAME_MAX\)/g, 'c_memcpy_uc(out + 100, c->ep0_name, EP0_NAME_MAX)')
    .replace(/memcpy\(out \+ 125,\s*c->hr_adv_name,\s*HR_ADV_NAME_MAX\)/g, 'c_memcpy_uc(out + 125, c->hr_adv_name, HR_ADV_NAME_MAX)')
    .replace(/memcpy\(out \+ 146,\s*c->tacx_name,\s*TACX_NAME_MAX\)/g, 'c_memcpy_uc(out + 146, c->tacx_name, TACX_NAME_MAX)')
    .replace(/memcpy\(out->trainer_name,\s*in \+ 30,\s*TRAINER_NAME_MAX\)/g, 'c_memcpy_cu(out->trainer_name, in + 30, TRAINER_NAME_MAX)')
    .replace(/memcpy\(out->ctrl_name,\s*in \+ 54,\s*CTRL_NAME_MAX\)/g, 'c_memcpy_cu(out->ctrl_name, in + 54, CTRL_NAME_MAX)')
    .replace(/memcpy\(out->hr_name,\s*in \+ 76,\s*HR_NAME_MAX\)/g, 'c_memcpy_cu(out->hr_name, in + 76, HR_NAME_MAX)')
    .replace(/memcpy\(out->ep0_name,\s*in \+ 100,\s*EP0_NAME_MAX\)/g, 'c_memcpy_cu(out->ep0_name, in + 100, EP0_NAME_MAX)')
    .replace(/memcpy\(out->hr_adv_name,\s*in \+ 125,\s*HR_ADV_NAME_MAX\)/g, 'c_memcpy_cu(out->hr_adv_name, in + 125, HR_ADV_NAME_MAX)')
    .replace(/memcpy\(out->tacx_name,\s*in \+ 146,\s*TACX_NAME_MAX\)/g, 'c_memcpy_cu(out->tacx_name, in + 146, TACX_NAME_MAX)')
    .replace(/memcpy\(c->hr_adv_name,\s*"XXPRO-HR",\s*9\)/g, 'c_memcpy_ch(c->hr_adv_name, "XXPRO-HR", 9)')
    .replace(/memcpy\(c->tacx_name,\s*"Tacx Neo 2T 04014",\s*18\)/g, 'c_memcpy_ch(c->tacx_name, "Tacx Neo 2T 04014", 18)')
    .replace(/memcpy\(out,\s*in,\s*n\)/g, 'c_memcpy_u8(out, in, n)')
    .replace(/\bstrlen\(/g, 'c_strlen(')
    .replace(/\bstrcmp\(/g, 'c_strcmp(');

  return libcConstexpr + '\n' + h + '\n' + c + '\n';
}

try {
  // 1. Web protocol & PWA tests
  execFileSync(process.execPath, ['--check', path.join(root, 'docs/app.js')], { stdio: 'inherit' });
  execFileSync(process.execPath, ['--check', path.join(root, 'docs/sw.js')], { stdio: 'inherit' });
  execFileSync(process.execPath, [path.join(root, 'native/tests/web_protocol_test.cjs')], { stdio: 'inherit' });
  execFileSync(process.execPath, [path.join(root, 'native/tests/web_ui_smoke.cjs')], { stdio: 'inherit' });

  // 2. Generate adv_test C file
  const advC = execFileSync(process.execPath, [path.join(root, 'native/tests/adv_test.cjs')], { cwd: root, encoding: 'utf8' });
  const advCPath = path.join(tmpDir, 'adv_test.c');
  fs.writeFileSync(advCPath, advC);

  // 3. Strict C11 warning check via riscv32-esp-elf-gcc
  if (gcc) {
    execFileSync(gcc, [
      '-std=c11', '-Wall', '-Wextra', '-Werror',
      `-I${path.join(root, 'native/main')}`,
      '-fsyntax-only',
      path.join(root, 'native/main/control.c'),
      path.join(root, 'native/main/tacx_fec.c'),
      path.join(root, 'native/tests/policy_test.c'),
      path.join(root, 'native/tests/tacx_fec_test.c'),
      path.join(root, 'native/tests/light_test.c'),
      advCPath
    ], { stdio: 'inherit' });
    console.log('PASS: strict C11 -Wall -Wextra -Werror (control.c, tacx_fec.c, policy_test.c, tacx_fec_test.c, light_test.c, adv_test.cjs)');
  } else {
    console.log('SKIP: riscv32-esp-elf-gcc not found');
  }

  // 4. Execute C assertions via esp-clang C++20 constexpr static_assert
  if (clang) {
    // 4a. led_spi_test.cjs
    const spiCpp = execFileSync(process.execPath, [path.join(root, 'native/tests/led_spi_test.cjs')], { cwd: root, encoding: 'utf8' });
    const spiPath = path.join(tmpDir, 'led_spi_test.cpp');
    fs.writeFileSync(spiPath, spiCpp);
    execFileSync(clang, ['-std=c++20', '-fsyntax-only', spiPath], { stdio: 'inherit' });
    console.log('PASS: led_spi_test.cjs (executed via static_assert)');

    // 4b. light_test.c
    const lightsH = fs.readFileSync(path.join(root, 'native/main/lights.h'), 'utf8')
      .replace(/#pragma once/g, '')
      .replace(/static inline/g, 'constexpr');
    const lightTest = fs.readFileSync(path.join(root, 'native/tests/light_test.c'), 'utf8')
      .replace(/#include "\.\.\/main\/lights\.h"/g, '')
      .replace('int main(void)', 'constexpr int run_light_test(void)');
    const lightPath = path.join(tmpDir, 'light_test.cpp');
    fs.writeFileSync(lightPath, `${lightsH}\n${lightTest}\nstatic_assert(run_light_test() == 0);\n`);
    execFileSync(clang, ['-std=c++20', '-fsyntax-only', lightPath], { stdio: 'inherit' });
    console.log('PASS: light_test.c (all 20 assertions executed via static_assert)');

    // 4c. policy_test.c
    const ctrlBase = prepControlForConstexpr();
    let policyT = fs.readFileSync(path.join(root, 'native/tests/policy_test.c'), 'utf8');
    policyT = policyT.slice(policyT.indexOf('int main(void)'))
      .replace('int main(void)', 'constexpr int run_policy_test(void)')
      .replace(/assert\(([^;]+)\);/g, 'if (!($1)) return __LINE__;')
      .replace(/memcpy\(cfg\.hr_name,\s*"XOSS-X2PRO",\s*11\)/g, 'c_memcpy_ch(cfg.hr_name, "XOSS-X2PRO", 11)')
      .replace(/memcpy\(cfg\.ep0_name,\s*"XXPRO-GARMIN",\s*13\)/g, 'c_memcpy_ch(cfg.ep0_name, "XXPRO-GARMIN", 13)')
      .replace(/memcpy\(cfg\.hr_adv_name,\s*"MY-HR-BELT",\s*11\)/g, 'c_memcpy_ch(cfg.hr_adv_name, "MY-HR-BELT", 11)')
      .replace(/memcpy\(cfg\.tacx_name,\s*"Tacx Flux 2 Test",\s*17\)/g, 'c_memcpy_ch(cfg.tacx_name, "Tacx Flux 2 Test", 17)')
      .replace(/puts\([^;]+\);/g, '')
      .replace(/\bstrcmp\(/g, 'c_strcmp(');
    const policyPath = path.join(tmpDir, 'policy_test.cpp');
    fs.writeFileSync(policyPath, `${ctrlBase}\n${policyT}\nstatic_assert(run_policy_test() == 0);\n`);
    execFileSync(clang, ['-std=c++20', '-fsyntax-only', policyPath], { stdio: 'inherit' });
    console.log('PASS: policy_test.c (all control/clamp/sim/NVS-codec assertions executed via static_assert)');

    // 4c2. tacx_fec_test.c
    const tfH = fs.readFileSync(path.join(root, 'native/main/tacx_fec.h'), 'utf8')
      .replace(/#pragma once/g, '')
      .replace(/#include .*/g, '')
      .replace(/^(uint16_t|const char\s*\*|void|uint8_t|size_t|tacx_rx_kind_t)\s*(tacx_)/gm, 'constexpr $1 $2');
    const tfC = fs.readFileSync(path.join(root, 'native/main/tacx_fec.c'), 'utf8')
      .replace(/#include .*/g, '')
      .replace(/^static\s+/gm, 'constexpr ')
      .replace(/^(uint16_t|const char\s*\*|void|uint8_t|size_t|tacx_rx_kind_t)\s*(tacx_)/gm, 'constexpr $1 $2')
      .replace(/memset\(st,\s*0,\s*sizeof\(\*st\)\)/g, '*st = tacx_fec_state_t{}')
      .replace(/memset\(st->last_cmd_data,\s*0xff,\s*sizeof\(st->last_cmd_data\)\)/g, 'c_memset_u8(st->last_cmd_data, 0xff, sizeof(st->last_cmd_data))');
    let tfT = fs.readFileSync(path.join(root, 'native/tests/tacx_fec_test.c'), 'utf8');
    tfT = tfT.slice(tfT.indexOf('int main(void)'))
      .replace('int main(void)', 'constexpr int run_tacx_fec_test(void)')
      .replace(/assert\(([^;]+)\);/g, 'if (!($1)) return __LINE__;')
      .replace(/puts\([^;]+\);/g, '')
      .replace(/\bstrcmp\(/g, 'c_strcmp(');
    const tfPath = path.join(tmpDir, 'tacx_fec_test.cpp');
    fs.writeFileSync(tfPath, `${ctrlBase}\n${tfH}\n${tfC}\n${tfT}\nstatic_assert(run_tacx_fec_test() == 0);\n`);
    execFileSync(clang, ['-std=c++20', '-fsyntax-only', tfPath], { stdio: 'inherit' });
    console.log('PASS: tacx_fec_test.c (all FE-C checksum/page/TX/RX assertions executed via static_assert)');

    // 4d. adv_test.cjs
    let advCpp = advC
      .replace(/#include .*/g, '')
      .replace(/static inline const char \*trainer_live_name/g, 'constexpr const char *trainer_live_name')
      .replace(/static const /g, 'static constexpr ')
      .replace('static void check_all(int hr_on)', 'constexpr int check_all(int hr_on)')
      .replace('static void check_wildcard_fallback(void)', 'constexpr int check_wildcard_fallback(void)')
      .replace('static void check_ep0_custom_name(void)', 'constexpr int check_ep0_custom_name(void)')
      .replace('int main(void)', 'constexpr int run_adv_test(void)')
      .replace(/assert\(([^;]+)\);/g, 'if (!($1)) return __LINE__;')
      .replace(/memcpy\(adv,\s*admin_adv,\s*sizeof\(admin_adv\)\)/g, 'c_memcpy_u8(adv, admin_adv, sizeof(admin_adv))')
      .replace(/memcpy\(adv,\s*hr_hdr,\s*sizeof\(hr_hdr\)\)/g, 'c_memcpy_u8(adv, hr_hdr, sizeof(hr_hdr))')
      .replace(/memcpy\(adv \+ 13,\s*hname,\s*hlen\)/g, 'c_memcpy_uc(adv + 13, hname, hlen)')
      .replace(/memcpy\(adv,\s*tacx_hdr,\s*sizeof\(tacx_hdr\)\)/g, 'c_memcpy_u8(adv, tacx_hdr, sizeof(tacx_hdr))')
      .replace(/memcpy\(adv \+ 20,\s*tname,\s*tlen\)/g, 'c_memcpy_uc(adv + 20, tname, tlen)')
      .replace(/memcmp\(adv \+ 20,\s*"Tacx Neo 2T",\s*11\)/g, 'c_memcmp_uc(adv + 20, "Tacx Neo 2T", 11)')
      .replace(/memcpy\(adv,\s*base_adv,\s*9\)/g, 'c_memcpy_u8(adv, base_adv, 9)')
      .replace(/memcpy\(adv \+ 9,\s*name,\s*len\)/g, 'c_memcpy_uc(adv + 9, name, len)')
      .replace(/memcpy\(cfg\.trainer_name,\s*"Think\*",\s*7\)/g, 'c_memcpy_ch(cfg.trainer_name, "Think*", 7)')
      .replace(/memcpy\(cfg\.ep0_name,\s*"XXPRO-GARMIN",\s*13\)/g, 'c_memcpy_ch(cfg.ep0_name, "XXPRO-GARMIN", 13)')
      .replace(/memcpy\(cfg\.hr_adv_name,\s*"MY-HR-BELT",\s*11\)/g, 'c_memcpy_ch(cfg.hr_adv_name, "MY-HR-BELT", 11)')
      .replace(/memmove\(/g, 'c_memmove_u8(')
      .replace(/memcmp\(response \+ 2,\s*"XXPRO-CFG",\s*9\)/g, 'c_memcmp_uc(response + 2, "XXPRO-CFG", 9)')
      .replace(/memcmp\(/g, 'c_memcmp_u8(')
      .replace(/\bstrlen\(/g, 'c_strlen(')
      .replace(/  check_all\(0\);\r?\n  check_all\(1\);\r?\n  check_wildcard_fallback\(\);\r?\n  check_ep0_custom_name\(\);/, '  int r = check_all(0); if (r) return r; r = check_all(1); if (r) return r; r = check_wildcard_fallback(); if (r) return r; r = check_ep0_custom_name(); if (r) return r;')
      .replace(/\r?\n\}\r?\nconstexpr int check_wildcard_fallback/, '\n  return 0;\n}\nconstexpr int check_wildcard_fallback')
      .replace(/\r?\n\}\r?\nconstexpr int check_ep0_custom_name/, '\n  return 0;\n}\nconstexpr int check_ep0_custom_name')
      .replace(/\r?\n\}\r?\nconstexpr int run_adv_test/, '\n  return 0;\n}\nconstexpr int run_adv_test');
    const advPath = path.join(tmpDir, 'adv_test.cpp');
    fs.writeFileSync(advPath, `${ctrlBase}\n${advCpp}\nstatic_assert(run_adv_test() == 0);\n`);
    execFileSync(clang, ['-std=c++23', '-fsyntax-only', advPath], { stdio: 'inherit' });
    console.log('PASS: adv_test.cjs (EP0/EP1/EP1+HRS/EP2 ADV bytes executed via static_assert)');
  } else {
    console.log('SKIP: esp-clang not found');
  }

  // 5. Serial QA log analyzer smoke test (Python)
  const py = findTool([
    'D:\\Tools\\Espressif\\python_env\\idf5.5_py3.11_env\\Scripts\\python.exe',
    'D:\\Tools\\Espressif\\tools\\idf-python\\3.11.2\\python.exe'
  ]) || (process.platform === 'win32' ? 'python' : 'python3');
  const sampleLog = [
    'I (120) XXPRO: BOOT v3.6.0 rst=1',
    'I (30120) XXPRO: RX 800501 ok 210ms',
    'I (30400) XXPRO: RX 800501 ok 240ms',
    'I (60120) XXPRO: STAT up=60s live=1 sub=1/1 rx=240 tx=240/240 drop=0 speed100=3200 rpm2=180 W=200 mode=05 ergW=200 grade100=0 ok/req=2/2 err=0 merged=1 q=0 lost=0 heap=160000 min=148000'
  ].join('\n');
  const outJson = execFileSync(py, [path.join(root, 'native/tools/analyze_serial_log.py'), '--json'], {
    input: sampleLog,
    encoding: 'utf8'
  });
  const parsed = JSON.parse(outJson);
  if (parsed.verdict !== 'PASS' || parsed.min_heap_bytes !== 148000 || parsed.rtt.avg_ms !== 225.0) {
    throw new Error('analyze_serial_log.py unexpected result: ' + outJson);
  }
  console.log('PASS: analyze_serial_log.py (BOOT/STAT/RTT QA summary verified)');

  // 6. Onboard Flash log decoder smoke test (pull_board_log.py --decode-bin)
  const binPath = path.join(tmpDir, 'sample.bin');
  const outPrefix = path.join(tmpDir, 'decoded');
  const recList = [];
  // BOOT
  recList.push(Buffer.from([0x04, 8, 0, 0, 0, 0, 1, 3, 7, 2]));
  // TIME_SYNC up=10 unix_ms=1767000000000
  const tsBuf = Buffer.alloc(14);
  tsBuf[0] = 0x03; tsBuf[1] = 12;
  tsBuf.writeUInt32LE(10, 2);
  tsBuf.writeBigUInt64LE(1767000000000n, 6);
  recList.push(tsBuf);
  // EVENT up=12 "LIVE TEST"
  const evTxt = Buffer.from('LIVE TEST', 'utf8');
  const evBuf = Buffer.alloc(6 + evTxt.length);
  evBuf[0] = 0x02; evBuf[1] = 4 + evTxt.length;
  evBuf.writeUInt32LE(12, 2);
  evTxt.copy(evBuf, 6);
  recList.push(evBuf);
  // SAMPLE up=15 out=210W rpm=90.0 spd=34.00 hr=148 mode=ERG
  const smBuf = Buffer.alloc(20);
  smBuf[0] = 0x01; smBuf[1] = 18;
  smBuf.writeUInt32LE(15, 2);
  smBuf.writeUInt16LE(3400, 6);
  smBuf.writeUInt16LE(180, 8);
  smBuf.writeInt16LE(205, 10);
  smBuf.writeInt16LE(210, 12);
  smBuf.writeUInt16LE(210, 14);
  smBuf.writeInt16LE(0, 16);
  smBuf[18] = 148;
  smBuf[19] = 0x0F;
  recList.push(smBuf);
  fs.writeFileSync(binPath, Buffer.concat(recList));
  execFileSync(py, [path.join(root, 'native/tools/pull_board_log.py'), '--decode-bin', binPath, '--out', outPrefix], { stdio: 'inherit' });
  const evOut = fs.readFileSync(outPrefix + '_events.log', 'utf8');
  const csvOut = fs.readFileSync(outPrefix + '_ride.csv', 'utf8');
  if (!evOut.includes('LIVE TEST') || !evOut.includes('ESP32-C3') || !csvOut.includes(',210,90.0,34.0,148,ERG,')) {
    throw new Error('pull_board_log.py unexpected output');
  }
  console.log('PASS: pull_board_log.py (--decode-bin verified BOOT/TIME/EVENT/SAMPLE)');

  console.log('\nALL REGRESSION TESTS PASSED.');
} finally {
  fs.rmSync(tmpDir, { recursive: true, force: true });
}
