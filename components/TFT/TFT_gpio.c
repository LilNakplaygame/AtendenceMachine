#include "TFT_gpio.h"

esp_err_t TFT_gpio_init()
{
    ESP_ERROR_CHECK(gpio_reset_pin(TFT_RES));
    ESP_ERROR_CHECK(gpio_set_direction(TFT_RES, GPIO_MODE_OUTPUT));

    ESP_ERROR_CHECK(gpio_reset_pin(TFT_DC));
    ESP_ERROR_CHECK(gpio_set_direction(TFT_DC, GPIO_MODE_OUTPUT));

    ESP_ERROR_CHECK(gpio_reset_pin(TFT_CS));
    ESP_ERROR_CHECK(gpio_set_direction(TFT_CS, GPIO_MODE_OUTPUT));

    ESP_ERROR_CHECK(gpio_reset_pin(TFT_LED));
    ESP_ERROR_CHECK(gpio_set_direction(TFT_LED, GPIO_MODE_OUTPUT));
    return ESP_OK;
}
