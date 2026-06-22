#pragma once

#include "driver/gpio.h"

#define TFT_RES (gpio_num_t)9
#define TFT_DC (gpio_num_t)10
#define TFT_CS (gpio_num_t)16
#define TFT_LED (gpio_num_t)13

/**
 * @brief cấu hình các chân reset, DC, CS, LED cho màn hình TFT
 */
void TFT_gpio_init();
