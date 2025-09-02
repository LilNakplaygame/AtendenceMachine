#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "pn532_cmd.h"
#include "pn532_i2c.h"
#include "pn532_target.h"

void pn532_task(void *pvParameters) {
  i2c_master_bus_handle_t bus_handle;
  i2c_master_dev_handle_t dev_handle;
  pn532_init(&bus_handle, &dev_handle);

  struct Iso14443ATarget TargetList[2];
  size_t ListSize = 0;
  while (true) {
    InListPassiveTarget(dev_handle, 2, ISO_14443_A_106KBPS, TargetList,
                        &ListSize);
    for (size_t i = 0; i < ListSize; i++) {
      for (size_t nfc_i = 0; nfc_i < TargetList[i].NFCID_LENGTH; nfc_i++) {
        ESP_LOGI("PN532", "Target[%d], NFCID[%d]: 0x%X", i, nfc_i,
                 TargetList[i].NFCID[nfc_i]);
      }
    }
    vTaskDelay(5000 / portTICK_PERIOD_MS);
  }
}