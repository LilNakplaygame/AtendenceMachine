#include "sdkconfig.h"
#include "mdns_helper.h"
#include "mdns.h"
#include "esp_log.h"
#include "esp_err.h"
#include <stdbool.h>

static const char *TAG = "mDNS";
static bool s_started = false;

esp_err_t mdns_start_once(void)
{
    if (s_started)
        return ESP_OK;

    esp_err_t err = mdns_init();
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "mdns_init failed: %s", esp_err_to_name(err));
        return err;
    }

    err = mdns_hostname_set(CONFIG_APP_MDNS_HOSTNAME);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "hostname_set failed: %s", esp_err_to_name(err));
        return err;
    }

    err = mdns_instance_name_set(CONFIG_APP_MDNS_INSTANCE);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "instance_set failed: %s", esp_err_to_name(err));
        return err;
    }

    s_started = true;
    ESP_LOGI(TAG, "mDNS started: %s.local (%s)", CONFIG_APP_MDNS_HOSTNAME, CONFIG_APP_MDNS_INSTANCE);
    return ESP_OK;
}

esp_err_t mdns_advertise_service_http(uint16_t port)
{
    esp_err_t err = mdns_start_once();
    if (err != ESP_OK)
        return err;

    // add service hoặc cập nhật port nếu đã tồn tại
    err = mdns_service_add(NULL, "_http", "_tcp", port, NULL, 0);
    if (err == ESP_ERR_INVALID_STATE)
    {
        err = mdns_service_port_set("_http", "_tcp", port);
        if (err != ESP_OK)
        {
            ESP_LOGW(TAG, "port_set failed: %s", esp_err_to_name(err));
            return err;
        }
    }
    else if (err != ESP_OK)
    {
        ESP_LOGW(TAG, "mdns_service_add(_http) failed: %s", esp_err_to_name(err));
        return err;
    }

    // Instance riêng cho service (tùy chọn)
    (void)mdns_service_instance_name_set("_http", "_tcp", "ESP32 Web UI");

    // TXT record: ép kiểu (char*) để khớp prototype
    mdns_txt_item_t txt[] = {
        {(char *)"path", (char *)"/"},
        {(char *)"board", (char *)"esp32"},
        {(char *)"ver", (char *)"1.0"},
    };
    (void)mdns_service_txt_set("_http", "_tcp", txt, sizeof(txt) / sizeof(txt[0]));

    ESP_LOGI(TAG, "mDNS HTTP service announced on port %u", port);
    return ESP_OK;
}

void mdns_stop(void)
{
    if (!s_started)
        return;
    mdns_free();
    s_started = false;
    ESP_LOGI(TAG, "mDNS stopped");
}

esp_err_t mdns_restart(void)
{
    ESP_LOGI(TAG, "mDNS restart requested");
    mdns_stop();
    return mdns_start_once();
}
