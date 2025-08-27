#include "pn532_packet.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#define PN532_TAG "PN532"

esp_err_t receive_ack(i2c_master_dev_handle_t pn532_i2c) {
  // Should be 6 but 1 extra ready frame must be added
  uint8_t ack_data[7] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  esp_err_t receive_result =
      i2c_master_receive(pn532_i2c, ack_data, 7, 1000 / portTICK_PERIOD_MS);
  if (receive_result != ESP_OK) {
    return receive_result;
  }
  for (size_t i = 0; i < 7; i++) {
    ESP_LOGI(PN532_TAG, "Received ACK data [%d] = 0x%X", i, ack_data[i]);
  }
  if (ack_data[5] != 0xFF) {
    return ESP_ERR_INVALID_RESPONSE;
  }
  return ESP_OK;
}

esp_err_t send_ack(i2c_master_dev_handle_t pn532_i2c) {
  uint8_t ack_data[6] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};

  for (size_t i = 0; i < 6; i++) {
    ESP_LOGI(PN532_TAG, "Sent ACK data [%d] = 0x%X", i, ack_data[i]);
  }

  esp_err_t send_result =
      i2c_master_transmit(pn532_i2c, ack_data, 6, 1000 / portTICK_PERIOD_MS);
  return send_result;
}

static uint8_t get_checksum(uint8_t sum) { return ~sum + 1; }

static uint8_t calculate_data_checksum(const uint8_t frame_identifier,
                                       const uint8_t *data, size_t data_len) {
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
 * | PREAMBLE | START_CODE | LEN | LCS | TFI | DATA | DCS | POSTAMBLE |
 */

esp_err_t send_cmd_frame(i2c_master_dev_handle_t pn532_i2c, const uint8_t *data,
                         size_t data_len) {
  const uint8_t PREAMBLE = 0x00;
  const uint8_t START_PACKET_CODE[2] = {0x00, 0xFF};
  const uint8_t TFI = 0xD4;
  const uint8_t POSTAMBLE = 0x00;
  uint8_t packet_len = (sizeof(TFI) + data_len) & 0xFF;

  size_t frame_size = 8 + data_len;
  uint8_t *frame = malloc(frame_size);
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

  for (size_t i = 0; i < frame_size; i++) {
    ESP_LOGI("PN532-PROTOCOL", "Sending frame data [%d] = 0x%X", i, frame[i]);
  }

  esp_err_t transmit_result = i2c_master_transmit(pn532_i2c, frame, frame_size,
                                                  1000 / portTICK_PERIOD_MS);
  if (transmit_result != ESP_OK) {
    ESP_LOGE("PN532_CMD_SEND", "Failed to send data");
    return transmit_result;
  }
  free(frame);
  frame = NULL;

  esp_err_t ack_result = ESP_ERR_INVALID_STATE;
  // Retry receving ACK frame, mayhaps it NACKs when it's process something
  while (ack_result != ESP_OK) {
    ack_result = receive_ack(pn532_i2c);
    ESP_LOGE("PN532_CMD_SEND", "Failed to receive ACK");
  }

  return ESP_OK;
}

esp_err_t receive_res_data(i2c_master_dev_handle_t pn532_i2c, uint8_t *data,
                           size_t data_len) {
  // Add 1 for one ready frame on receiving data
  size_t frame_size = 1 + (8 + data_len);
  uint8_t *frame = malloc(frame_size);

  esp_err_t receive_result = ESP_ERR_INVALID_STATE;
  while (receive_result != ESP_OK || frame[0] != 0x01) {
    receive_result = i2c_master_receive(pn532_i2c, frame, frame_size,
                                        1000 / portTICK_PERIOD_MS);
    ESP_LOGE("PN532_CMD_RECEIVE", "Failed to receive data");
  }

  uint8_t packet_len = frame[4];
  uint8_t packet_len_checksum = get_checksum(packet_len);
  if (packet_len_checksum != frame[5]) {
    free(frame);
    frame = NULL;
    return ESP_ERR_INVALID_CRC;
  }

  uint8_t tfi = frame[6];
  for (size_t i = 0; i < data_len; i++) {
    data[i] = frame[7 + i];
  }
  uint8_t data_checksum = frame[7 + data_len];
  if (calculate_data_checksum(tfi, data, data_len) != data_checksum) {
    free(frame);
    frame = NULL;
    return ESP_ERR_INVALID_CRC;
  }

  for (size_t i = 0; i < frame_size; i++) {
    ESP_LOGI("PN532-PROTOCOL", "Received frame data [%d] = 0x%X", i, frame[i]);
  }

  free(frame);
  frame = NULL;

  esp_err_t send_ack_result = send_ack(pn532_i2c);
  if (send_ack_result != ESP_OK) {
    ESP_LOGE("PN532_CMD_RECEIVE", "Failed to send ACK");
    return send_ack_result;
  }

  return ESP_OK;
}

esp_err_t receiveResponseFrame(i2c_master_dev_handle_t Pn532I2cDev,
                               size_t *DataSize, uint8_t *Data) {
  // The maximum packet data can be received is 265. Maximum data buffer can be
  // 265 + 10 (other type of frame in extended frame) + 1 RDY frame = 276.
  const size_t MaximumBufferSize = 276;
  uint8_t Buf[MaximumBufferSize];

  // Receive data
receive_data:
  esp_err_t ReceiveResult = ~ESP_OK;
  while (ReceiveResult != ESP_OK) {
    ReceiveResult = i2c_master_receive(Pn532I2cDev, Buf, MaximumBufferSize,
                                       1000 / portTICK_PERIOD_MS);
    ESP_LOGW(PN532_TAG, "Data is not received yet, retrying.");
  }
  // Re-receive data again if PN532 is not ready yet.
  if (Buf[0] != 0x01) {
    ESP_LOGW(PN532_TAG,
             "PN532 controller has not sent RDY frame yet, retrying.");
    goto receive_data;
  }

  uint8_t Len = Buf[4];
  uint8_t Lcs = Buf[5];

  // Perform checks.
  uint8_t PacketSum = Len + Lcs;
  if (PacketSum != 0x00) {
    ESP_LOGE(PN532_TAG, "Packet checksum invalid, check result: 0x%X",
             PacketSum);
    return ESP_ERR_INVALID_CRC;
  }
  uint8_t DataSum = 0x00;
  for (size_t I = 0; I < Len + 1; I++) {
    // The sum check starts at Buf[6].
    DataSum += Buf[6 + I];
  }
  if (DataSum != 0x00) {
    ESP_LOGE(PN532_TAG, "Data checksum invalid, check result: 0x%X", DataSum);
    return ESP_ERR_INVALID_CRC;
  }

  // The actual data size needs to be subtracted by 2 from the packet length
  // (i.e. exclude TFI frame and DCS).
  *DataSize = Len - 1;

  // Copy actual from buffer.
  if (Data != NULL) {
    // Actual data starts from buf[7].
    memcpy(Data, Buf + 7, *DataSize);
  }

  // Send ACK on finish.
  esp_err_t SendAckResult = send_ack(Pn532I2cDev);
  if (SendAckResult != ESP_OK) {
    ESP_LOGE(PN532_TAG, "Failed to send ACK");
    return SendAckResult;
  }

  return ESP_OK;
}
