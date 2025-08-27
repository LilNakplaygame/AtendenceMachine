#ifndef PN532_DATA_H
#define PN532_DATA_H

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdint.h>

enum SAMConfigMode { NormalMode, VirtualCard, WiredCard, DualCard };

enum BaudrateConfig {
  ISO_14443_A_106KBPS,
  FELICA_212KBPS,
  FELICA_414KBPS,
  ISO_14443_3B_106KBPS,
  JEWEL_106KBPS,
};

esp_err_t SAMConfiguration(i2c_master_dev_handle_t pn532_i2c,
                           enum SAMConfigMode mode, uint8_t timeout, bool irq);
esp_err_t InListPassiveTarget(i2c_master_dev_handle_t pn532_i2c,
                              uint8_t maximum_target, enum BaudrateConfig bcfg);

#endif