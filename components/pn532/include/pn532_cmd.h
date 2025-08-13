#ifndef PN532_DATA_H
#define PN532_DATA_H

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdint.h>

enum SAMConfigMode {
    NormalMode,
    VirtualCard,
    WiredCard,
    DualCard
};

esp_err_t SAMConfiguration(i2c_master_dev_handle_t pn532_i2c, enum SAMConfigMode mode, uint8_t timeout, bool irq);

#endif