#ifndef PN532_TARGET_H
#define PN532_TARGET_H

#include <stdint.h>

struct Iso14443ATarget {
  uint8_t target_index;
  uint8_t SENS_RES[2];
  uint8_t SEL_RES;
  uint8_t NFCID_LENGTH;
  uint8_t NFCID[7];
};

#endif