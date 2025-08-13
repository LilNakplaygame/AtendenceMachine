#include "pn532_packet.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

static uint8_t get_checksum(uint8_t sum) {
    return ~sum + 1;
}

static uint8_t calculate_data_checksum(const uint8_t frame_identifier, const uint8_t* data, size_t data_len) {
    uint8_t sum = frame_identifier;
    for (size_t i = 0; i < data_len; i++) {
        sum += data[i];
    }
    return get_checksum(sum);
}

/** 
 * Command and response frame structure
 * - PREAMBLE: 0x00
 * - START_CODE: 0x00FF
 * - LEN: sizeof(TFI) + data_len
 * - LCS: Length checksum
 * - TFI: Frame identifier
 * - DATA: uint8_t*
 * - DCS: Data checksum
 * - POSTAMBLE = 0x00
 */

esp_err_t send_cmd_frame(i2c_master_dev_handle_t pn532_i2c, const uint8_t* data, size_t data_len) {
    const uint8_t PREAMBLE = 0x00;
    const uint8_t START_PACKET_CODE[2] = {0x00, 0xFF};
    const uint8_t TFI = 0xD4;
    const uint8_t POSTAMBLE = 0x00;
    uint8_t packet_len = (sizeof(TFI) + data_len) & 0xFF;

    size_t frame_size = 8 + data_len;
    uint8_t* frame = malloc(frame_size);
    frame[0] = PREAMBLE;
    frame[1] = START_PACKET_CODE[0];
    frame[2] = START_PACKET_CODE[1];
    frame[3] = packet_len;
    frame[4] = get_checksum(packet_len);
    frame[5] = TFI;
    for (size_t i = 0; i < data_len; i++) {
        frame[6 + i] = data[i];
    }
    frame[6 + data_len] = calculate_data_checksum(TFI, data, data_len);
    frame[7 + data_len] = POSTAMBLE;

    esp_err_t transmit_result = i2c_master_transmit(pn532_i2c, frame, frame_size, 1000 / portTICK_PERIOD_MS);

    free(frame);
    frame = NULL;

    return transmit_result;
}

esp_err_t receive_res_data(i2c_master_dev_handle_t pn532_i2c, uint8_t* data, size_t data_len) {
    size_t frame_len = 8 + data_len;
    uint8_t* frame = malloc(frame_len);

    esp_err_t receive_result = i2c_master_receive(pn532_i2c, frame, frame_len, 1000 / portTICK_PERIOD_MS);
    if (receive_result != ESP_OK) {
        free(frame);
        frame = NULL;
        return receive_result;
    }
    
    uint8_t packet_len = frame[3];
    uint8_t packet_len_checksum = get_checksum(packet_len);
    if (packet_len_checksum != frame[4]) {
        free(frame);
        frame = NULL;
        return ESP_ERR_INVALID_CRC;
    }

    uint8_t tfi = frame[5];
    for (size_t i = 0; i < data_len; i++) {
        data[i] = frame[6 + i];
    }
    uint8_t data_checksum = frame[6 + data_len];
    if (calculate_data_checksum(tfi, data, data_len) != data_checksum) {
        free(frame);
        frame = NULL;
        return ESP_ERR_INVALID_CRC;
    }

    free(frame);
    frame = NULL;

    return ESP_OK;
}
