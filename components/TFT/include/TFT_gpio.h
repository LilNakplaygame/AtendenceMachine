#pragma once

#define TFT_RES 9
#define TFT_DC 10
#define TFT_CS 16
#define TFT_LED 13

#include "driver/gpio.h"

/**
 * @brief cấu hình các chân reset, DC, CS, LED cho màn hình TFT
 */
void TFT_gpio_init();
