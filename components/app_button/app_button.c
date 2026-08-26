#include "app_button.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_sleep.h"

static const char *TAG = "APP_BUTTON";

#define DEBUG_BUTTON 0

// Event Bits cho Task Notification
#define EVT_PIN_CHANGE (1 << 0)
#define EVT_DEBOUNCE_DONE (1 << 1)
#define EVT_LONG_TIMEOUT (1 << 2)

static app_button_config_t s_config;
static esp_timer_handle_t s_debounce_timer = NULL;
static esp_timer_handle_t s_long_timer = NULL;
static TaskHandle_t s_task_handle = NULL;

static btn_callback_t s_cb_short = NULL;
static btn_callback_t s_cb_long = NULL;

static bool s_is_long_detected = false;
static bool s_is_pressed = false; // Cờ đánh dấu đã xử lý long press chưa

// --- Helper: Đọc trạng thái nút ---
static bool is_button_active(void)
{
    return gpio_get_level(s_config.gpio_num) == s_config.active_level;
}

// --- ISR Handler ---
static void IRAM_ATTR gpio_isr_handler(void *arg)
{
    BaseType_t hp = pdFALSE;
    if (s_task_handle)
    {
        // Báo cho task biết pin vừa đổi trạng thái
        xTaskNotifyFromISR(s_task_handle, EVT_PIN_CHANGE, eSetBits, &hp);
    }
    if (hp)
        portYIELD_FROM_ISR();
}

// --- Timer Callbacks ---
static void debounce_timer_cb(void *arg)
{
    // Hết giờ debounce -> Báo task kiểm tra lại
    xTaskNotify(s_task_handle, EVT_DEBOUNCE_DONE, eSetBits);
}

static void long_timer_cb(void *arg)
{
    // Hết giờ nhấn giữ -> Báo task xử lý
    xTaskNotify(s_task_handle, EVT_LONG_TIMEOUT, eSetBits);
}

// --- Main Logic Task ---
static void button_task(void *arg)
{
    uint32_t events;
    while (1)
    {
        xTaskNotifyWait(0, UINT32_MAX, &events, portMAX_DELAY);

        // NGAY LẬP TỨC: Tắt bão ngắt Level nếu máy vừa tỉnh từ Light Sleep
        gpio_set_intr_type(s_config.gpio_num, GPIO_INTR_ANYEDGE);

        // 1. ƯU TIÊN XỬ LÝ NHIỄU TRƯỚC
        if (events & EVT_PIN_CHANGE)
        {
            esp_timer_stop(s_debounce_timer);
            esp_timer_start_once(s_debounce_timer, s_config.debounce_ms * 1000);

            // BÍ THUẬT: Nếu đang có nhiễu, hủy bỏ lệnh đọc trạng thái của chu kỳ trước
            events &= ~EVT_DEBOUNCE_DONE;
        }

        // 2. HẾT NHIỄU -> ĐỌC TRẠNG THÁI
        if (events & EVT_DEBOUNCE_DONE)
        {
            bool active = is_button_active();

            if (active && !s_is_pressed)
            {
                // --- BẮT ĐẦU NHẤN ---
                s_is_pressed = true;
                s_is_long_detected = false;
                esp_timer_stop(s_long_timer);
                esp_timer_start_once(s_long_timer, s_config.long_press_ms * 1000);
            }
            else if (!active && s_is_pressed)
            {
                // --- NHẢ NÚT ---
                s_is_pressed = false;
                esp_timer_stop(s_long_timer);

                if (!s_is_long_detected)
                {
                    ESP_LOGI(TAG, "Event: SHORT PRESS");
                    if (s_cb_short)
                        s_cb_short();
                }
            }
        }

        // 3. HẾT GIỜ NHẤN GIỮ
        if (events & EVT_LONG_TIMEOUT)
        {
            // Phải check thêm s_is_pressed để chắc chắn nút chưa bị nhả ra
            if (is_button_active() && s_is_pressed)
            {
                ESP_LOGI(TAG, "Event: LONG PRESS");
                s_is_long_detected = true;
                if (s_cb_long)
                    s_cb_long();
            }
        }
    }
}

esp_err_t app_button_init(app_button_config_t *config)
{
    if (s_task_handle)
        return ESP_OK;
    if (config == NULL)
        return ESP_ERR_INVALID_ARG;
    s_config = *config;
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << s_config.gpio_num),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = (s_config.active_level == 0) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = (s_config.active_level == 1) ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE};
    gpio_config(&io_conf);

    // 2. Tạo Timers
    esp_timer_create_args_t db_cfg = {.callback = debounce_timer_cb, .name = "btn_db"};
    esp_timer_create(&db_cfg, &s_debounce_timer);

    esp_timer_create_args_t long_cfg = {.callback = long_timer_cb, .name = "btn_long"};
    esp_timer_create(&long_cfg, &s_long_timer);

    // 3. Tạo Task
    xTaskCreate(button_task, "btn_task", 3072, NULL, 10, &s_task_handle);

    // 4. Cài đặt ISR
    esp_log_level_set("gpio", ESP_LOG_NONE);
    gpio_install_isr_service(0);
    esp_log_level_set("gpio", ESP_LOG_INFO);
    gpio_isr_handler_add(s_config.gpio_num, gpio_isr_handler, NULL);

    ESP_LOGI(TAG, "Button initialized on GPIO %d", s_config.gpio_num);
    return ESP_OK;
}

void app_button_set_short_press_cb(btn_callback_t cb)
{
    s_cb_short = cb;
}

void app_button_set_long_press_cb(btn_callback_t cb)
{
    s_cb_long = cb;
}