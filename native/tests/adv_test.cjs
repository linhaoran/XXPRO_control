const fs = require('fs');
const src = fs.readFileSync('native/main/main.c', 'utf8');
const bytes = h => [...Buffer.from(h, 'hex')].join(',');
const start = src.indexOf('uint8_t adv[31];');
const end = src.indexOf('struct os_mbuf *m = ble_hs_mbuf_from_flat(adv');
if (start < 0 || end < 0) throw new Error('ADV section markers not found in main.c');
const body = src.slice(start, end);
console.log(`#include <stdint.h>
#include <string.h>
#include <assert.h>
#include "control.h"
static inline const char *trainer_live_name(void) { return ""; }
static void check_all(int hr_on) {
  xxpro_config_t cfg;
  config_defaults(&cfg);
  if (hr_on) {
    cfg.sys_flags |= SYS_FLAG_EXPOSE_HRS;
    cfg.sim.synth_hr_bpm = 150;
  }
  for (unsigned i = 0; i < 3; i++) {
${body}
    if (i == 0) {
      uint8_t x[] = {${bytes('020106070326181618181813095468696e6b20585830312d31303034303134')}};
      uint8_t y[] = {${bytes('11079ecadc240ee5a9e093f3a3b5c1fe406e06162618012000')}};
      assert(adv_len == sizeof x && response_len == sizeof y && !memcmp(x, adv, sizeof x) && !memcmp(y, response, sizeof y));
    }
    if (i == 1) {
      // v3.8.1: 0x180D is completely removed; EP1 always advertises pure FTMS (0x1826)
      uint8_t x[] = {${bytes('020106030326180b09585850524f2d4354524c')}};
      uint8_t y[] = {${bytes('06162618012000')}};
      assert(adv_len == sizeof x && response_len == sizeof y && !memcmp(x, adv, sizeof x) && !memcmp(y, response, sizeof y));
    }
    if (i == 2) {
      assert(adv_len == 28 && response_len == 11);
      assert(adv[3] == 17 && adv[4] == 7 && adv[5] == 0x00 && adv[20] == 0xf0);
      assert(!memcmp(response + 2, "XXPRO-CFG", 9));
    }
  }
}
static void check_wildcard_fallback(void) {
  xxpro_config_t cfg;
  config_defaults(&cfg);
  memcpy(cfg.trainer_name, "Think*", 7);
  unsigned i = 0;
${body}
  uint8_t x[] = {${bytes('02010607032618161818180b09585850524f2d56494557')}};
  (void)response;
  (void)response_len;
  assert(adv_len == sizeof x && !memcmp(x, adv, sizeof x));
}
static void check_ep0_custom_name(void) {
  xxpro_config_t cfg;
  config_defaults(&cfg);
  memcpy(cfg.ep0_name, "XXPRO-GARMIN", 13);
  unsigned i = 0;
${body}
  uint8_t x[] = {${bytes('02010607032618161818180d09585850524f2d4741524d494e')}};
  uint8_t y[] = {${bytes('11079ecadc240ee5a9e093f3a3b5c1fe406e06162618012000')}};
  assert(adv_len == sizeof x && response_len == sizeof y && !memcmp(x, adv, sizeof x) && !memcmp(y, response, sizeof y));
}
int main(void) {
  check_all(0);
  check_all(1);
  check_wildcard_fallback();
  check_ep0_custom_name();
  return 0;
}`);
