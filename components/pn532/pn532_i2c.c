#include "pn532_i2c.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "pn532_cmd.h"
#include "sdkconfig.h"

void pn532_init(i2c_master_bus_handle_t *bus_handle,
                i2c_master_dev_handle_t *dev_handle) {
  i2c_master_bus_config_t bus_cfg = {
      .i2c_port = I2C_NUM_0,
      .sda_io_num = CONFIG_PN532_I2C_MASTER_SDA,
      .scl_io_num = CONFIG_PN532_I2C_MASTER_SCL,
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .glitch_ignore_cnt = 7,
      .flags.enable_internal_pullup = true,
  };
  i2c_device_config_t dev_cfg = {.device_address = PN532_DEVICE_ADDRESS,
                                 .scl_speed_hz = CONFIG_PN532_I2C_MASTER_FREQ,
                                 .dev_addr_length = I2C_ADDR_BIT_LEN_7,
                                 .scl_wait_us = 200000};

  ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, bus_handle));
  ESP_ERROR_CHECK(i2c_master_bus_add_device(*bus_handle, &dev_cfg, dev_handle));
  ESP_ERROR_CHECK(i2c_master_probe(*bus_handle, PN532_DEVICE_ADDRESS,
                                   1000 / portTICK_PERIOD_MS));
  ESP_ERROR_CHECK(SAMConfiguration(*dev_handle, NormalMode, 0, false));
}