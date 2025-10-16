#include "sdkconfig.h"
#include "mdns_helper.h"
#include "mdns.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_wifi.h"
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
static const char *TAG = "mDNS";
static bool is_mdns_running = false;
static uint16_t advertised_port = 0;

esp_err_t mdns_start_once(void)
{
    if (is_mdns_running)
    {
        ESP_LOGW(TAG, "mDNS already running");
        return ESP_OK;
    }
    ESP_LOGI(TAG, "Starting mDNS service for AP+STA mode");
    esp_err_t ret = mdns_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to initialize mDNS (%s)", esp_err_to_name(ret));
        return ret;
    }

    ret = mdns_hostname_set(CONFIG_APP_MDNS_HOSTNAME);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to set mDNS hostname (%s)", esp_err_to_name(ret));
        mdns_free();
        return ret;
    }

    ret = mdns_instance_name_set(CONFIG_APP_MDNS_INSTANCE);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to set mDNS instance name (%s)", esp_err_to_name(ret));
        mdns_free();
        return ret;
    }

    // Check và log WiFi mode để support dual interface
    wifi_mode_t mode;
    esp_wifi_get_mode(&mode);

    if (mode == WIFI_MODE_APSTA || mode == WIFI_MODE_AP)
    {
        ESP_LOGI(TAG, "mDNS enabled for AP interface (192.168.4.1)");
    }

    if (mode == WIFI_MODE_APSTA || mode == WIFI_MODE_STA)
    {
        ESP_LOGI(TAG, "mDNS enabled for STA interface");
    }

    is_mdns_running = true;
    ESP_LOGI(TAG, "mDNS started: %s.local (%s)", CONFIG_APP_MDNS_HOSTNAME, CONFIG_APP_MDNS_INSTANCE);
    ESP_LOGI(TAG, "Accessible from both AP and STA networks");
    return ESP_OK;
}

esp_err_t mdns_advertise_service_http(uint16_t port)
{
    if (!is_mdns_running)
    {
        ESP_LOGE(TAG, "mDNS not started yet");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Advertising mDNS HTTP service on port %u (all interfaces)", port);
    advertised_port = port;

    // Enhanced TXT records với network info
    mdns_txt_item_t txt_records[] = {
        {"version", "1.0"},
        {"device", "attendance"},
        {"vendor", "ESP32"},
        {"model", "ESP32-AttendanceDevice"},
        {"networks", "ap_sta"},
        {"ap_ip", "192.168.4.1"}};

    esp_err_t ret = mdns_service_add(NULL, "_http", "_tcp", port, txt_records, sizeof(txt_records) / sizeof(txt_records[0]));
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "HTTP service advertised successfully on all interfaces");
        ESP_LOGI(TAG, "Service discoverable as: %s._http._tcp.local", CONFIG_APP_MDNS_HOSTNAME);
        ESP_LOGI(TAG, "Accessible from:");
        ESP_LOGI(TAG, "  - AP network: http://192.168.4.1/");
        ESP_LOGI(TAG, "  - STA network: http://%s.local/", CONFIG_APP_MDNS_HOSTNAME);
    }
    else
    {
        ESP_LOGE(TAG, "Failed to advertise HTTP service (%s)", esp_err_to_name(ret));
    }
    return ret;
}

void mdns_stop(void)
{
    if (!is_mdns_running)
    {
        ESP_LOGW(TAG, "mDNS not running");
        return;
    }
    ESP_LOGI(TAG, "Stopping mDNS service");
    mdns_free();
    is_mdns_running = false;
    ESP_LOGI(TAG, "mDNS stopped");
}

esp_err_t mdns_restart(void)
{
    ESP_LOGI(TAG, "Restarting mDNS service for dual interface");

    // Get current WiFi mode
    wifi_mode_t mode;
    esp_wifi_get_mode(&mode);
    ESP_LOGI(TAG, "Current WiFi mode: %s",
             mode == WIFI_MODE_STA ? "STA" : mode == WIFI_MODE_AP  ? "AP"
                                         : mode == WIFI_MODE_APSTA ? "AP+STA"
                                                                   : "NULL");

    // Force stop mDNS nếu đang chạy
    if (is_mdns_running)
    {
        ESP_LOGI(TAG, "Stopping existing mDNS service");
        mdns_free(); // Force cleanup
        is_mdns_running = false;
        vTaskDelay(pdMS_TO_TICKS(2000)); // Tăng delay cho dual interface
    }

    // Start mDNS mới với dual interface support
    esp_err_t ret = mdns_start_once();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to restart mDNS (%s)", esp_err_to_name(ret));
        return ret;
    }

    // Re-advertise HTTP service nếu có
    if (advertised_port > 0)
    {
        vTaskDelay(pdMS_TO_TICKS(500)); // Delay lâu hơn cho dual interface
        ret = mdns_advertise_service_http(advertised_port);
        if (ret != ESP_OK)
        {
            ESP_LOGW(TAG, "Failed to re-advertise HTTP service (%s)", esp_err_to_name(ret));
        }
    }

    ESP_LOGI(TAG, "mDNS restarted successfully on all interfaces");
    return ESP_OK;
}

bool mdns_is_running(void)
{
    return is_mdns_running;
}
