#include "web_portal.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "mywifi.h"
#include "http_server.h"

static const char *TAG = "WEB_PORTAL";

#define WEB_TIMEOUT_MINUTES 5
#define WEB_TIMEOUT_US (WEB_TIMEOUT_MINUTES * 60ULL * 1000000ULL)

/* ===== State ===== */
static bool s_portal_open = false;
static esp_timer_handle_t s_portal_timer = NULL;

/* ===== Timer callback: auto tắt portal + WiFi ===== */
static void web_portal_timeout_cb(void *arg)
{
    if (!s_portal_open)
    {
        return;
    }

    ESP_LOGI(TAG, "Timeout %d phút -> STOP web server & WiFi",
             WEB_TIMEOUT_MINUTES);

    // Tắt HTTP server
    stop_webserver();

    // Tắt WiFi (hoặc có thể dùng wifi_enter_sleep_mode tuỳ thiết kế)
    wifi_stop();

    s_portal_open = false;
}

/* ===== Public API ===== */

esp_err_t web_portal_init(void)
{
    if (s_portal_timer != NULL)
    {
        ESP_LOGW(TAG, "web_portal_init called more than once, ignoring");
        return ESP_OK;
    }

    const esp_timer_create_args_t targs = {
        .callback = web_portal_timeout_cb,
        .arg = NULL,
        .name = "web_timeout",
    };

    esp_err_t err = esp_timer_create(&targs, &s_portal_timer);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "esp_timer_create failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "web_portal_init done (timeout=%d phút)", WEB_TIMEOUT_MINUTES);
    return ESP_OK;
}

bool web_portal_is_open(void)
{
    return s_portal_open;
}

esp_err_t web_portal_open(void)
{
    if (s_portal_open)
    {
        ESP_LOGW(TAG, "web_portal_open: portal đã mở rồi");
        return ESP_ERR_INVALID_STATE;
    }

    // 1) Đảm bảo có WiFi
    esp_err_t err = wifi_connect_blocking(8000); // chờ tối đa 8s
    if (err != ESP_OK)
    {
        ESP_LOGW(TAG, "WiFi connect failed: %s", esp_err_to_name(err));
        return err;
    }

    // 2) Start HTTP server
    err = start_webserver(); // hàm của m trong http_server.c
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "start_webserver failed: %s", esp_err_to_name(err));
        // (optional) wifi_stop(); // nếu muốn rollback luôn
        return err;
    }

    s_portal_open = true;
    ESP_LOGI(TAG, "Web portal OPEN, auto-off nếu im lặng trong %d phút",
             WEB_TIMEOUT_MINUTES);

    // 3) Hẹn timeout
    if (s_portal_timer)
    {
        esp_timer_stop(s_portal_timer);
        esp_timer_start_once(s_portal_timer, WEB_TIMEOUT_US);
    }

    return ESP_OK;
}

esp_err_t web_portal_close(void)
{
    if (!s_portal_open)
    {
        ESP_LOGW(TAG, "web_portal_close: portal chưa mở");
        return ESP_ERR_INVALID_STATE;
    }

    // Tắt HTTP server
    stop_webserver();

    // Tắt WiFi
    wifi_stop();

    // Dừng timer
    if (s_portal_timer)
    {
        esp_timer_stop(s_portal_timer);
    }

    s_portal_open = false;
    ESP_LOGI(TAG, "Web portal CLOSED");
    return ESP_OK;
}

void web_portal_kick(void)
{
    if (!s_portal_open || !s_portal_timer)
    {
        return;
    }

    // Reset timeout: mỗi request → đếm lại 5 phút
    esp_timer_stop(s_portal_timer);
    esp_timer_start_once(s_portal_timer, WEB_TIMEOUT_US);
    // ESP_LOGD(TAG, "web_portal_kick: extend timeout");
}
