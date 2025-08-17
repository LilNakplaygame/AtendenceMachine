#include "gpio.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define DEBOUNCE_MS 200

static const char *TAG = "GPIO";

// cấu trúc lưu trạng thái nút
typedef struct
{
    bool last_state;
    TickType_t last_tick;
} button_t;

static button_t search_btn = {false, 0};
static button_t enroll_btn = {false, 0};
static button_t empty_btn = {false, 0};

void gpio_init(void)
{
    gpio_config_t search_cfg = {
        .pin_bit_mask = 1ULL << SEARCH_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE};
    gpio_config(&search_cfg);

    gpio_config_t enroll_cfg = {
        .pin_bit_mask = 1ULL << ENROLL_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE};
    gpio_config(&enroll_cfg);

    gpio_config_t empty_cfg = {
        .pin_bit_mask = 1ULL << EMPTY_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE};
    gpio_config(&empty_cfg);
}

static bool button_pressed(uint8_t pin, button_t *btn, bool active_low)
{
    bool current_state = gpio_get_level(pin) == (active_low ? 0 : 1);
    bool pressed = false;
    TickType_t now = xTaskGetTickCount();

    if (current_state && !btn->last_state)
    {
        if (now - btn->last_tick > pdMS_TO_TICKS(DEBOUNCE_MS))
        {
            pressed = true;
            btn->last_tick = now;
            ESP_LOGI(TAG, "Button %d pressed", pin);
        }
    }

    btn->last_state = current_state;
    return pressed;
}

bool gpio_search_ready(void)
{
    return button_pressed(SEARCH_PIN, &search_btn, false);
}

bool gpio_enroll_ready(void)
{
    return button_pressed(ENROLL_PIN, &enroll_btn, true);
}

bool gpio_empty_ready(void)
{
    return button_pressed(EMPTY_PIN, &empty_btn, true);
}
