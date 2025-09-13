#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "pn532_cmd.h"
#include "pn532_i2c.h"
#include "pn532_target.h"
#include <string.h>

bool CompareTargetUid(struct Iso14443ATarget A,
                      struct Iso14443ATarget B)
{
  if (A.NFCID_LENGTH != B.NFCID_LENGTH)
  {
    return false;
  }
  uint8_t UidLength = A.NFCID_LENGTH;
  for (uint8_t I = 0; I < UidLength; I++)
  {
    if (A.NFCID[I] != B.NFCID[I])
    {
      return false;
    }
  }
  return true;
}

bool FindInList(struct Iso14443ATarget T, struct Iso14443ATarget *List,
                size_t ListSize)
{
  for (size_t I = 0; I < ListSize; I++)
  {
    bool IsFound = CompareTargetUid(List[I], T);
    if (IsFound)
    {
      return true;
    }
  }
  return false;
}

void pn532_task(void *pvParameters)
{
  i2c_master_bus_handle_t bus_handle;
  i2c_master_dev_handle_t dev_handle;
  pn532_init(&bus_handle, &dev_handle);

  struct Iso14443ATarget KnownTargetList[16];

  struct Iso14443ATarget TargetList[2];
  size_t ListSize = 0;
  ESP_LOGI("PN532", "Insert a card to register.");
  InListPassiveTarget(dev_handle, 2, ISO_14443_A_106KBPS, TargetList,
                      &ListSize);
  memcpy(KnownTargetList, TargetList,
         ListSize * sizeof(struct Iso14443ATarget));

  while (true)
  {
    ESP_LOGI("PN532", "Insert a card to check.");
    InListPassiveTarget(dev_handle, 2, ISO_14443_A_106KBPS, TargetList,
                        &ListSize);
    for (size_t I = 0; I < ListSize; I++)
    {
      bool IsCardFound = FindInList(TargetList[I], KnownTargetList, 16);
      if (IsCardFound)
      {
        ESP_LOGI("PN532", "Target %d found in list.", I);
      }
      else
      {
        ESP_LOGI("PN532", "Target %d not found in list.", I);
      }
    }
    vTaskDelay(5000 / portTICK_PERIOD_MS);
  }
}
