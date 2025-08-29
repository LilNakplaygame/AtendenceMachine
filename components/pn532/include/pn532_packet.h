#ifndef _PN532_PACKET_H
#define _PN532_PACKET_H

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>

#define PN532_TAG "PN532"

/**
 * The maximum packet data can be received is 265. Maximum data buffer can be
 * 265 + 10 (other type of frame in extended frame) + 1 RDY frame = 276.
 */
#define MAX_BUF_SIZE 276

/**
 * Transmit command frame to PN532 with specified packet data and its length.
 */
esp_err_t transmitCommandFrame(i2c_master_dev_handle_t Pn532I2cDev,
                               const uint8_t *Data, const size_t DataSize);

/**
 * Receive response frame to host controller and send ACK to PN532
 */
esp_err_t receiveResponseFrame(i2c_master_dev_handle_t Pn532I2cDev,
                               size_t *DataSize, uint8_t *Data);

#endif
