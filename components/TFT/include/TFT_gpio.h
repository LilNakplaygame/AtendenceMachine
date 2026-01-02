#ifndef TFT_GPIO_H
#define TFT_GPIO_H

#define TFT_RES 2
#define TFT_DC 4
#define TFT_CS 15
#define TFT_LED 12

#include "driver/gpio.h"

esp_err_t TFT_gpio_init();

#endif