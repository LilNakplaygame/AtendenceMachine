#ifndef _PN532_PACKET_H
#define _PN532_PACKET_H

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>

esp_err_t send_cmd_frame(i2c_master_dev_handle_t pn532_i2c, const uint8_t* data, size_t data_len);
esp_err_t receive_res_data(i2c_master_dev_handle_t pn532_i2c, uint8_t* data, size_t data_len);
uint8_t calculate_data_checksum(const uint8_t frame_identifier, const uint8_t* data, size_t data_len);
uint8_t get_checksum(uint8_t sum);

#endif
