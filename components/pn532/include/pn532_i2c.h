#ifndef PN532_I2C_H
#define PN532_I2C_H

#include "driver/i2c_master.h"

#define PN532_DEVICE_ADDRESS 0x24

void pn532_init(i2c_master_bus_handle_t *bus_handle,
                i2c_master_dev_handle_t *dev_handle);

#endif