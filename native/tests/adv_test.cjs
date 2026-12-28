const fs = require('fs');
const src = fs.readFileSync('native/main/main.c', 'utf8');
const bytes = h => [...Buffer.from(h, 'hex')].join(',');
const start = src.indexOf('uint8_t adv[31];');
const end = src.indexOf('struct os_mbuf *m = ble_hs_mbuf_from_flat(adv');
if (start < 0 || end < 0) throw new Error('ADV section markers not found in main.c');
console.log(`#include <stdint.h>
#include <string.h>
#include <assert.h>
#include "control.h"
int main(void) {
  xxpro_config_t cfg;
  config_defaults(&cfg);
  for (unsigned i = 0; i < 3; i++) {
${src.slice(start, end)}
    if (i == 0) {
      uint8_t x[] = {${bytes('020106070326181618181813095468696e6b20585830312d31303034303134')}};
      uint8_t y[] = {${bytes('11079ecadc240ee5a9e093f3a3b5c1fe406e06162618012000')}};
      assert(adv_len == sizeof x && response_len == sizeof y && !memcmp(x, adv, sizeof x) && !memcmp(y, response, sizeof y));
    }
    if (i == 1) {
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
  return 0;
}`);
