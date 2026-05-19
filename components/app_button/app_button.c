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
        // Chờ sự kiện vô thời hạn
        xTaskNotifyWait(0, UINT32_MAX, &events, portMAX_DELAY);

        // 1. Có thay đổi ở chân GPIO (ISR)
        if (events & EVT_PIN_CHANGE)
        {
            // Reset timer debounce mỗi khi tín hiệu rung
            esp_timer_stop(s_debounce_timer);
            esp_timer_start_once(s_debounce_timer, s_config.debounce_ms * 1000);
        }

        // 2. Hết thời gian Debounce (Tín hiệu đã ổn định)
        if (events & EVT_DEBOUNCE_DONE)
        {
            if (is_button_active())
            {
                // --- NHẤN XUỐNG (PRESS) ---
                if (!s_is_pressed) // Chỉ kích hoạt khi TRƯỚC ĐÓ chưa nhấn
                {
                    ESP_LOGD(TAG, "Pressed");
                    s_is_pressed = true; // Khóa lại, không cho rung tay kích hoạt lần nữa
                    s_is_long_detected = false;

                    // Bắt đầu đếm giờ Long Press 1 lần duy nhất
                    esp_timer_stop(s_long_timer);
                    esp_timer_start_once(s_long_timer, s_config.long_press_ms * 1000);
                }
            }
            else
            {
                // --- NHẢ RA (RELEASE) ---
                if (s_is_pressed) // Đang nhấn mà nhả ra thì mới tính
                {
#if DEBUG_BUTTON
                    ESP_LOGD(TAG, "Released");
#endif
                    s_is_pressed = false;         // Mở khóa cho lần bấm tiếp theo
                    esp_timer_stop(s_long_timer); // Hủy đếm long press

                    // Nếu chưa từng long press thì đây là short press
                    if (!s_is_long_detected)
                    {
#if DEBUG_BUTTON
                        ESP_LOGI(TAG, "Event: SHORT PRESS");
#endif
                        if (s_cb_short)
                            s_cb_short();
                    }
                }
            }
        }

        // 3. Hết thời gian Long Press
        if (events & EVT_LONG_TIMEOUT)
        {
            // Kiểm tra chắc chắn nút vẫn đang giữ
            if (is_button_active())
            {
                ESP_LOGI(TAG, "Event: LONG PRESS");
                s_is_long_detected = true; // Đánh dấu để khi nhả ra không tính là short nữa
                if (s_cb_long)
                    s_cb_long();
            }
        }
    }
}

// --- Init Function ---
esp_err_t app_button_init(app_button_config_t *config)
{
    if (s_task_handle)
        return ESP_OK; // Đã init rồi thì thôi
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
    gpio_install_isr_service(0);
    gpio_isr_handler_add(s_config.gpio_num, gpio_isr_handler, NULL);

    // Enable Wakeup nếu cần
    if (s_config.active_level == 0)
    {
        esp_sleep_enable_ext0_wakeup(s_config.gpio_num, 0);
    }
    else
    {
        esp_sleep_enable_ext0_wakeup(s_config.gpio_num, 1);
    }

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