#include "web_portal.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "nvs.h"

#include "wifi_manager.h"
#include "http_server.h"
#include "app_mdns.h"

static const char *TAG = "WEB_PORTAL";

#define WEB_TIMEOUT_MINUTES 5
#define WEB_TIMEOUT_US (WEB_TIMEOUT_MINUTES * 60ULL * 1000000ULL)
#define IS_DEV_MODE 1

static bool s_is_open = false;
static esp_timer_handle_t s_timeout_timer = NULL;

static void stop_portal_internal(void)
{
    ESP_LOGW(TAG, "Stopping Web Portal...");
    nvs_handle_t h;
    if (nvs_open("storage", NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_set_u8(h, "web_mode", 0);
        nvs_commit(h);
        nvs_close(h);
        ESP_LOGI(TAG, "Đã ghi NVS web_mode = 0. Máy đã quay về chế độ an toàn.");
    }
    else
    {
        ESP_LOGE(TAG, "Lỗi không mở được NVS để lưu web_mode");
    }

    stop_webserver();

    wifi_manager_release();

    s_is_open = false;

    ESP_LOGI(TAG, "Web Portal Cleaned Up (Closed).");
}

static void timeout_callback(void *arg)
{
    if (!s_is_open)
        return;

#if IS_DEV_MODE
    ESP_LOGI(TAG, "[DEV_MODE] Bỏ qua Timeout, gia hạn thêm...");
    esp_timer_start_once(s_timeout_timer, WEB_TIMEOUT_US); // Tự đá timer đếm lại
    return;
#endif

    ESP_LOGW(TAG, "Auto-off Timer expired (%d minutes). Closing Portal.", WEB_TIMEOUT_MINUTES);
    stop_portal_internal();
}

esp_err_t web_portal_init(void)
{
    if (s_timeout_timer != NULL)
    {
        ESP_LOGW(TAG, "web_portal_init called twice, ignoring.");
        return ESP_OK;
    }

    const esp_timer_create_args_t targs = {
        .callback = timeout_callback,
        .arg = NULL,
        .name = "portal_timeout",
        .skip_unhandled_events = true // Tối ưu: bỏ qua event cũ nếu hệ thống quá tải
    };

    esp_err_t err = esp_timer_create(&targs, &s_timeout_timer);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to create timer: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "Web Portal Initialized (Timeout: %d mins)", WEB_TIMEOUT_MINUTES);
    return ESP_OK;
}

esp_err_t web_portal_open(void)
{
    if (s_is_open)
    {
        web_portal_kick();
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Opening Web Portal...");

    wifi_manager_retain();

    esp_err_t err = start_webserver();

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Cannot start webserver (%s)", esp_err_to_name(err));
        wifi_manager_stop();
        return err;
    }
    app_mdns_advertise_web(80);
    s_is_open = true;
    web_portal_kick();
    ESP_LOGI(TAG, ">>> PORTAL OPEN SUCCESS <<<");
    return ESP_OK;
}

esp_err_t web_portal_close(void)
{
    if (!s_is_open)
    {
        ESP_LOGW(TAG, "Portal is not open.");
        return ESP_ERR_INVALID_STATE;
    }

    if (s_timeout_timer)
    {
        esp_timer_stop(s_timeout_timer);
    }

    stop_portal_internal();

    return ESP_OK;
}

void web_portal_kick(void)
{
    if (!s_is_open || s_timeout_timer == NULL)
    {
        return;
    }

    esp_timer_stop(s_timeout_timer);
    esp_timer_start_once(s_timeout_timer, WEB_TIMEOUT_US);

    ESP_LOGD(TAG, "Portal timer extended.");
}

bool web_portal_is_open(void)
{
    return s_is_open;
}
