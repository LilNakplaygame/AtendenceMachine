#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "mdns.h"
#include "mywifi.h"
#include "http_server.h"
#include "mdns_helper.h"
#include "time_sync.h"
#include "gpio.h"
#include "app_logic.h"
#include "http_client.h"
#include "cJSON.h"
#include "sync_service.h"
#include "time_sync.h"
#include "as608.h"

static const char *TAG = "MAIN";

void app_main(void)
{
    time_sync_init();
    app_logic_init();
    sync_service_init();
    wifi_init();
    wifi_connect_blocking(15000);

    esp_err_t err = mdns_start_once();

    if (err == ESP_OK)
    {
        // Quảng bá HTTP server luôn (ví dụ port 80)
        mdns_advertise_service_http(80);
    }

    // 5. Khởi động HTTP Server - Sử dụng start_webserver
    esp_err_t server_err = start_webserver(); // ← Đúng kiểu esp_err_t
    if (server_err == ESP_OK)                 // ← Check esp_err_t thay vì NULL
    {
        ESP_LOGI(TAG, " HTTP Server started");

        // Hiển thị thông tin kết nối
        char ssid[33] = {0};
        char ip[16] = {0};
        Get_SSID(ssid, sizeof(ssid));
        Get_IP(ip, sizeof(ip));

        ESP_LOGI(TAG, "========================================");
        ESP_LOGI(TAG, "Access Points:");
        ESP_LOGI(TAG, "  AP Mode: http://192.168.4.1");
        if (strlen(ssid) > 0)
        {
            ESP_LOGI(TAG, "  STA Mode (WiFi: %s): http://%s", ssid, ip);
        }
        ESP_LOGI(TAG, "  mDNS: http://attendance-device.local");
        ESP_LOGI(TAG, "========================================");
    }
    else
    {
        ESP_LOGE(TAG, "[✗] HTTP Server failed: %s", esp_err_to_name(server_err));
    }
    vTaskDelay(pdMS_TO_TICKS(10000));
}