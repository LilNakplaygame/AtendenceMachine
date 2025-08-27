#ifndef _PN532_PACKET_H
#define _PN532_PACKET_H

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>

esp_err_t send_cmd_frame(i2c_master_dev_handle_t pn532_i2c, const uint8_t *data,
                         size_t data_len);
esp_err_t receive_res_data(i2c_master_dev_handle_t pn532_i2c, uint8_t *data,
                           size_t data_len);

/**
 * Receive response frame to host controller and send ACK to PN532
 */
esp_err_t receiveResponseFrame(i2c_master_dev_handle_t Pn532I2cDev,
                               size_t *DataSize, uint8_t *Data);

#endif
