#pragma once

#define TFT_RES 2
#define TFT_DC 4
#define TFT_CS 15
#define TFT_LED 12

#include "driver/gpio.h"

/**
 * @brief cấu hình các chân reset, DC, CS, LED cho màn hình TFT
 */
void TFT_gpio_init();
