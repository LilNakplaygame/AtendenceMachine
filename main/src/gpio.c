#include "gpio.h"
#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_timer.h"

static const char *TAG = "APP_GPIO";

/* ========= Kiểu event cho nút ========= */
typedef enum
{
    BUTTON_EVT_PRESS,
    BUTTON_EVT_RELEASE,
    BUTTON_EVT_LONG_TIMEOUT
} button_evt_type_t;

typedef struct
{
    button_evt_type_t type;
} button_evt_t;

/* ========= Static state ========= */
static QueueHandle_t s_button_evt_queue = NULL;
static esp_timer_handle_t s_button_long_timer = NULL;
static bool s_button_pressed = false;
static bool s_long_fired = false;

static gpio_button_short_press_cb_t s_short_press_cb = NULL;
static gpio_button_long_press_cb_t s_long_press_cb = NULL;

static bool s_isr_service_installed = false;
static TaskHandle_t s_button_task_handle = NULL;
static TickType_t s_last_edge_tick = 0; // cho debounce

/* ========= Internal helpers ========= */

bool gpio_button_is_pressed(void)
{
    int level = gpio_get_level(WAKE_BUTTON_GPIO);
    // Nút kéo xuống GND khi nhấn: nhấn = 0
    return (level == 0);
}

/* ISR: chỉ đẩy event vào queue */
static void IRAM_ATTR button_isr_handler(void *arg)
{
    int level = gpio_get_level(WAKE_BUTTON_GPIO);
    button_evt_t evt;

    evt.type = (level == 0) ? BUTTON_EVT_PRESS : BUTTON_EVT_RELEASE;

    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    if (s_button_evt_queue)
    {
        xQueueSendFromISR(s_button_evt_queue, &evt, &xHigherPriorityTaskWoken);
    }

    if (xHigherPriorityTaskWoken)
    {
        portYIELD_FROM_ISR();
    }
}

/* Timer: hết BUTTON_LONG_MS nếu vẫn còn nhấn */
static void button_long_timer_cb(void *arg)
{
    button_evt_t evt = {.type = BUTTON_EVT_LONG_TIMEOUT};
    if (s_button_evt_queue)
    {
        xQueueSend(s_button_evt_queue, &evt, 0); // non-blocking
    }
}

/* Task xử lý event + debounce + short/long press */
static void button_event_task(void *arg)
{
    button_evt_t evt;
    ESP_LOGI(TAG, "button_event_task started, long-press=%d ms, debounce=%d ms",
             BUTTON_LONG_MS, BUTTON_DEBOUNCE_MS);

    while (1)
    {
        if (xQueueReceive(s_button_evt_queue, &evt, portMAX_DELAY) != pdTRUE)
        {
            continue;
        }

        // Debounce theo thời gian
        TickType_t now = xTaskGetTickCount();
        uint32_t diff_ms = (now - s_last_edge_tick) * portTICK_PERIOD_MS;
        if (diff_ms < BUTTON_DEBOUNCE_MS && evt.type != BUTTON_EVT_LONG_TIMEOUT)
        {
            // Bỏ qua PRESS/RELEASE đến quá sát nhau (bounce)
            continue;
        }
        s_last_edge_tick = now;

        switch (evt.type)
        {
        case BUTTON_EVT_PRESS:
            ESP_LOGD(TAG, "BUTTON: PRESS");
            s_button_pressed = true;
            s_long_fired = false;

            if (s_button_long_timer)
            {
                esp_timer_stop(s_button_long_timer); // cho chắc
                esp_timer_start_once(s_button_long_timer,
                                     (uint64_t)BUTTON_LONG_MS * 1000ULL);
            }
            break;

        case BUTTON_EVT_RELEASE:
            ESP_LOGD(TAG, "BUTTON: RELEASE");
            s_button_pressed = false;

            if (s_button_long_timer)
            {
                esp_timer_stop(s_button_long_timer);
            }

            // Nếu chưa long-press -> đây là short press
            if (!s_long_fired && s_short_press_cb)
            {
                ESP_LOGI(TAG, "BUTTON: SHORT PRESS");
                s_short_press_cb();
            }
            break;

        case BUTTON_EVT_LONG_TIMEOUT:
            if (s_button_pressed && !s_long_fired)
            {
                s_long_fired = true;
                ESP_LOGI(TAG, "BUTTON: LONG PRESS detected (%d ms)", BUTTON_LONG_MS);

                if (s_long_press_cb)
                {
                    s_long_press_cb();
                }
            }
            break;

        default:
            break;
        }
    }
}

