#ifndef APP_BUTTON_H
#define APP_BUTTON_H

#include "esp_err.h"

/* ================= CONFIGURATION ================= */
// Bạn sửa cấu hình ngay tại đây cho gọn
#define BUTTON_GPIO_NUM 34
#define BUTTON_ACTIVE_LEVEL 0     // 0: Nhấn = GND (Low), 1: Nhấn = VCC (High)
#define BUTTON_DEBOUNCE_MS 50     // Thời gian chống rung
#define BUTTON_LONG_PRESS_MS 2000 // 3 giây là nhấn giữ

typedef struct
{
    int gpio_num;           // Số chân GPIO
    int active_level;       // 0: Low trigger, 1: High trigger
    uint32_t debounce_ms;   // Thời gian chống rung (thường là 50ms)
    uint32_t long_press_ms; // Thời gian nhấn giữ (thường là 2000ms)
} app_button_config_t;

/* ================= TYPE DEFINITIONS ================= */
typedef void (*btn_callback_t)(void);

/* ================= PUBLIC API ================= */

/**
 * @brief Khởi tạo nút bấm, task và timer
 */
esp_err_t app_button_init(app_button_config_t *config);
/**
 * @brief Đăng ký hàm sẽ chạy khi nhấn nhả (Short Press)
 */
void app_button_set_short_press_cb(btn_callback_t cb);

/**
 * @brief Đăng ký hàm sẽ chạy khi nhấn giữ (Long Press)
 */
void app_button_set_long_press_cb(btn_callback_t cb);

#endif // APP_BUTTON_H