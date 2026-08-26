#include "web_portal.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "wifi_manager.h"
#include "http_server.h"
#include "app_mdns.h"
#include "app_ui.h"

static const char *TAG = "WEB_PORTAL";

#define AP_TIMEOUT_MINUTES 5
#define AP_TIMEOUT_US (AP_TIMEOUT_MINUTES * 60ULL * 1000000ULL)

static bool s_web_is_initialized = false;
static bool s_ap_is_open = false; // Chỉ quản lý sóng SoftAP
static esp_timer_handle_t s_timeout_timer = NULL;

// Hàm tự động gọi khi hết 5 phút
static void ap_timeout_callback(void *arg)
{
    if (!s_ap_is_open)
        return;

    ESP_LOGW(TAG, "⏰ Hết %d phút! Tự động đánh sập SoftAP và Web Server để tiết kiệm Pin.", AP_TIMEOUT_MINUTES);

    stop_webserver();
    wifi_manager_release();
    s_ap_is_open = false;

    app_ui_send_event(UI_EVT_IDLE, NULL, NULL, "SoftAP Closed!");
}

esp_err_t web_portal_init(void)
{
    if (s_web_is_initialized)
        return ESP_OK;

    const esp_timer_create_args_t targs = {
        .callback = ap_timeout_callback,
        .arg = NULL,
        .name = "ap_timeout",
        .skip_unhandled_events = true};
    esp_timer_create(&targs, &s_timeout_timer);

    s_web_is_initialized = true;
    ESP_LOGI(TAG, "✅ Web Portal Initialized (Web Server is OFF by default)!");
    return ESP_OK;
}

esp_err_t web_portal_open(void)
{
    if (start_webserver() != ESP_OK)
    {
        ESP_LOGE(TAG, "Lỗi không thể bật Web Server!");
    }
    else
    {
        app_mdns_advertise_web(80);
    }

    if (s_ap_is_open)
    {
        web_portal_kick();
        return ESP_OK;
    }

    ESP_LOGI(TAG, "🚨 Bật sóng Wi-Fi khẩn cấp (SoftAP)...");

    wifi_manager_retain();

    s_ap_is_open = true;
    web_portal_kick(); // Kích hoạt đếm ngược 5 phút

    return ESP_OK;
}

void web_portal_kick(void)
{
    if (!s_ap_is_open || s_timeout_timer == NULL)
        return;

    esp_timer_stop(s_timeout_timer);
    esp_timer_start_once(s_timeout_timer, AP_TIMEOUT_US);
}

// Hàm đóng SoftAP thủ công (Ví dụ: Chuyển mạng thành công)
esp_err_t web_portal_close(void)
{
    if (!s_ap_is_open)
        return ESP_OK;

    if (s_timeout_timer)
        esp_timer_stop(s_timeout_timer);

    stop_webserver();
    wifi_manager_release();
    s_ap_is_open = false;
    ESP_LOGI(TAG, "Đã đóng SoftAP và Web Server thủ công.");
    return ESP_OK;
}

bool web_portal_is_open(void)
{
    return s_ap_is_open;
}