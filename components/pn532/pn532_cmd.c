#include "pn532_cmd.h"
#include "esp_log.h"
#include "pn532_packet.h"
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
    ESP_LOGE("PN532", "Invalid response, got: 0x%X, required: 0x%X",
             received_data[0], 0x15);
    return ESP_ERR_INVALID_RESPONSE;
  }

  return ESP_OK;
}

esp_err_t InListPassiveTarget(i2c_master_dev_handle_t pn532_i2c,
                              uint8_t MaximumTarget, enum BaudrateConfig bcfg,
                              struct Iso14443ATarget *TargetInfoList,
                              size_t *TargetListCount) {
  if (bcfg != ISO_14443_A_106KBPS) {
    ESP_LOGW("PN532", "Not Implemented");
    return ESP_OK;
  }

  uint8_t SendData[3] = {0x4A, 0x00, 0x00};
  if (MaximumTarget > 2) {
    ESP_LOGE("PN532", "Maximum target must be smaller than 2");
    return ESP_ERR_INVALID_RESPONSE;
  }
  SendData[1] = MaximumTarget;
  SendData[2] = from_baudrate_config(bcfg);

  transmitCommandFrame(pn532_i2c, SendData, 3);
  size_t DataSize;
  uint8_t ReceivedData[32];
  receiveResponseFrame(pn532_i2c, &DataSize, ReceivedData);

  for (size_t i = 0; i < DataSize; i++) {
    ESP_LOGI("PN532", "Received data [%d] = 0x%X", i, ReceivedData[i]);
  }

  // TODO: Rewrite parser
  // Assumming the card serial number is 4-bit
  // 5 = 1 (Tg) + 2 (SENS_RES) + 1 (SEL_RES) + 1 (NFCIDLength)
  // 4 bytes NFCID
  // 1 byte ATSLen

  *TargetListCount = ReceivedData[1];
  uint8_t *TargetData = ReceivedData + 2;
  for (size_t I = 0; I < *TargetListCount; I++) {
    TargetInfoList[I].target_index = *TargetData++;
    TargetInfoList[I].SENS_RES[0] = *TargetData++;
    TargetInfoList[I].SENS_RES[1] = *TargetData++;
    TargetInfoList[I].SEL_RES = *TargetData++;
    TargetInfoList[I].NFCID_LENGTH = *TargetData++;
    memcpy(TargetInfoList[I].NFCID, TargetData, TargetInfoList[I].NFCID_LENGTH);
    TargetData += TargetInfoList[I].NFCID_LENGTH;
  }

  return ESP_OK;
}
