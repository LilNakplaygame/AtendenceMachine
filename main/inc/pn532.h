#ifndef PN532_H
#define PN532_H

#include <esp_err.h>

#define PN532_I2C_PORT I2C_NUM_0
#define PN532_I2C_SDA GPIO_NUM_21
#define PN532_I2C_SCL GPIO_NUM_22
#define PN532_IRQ_GPIO GPIO_NUM_33
#define PN532_RST_GPIO GPIO_NUM_32
#define I2C_FREQ_HZ 100000

esp_err_t pn532_i2c_init(void);
esp_err_t pn532_i2c_get_firmware_version(uint32_t *out_ver);

#endif