#include "driver/i2c_master.h"
#include "pn532_i2c.h"

void pn532_task(void *pvParameters) {
    i2c_master_bus_handle_t bus_handle;
    i2c_master_dev_handle_t dev_handle;
    pn532_init(&bus_handle, &dev_handle);

    while (true) {
        
    }
}