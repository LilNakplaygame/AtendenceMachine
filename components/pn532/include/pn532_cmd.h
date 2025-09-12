#ifndef PN532_CMD_H
#define PN532_CMD_H

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "pn532_target.h"
#include <stddef.h>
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
                              uint8_t MaximumTarget, enum BaudrateConfig bcfg,
                              struct Iso14443ATarget *TargetInfoList,
                              size_t *TargetListCount);

#endif