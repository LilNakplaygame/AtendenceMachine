#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "pn532_i2c.h"
#include "pn532_cmd.h"

void pn532_task(void *pvParameters) {
    i2c_master_bus_handle_t bus_handle;
    i2c_master_dev_handle_t dev_handle;
    pn532_init(&bus_handle, &dev_handle);

    while (true) {
        InListPassiveTarget(dev_handle, 2, ISO_14443_A_106KBPS);
        vTaskDelay(5000 / portTICK_PERIOD_MS);
    }
}