/* ========= Public API ========= */

esp_err_t gpio_button_init(void)
{
    esp_err_t err;

    // Không init lại nhiều lần
    if (s_button_task_handle != NULL)
    {
        ESP_LOGW(TAG, "gpio_button_init called multiple times, ignoring");
        return ESP_OK;
    }

    // 1) Cấu hình GPIO input + pull-up (nút kéo xuống GND)
    gpio_config_t io_conf = {
        .pin_bit_mask = 1ULL << WAKE_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    err = gpio_config(&io_conf);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "gpio_config failed for GPIO %d: %s",
                 WAKE_BUTTON_GPIO, esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "Button GPIO %d initialized (input + pull-up)", WAKE_BUTTON_GPIO);

    // 2) Tạo queue
    if (!s_button_evt_queue)
    {
        s_button_evt_queue = xQueueCreate(10, sizeof(button_evt_t));
        if (!s_button_evt_queue)
        {
            ESP_LOGE(TAG, "Failed to create button event queue");
            return ESP_ERR_NO_MEM;
        }
    }

    // 3) Tạo timer long-press
    if (!s_button_long_timer)
    {
        const esp_timer_create_args_t targs = {
            .callback = button_long_timer_cb,
            .arg = NULL,
            .name = "btn_long"};
        err = esp_timer_create(&targs, &s_button_long_timer);
        if (err != ESP_OK)
        {
            ESP_LOGE(TAG, "esp_timer_create failed: %s", esp_err_to_name(err));
            return err;
        }
    }

    // 4) Cài ISR service (chỉ 1 lần)
    if (!s_isr_service_installed)
    {
        err = gpio_install_isr_service(0);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
        {
            ESP_LOGE(TAG, "gpio_install_isr_service failed: %s", esp_err_to_name(err));
            return err;
        }
        s_isr_service_installed = true;
    }

    // 5) Bật interrupt cạnh cho chân nút
    err = gpio_set_intr_type(WAKE_BUTTON_GPIO, GPIO_INTR_ANYEDGE);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "gpio_set_intr_type failed: %s", esp_err_to_name(err));
        return err;
    }

    err = gpio_isr_handler_add(WAKE_BUTTON_GPIO, button_isr_handler, NULL);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    {
        ESP_LOGE(TAG, "gpio_isr_handler_add failed: %s", esp_err_to_name(err));
        return err;
    }

    // 6) Tạo task xử lý event
    if (!s_button_task_handle)
    {
        BaseType_t ok = xTaskCreate(
            button_event_task,
            "button_event_task",
            4096,
            NULL,
            5,
            &s_button_task_handle);
        if (ok != pdPASS)
        {
            ESP_LOGE(TAG, "Failed to create button_event_task");
            s_button_task_handle = NULL;
            return ESP_FAIL;
        }
    }

    ESP_LOGI(TAG, "gpio_button_init done");
    return ESP_OK;
}

esp_err_t gpio_enable_ext0_wakeup_on_button(void)
{
    // EXT0 wakeup: wake khi GPIO = LOW (nút nhấn)
    esp_err_t err = esp_sleep_enable_ext0_wakeup(WAKE_BUTTON_GPIO, 0);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "esp_sleep_enable_ext0_wakeup failed for GPIO %d: %s",
                 WAKE_BUTTON_GPIO, esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG,
             "EXT0 wakeup enabled on GPIO %d (wake when level=0 / button pressed)",
             WAKE_BUTTON_GPIO);
    return ESP_OK;
}

void gpio_button_set_short_press_callback(gpio_button_short_press_cb_t cb)
{
    s_short_press_cb = cb;
}

void gpio_button_set_long_press_callback(gpio_button_long_press_cb_t cb)
{
    s_long_press_cb = cb;
}
