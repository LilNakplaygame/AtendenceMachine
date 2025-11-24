#ifndef APP_GPIO_H
#define APP_GPIO_H

#include <stdbool.h>
#include "esp_err.h"
#include "driver/gpio.h"
#include "esp_sleep.h"

#define WAKE_BUTTON_GPIO GPIO_NUM_19

#define BUTTON_DEBOUNCE_MS 50
#define BUTTON_LONG_MS 3000 // 3 giây

typedef void (*gpio_button_short_press_cb_t)(void);
typedef void (*gpio_button_long_press_cb_t)(void);

esp_err_t gpio_button_init(void);

esp_err_t gpio_enable_ext0_wakeup_on_button(void);

void gpio_button_set_short_press_callback(gpio_button_short_press_cb_t cb);

void gpio_button_set_long_press_callback(gpio_button_long_press_cb_t cb);

bool gpio_button_is_pressed(void);

#endif // APP_GPIO_H
