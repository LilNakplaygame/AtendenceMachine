#include "pn532_cmd.h"
#include "esp_log.h"
#include "pn532_packet.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

uint8_t from_sam_config_mode(enum SAMConfigMode cfg) {
  switch (cfg) {
  case NormalMode:
    return 0x01;
  case VirtualCard:
    return 0x02;
  case WiredCard:
    return 0x03;
  case DualCard:
    return 0x04;
  }
  return 0x00;
}

uint8_t from_baudrate_config(enum BaudrateConfig cfg) {
  switch (cfg) {
  case ISO_14443_A_106KBPS:
    return 0x00;
  case FELICA_212KBPS:
    return 0x01;
  case FELICA_414KBPS:
    return 0x02;
  case ISO_14443_3B_106KBPS:
    return 0x03;
  case JEWEL_106KBPS:
    return 0x04;
  }
  return 0x00;
}

esp_err_t SAMConfiguration(i2c_master_dev_handle_t pn532_i2c,
                           enum SAMConfigMode mode, uint8_t timeout, bool irq) {
  uint8_t send_data[4] = {0x14, 0x00, 0x00, 0x00};
  send_data[1] = from_sam_config_mode(mode);
  send_data[2] = timeout;
  if (irq) {
    send_data[3] = 0x01;
  }
  transmitCommandFrame(pn532_i2c, send_data, 4);
  size_t data_size;
  receiveResponseFrame(pn532_i2c, &data_size, NULL);
  uint8_t received_data[data_size];
  transmitCommandFrame(pn532_i2c, send_data, 4);
  receiveResponseFrame(pn532_i2c, &data_size, received_data);

  if (received_data[0] != 0x15) {
    ESP_LOGE("PN532", "Invalid response, got: 0x%X, received: 0x%X",
             received_data[0], 0x15);
    return ESP_ERR_INVALID_RESPONSE;
  }

  return ESP_OK;
}

esp_err_t InListPassiveTarget(i2c_master_dev_handle_t pn532_i2c,
                              uint8_t maximum_target,
                              enum BaudrateConfig bcfg) {
  if (bcfg != ISO_14443_A_106KBPS) {
    ESP_LOGW("PN532", "Not Implemented");
    // return ESP_OK;
  }

  uint8_t send_data[3] = {0x4A, 0x00, 0x00};
  if (maximum_target > 2) {
    ESP_LOGE("PN532", "Maximum target must be smaller than 2");
    return ESP_ERR_INVALID_RESPONSE;
  }
  send_data[1] = maximum_target;
  send_data[2] = from_baudrate_config(bcfg);

  ESP_LOGI("PN532", "Calling InListPassiveTarget");
  transmitCommandFrame(pn532_i2c, send_data, 3);
  size_t data_size;
  receiveResponseFrame(pn532_i2c, &data_size, NULL);
  uint8_t received_data[data_size];

  ESP_LOGI("PN532", "Calling InListPassiveTarget (2nd)");
  transmitCommandFrame(pn532_i2c, send_data, 3);
  receiveResponseFrame(pn532_i2c, &data_size, received_data);

  for (size_t i = 0; i < data_size; i++) {
    ESP_LOGI("PN532", "Received data [%d] = 0x%X", i, received_data[i]);
  }

  // TODO: Rewrite parser
  // Assumming the card serial number is 4-bit
  // 5 = 1 (Tg) + 2 (SENS_RES) + 1 (SEL_RES) + 1 (NFCIDLength)
  // 4 bytes NFCID
  // 1 byte ATSLen

  return ESP_OK;
}
