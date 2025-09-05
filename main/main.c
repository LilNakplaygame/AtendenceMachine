#include "pn532_freertos.h"
#include "freertos/FreeRTOS.h"

void app_main(void)
{
    TaskHandle_t Pn532TaskHandle = NULL;
    xTaskCreate(pn532_task, "PN532", 4800, NULL, 0, &Pn532TaskHandle);
}