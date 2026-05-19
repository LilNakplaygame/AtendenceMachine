#include "TFT_gpio.h"

void TFT_gpio_init()
{
    gpio_reset_pin(TFT_RES);
    gpio_set_direction(TFT_RES, GPIO_MODE_OUTPUT);

    gpio_reset_pin(TFT_DC);
    gpio_set_direction(TFT_DC, GPIO_MODE_OUTPUT);

    gpio_reset_pin(TFT_LED);
    gpio_set_direction(TFT_LED, GPIO_MODE_OUTPUT);
}
