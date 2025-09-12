#include "pn532_packet.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include <string.h>

/**
 * Calculate checksum from data sum.
 */
inline uint8_t calculateChecksum(uint8_t Sum) { return ~Sum + 1; }

/**
 * Receive ACK response.
 * It must be called after transmiting a command frame.
 */
esp_err_t receiveAck(i2c_master_dev_handle_t Pn532I2cDev) {
  // Should be 6 but 1 extra ready frame must be added.
  uint8_t AckData[7];

  // Keep polling until the MCU receives the response.
  esp_err_t ReceiveResult = ~ESP_OK;
  while (ReceiveResult != ESP_OK) {
    ESP_LOGW(PN532_TAG, "ACK response is not received yet, retrying.");
    ReceiveResult =
        i2c_master_receive(Pn532I2cDev, AckData, 7, 1000 / portTICK_PERIOD_MS);
  }

  if (AckData[5] != 0xFF) {
    ESP_LOGE(PN532_TAG, "ACK response is not valid");
    return ESP_ERR_INVALID_RESPONSE;
  }
  return ESP_OK;
}

/**
 * Transmiting ACK response.
 * It must be called after receiving a response frame.
 */
esp_err_t sendAck(i2c_master_dev_handle_t Pn532I2cDev) {
  uint8_t AckData[6] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
  esp_err_t SendResult =
      i2c_master_transmit(Pn532I2cDev, AckData, 6, 1000 / portTICK_PERIOD_MS);
  if (SendResult != ESP_OK) {
    ESP_LOGE(PN532_TAG, "Failed to transmit ACK to the PN532.");
    return ESP_ERR_INVALID_RESPONSE;
  }
  return ESP_OK;
}

esp_err_t transmitCommandFrame(i2c_master_dev_handle_t Pn532I2cDev,
                               const uint8_t *Data, const size_t DataSize) {
  uint8_t Buf[MAX_BUF_SIZE];
  for (size_t I = 0; I < MAX_BUF_SIZE; I++) {
    Buf[I] = 0;
  }

  size_t ActualPacketSize = 8 + DataSize;

  // PREAMBLE
  Buf[0] = 0x00;
  // START_CODE
  Buf[1] = 0x00;
  Buf[2] = 0xFF;

  // Packet length
  // 1 byte for TFI
  uint8_t Len = (1 + DataSize) & 0xFF;
  Buf[3] = Len;

  // Packet length checksum
  Buf[4] = calculateChecksum(Len);

  // Copy the data to buffer. At the same time, also calculate the data
  // checksum.
  uint8_t DataSum = 0;
  // Hard-coding the TFI frame -- Host controller to PN532: 0xD4.
  Buf[5] = 0xD4;
  DataSum += Buf[5];
  // Main data
  for (size_t I = 0; I < DataSize; I++) {
    DataSum += Data[I];
    Buf[6 + I] = Data[I];
  }

  // Data checksum
  Buf[6 + DataSize] = calculateChecksum(DataSum);

  // POSTAMBLE.
  Buf[7 + DataSize] = 0x00;

  // Transmit data
  esp_err_t TransmitResult = i2c_master_transmit(
      Pn532I2cDev, Buf, ActualPacketSize, 1000 / portTICK_PERIOD_MS);
  if (TransmitResult != ESP_OK) {
    TransmitResult = i2c_master_transmit(Pn532I2cDev, Buf, ActualPacketSize,
                                         1000 / portTICK_PERIOD_MS);
    ESP_LOGE(PN532_TAG, "Failed to send data");
    return TransmitResult;
  }

  // Receive ACK on finish.
  esp_err_t ReceiveAckResult = receiveAck(Pn532I2cDev);
  if (ReceiveAckResult != ESP_OK) {
    return ReceiveAckResult;
  }

  ESP_LOGI(PN532_TAG, "Transmit transaction finished");
  return ESP_OK;
}

esp_err_t receiveResponseFrame(i2c_master_dev_handle_t Pn532I2cDev,
                               size_t *DataSize, uint8_t *Data) {
  uint8_t Buf[MAX_BUF_SIZE];

  // Receive data, keeps polling until the MCU received buffer.
receive_buf:
  esp_err_t ReceiveResult = ~ESP_OK;
  while (ReceiveResult != ESP_OK) {
    ReceiveResult = i2c_master_receive(Pn532I2cDev, Buf, MAX_BUF_SIZE,
                                       1000 / portTICK_PERIOD_MS);
    ESP_LOGW(PN532_TAG, "Data is not received yet, retrying.");
  }
  // Re-receive data again if PN532 is not ready yet.
  if (Buf[0] != 0x01) {
    ESP_LOGW(PN532_TAG,
             "PN532 controller has not sent RDY frame yet, retrying.");
    goto receive_buf;
  }

  // Checking the PREAMBLE, START_CODE, TFI, and POSTAMBLE frame is not really
  // important, and could be skipped and just need to be sure the actual data
  // passed the checksum.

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
  // Add 1 for Data checksum.
  for (size_t I = 0; I < Len + 1; I++) {
    // The sum check starts at Buf[6].
    DataSum += Buf[6 + I];
  }
  if (DataSum != 0x00) {
    ESP_LOGE(PN532_TAG, "Data checksum invalid, check result: 0x%X", DataSum);
    return ESP_ERR_INVALID_CRC;
  }

  // The actual data size needs to be subtracted by 1 from the packet length
  // (i.e. exclude TFI frame).
  *DataSize = Len - 1;

  // Copy actual data from buffer.
  if (Data != NULL) {
    // Actual data starts from buf[7].
    memcpy(Data, Buf + 7, *DataSize);
  }

  // Send ACK on finish.
  esp_err_t SendAckResult = sendAck(Pn532I2cDev);
  if (SendAckResult != ESP_OK) {
    return SendAckResult;
  }
  ESP_LOGI(PN532_TAG, "Receive transaction finished");
  return ESP_OK;
}
