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
static const char *TAG = "MAIN";

void app_main(void)
{
    nvs_flash_init(); // 1. Chuẩn bị NVS

    app_logic_init();

    wifi_init();                  // 2. Init Wi-Fi (AP + STA)
    wifi_connect_blocking(15000); // 3. Kết nối STA sớm (nếu có cấu hình)

    http_client_init(); // 4. Đọc URL GAS từ NVS (không cần Wi-Fi, nhưng để sau wifi_connect cũng được)

    time_sync_init(); // 5. Setup NTP, sync khi có Wi-Fi

    sync_service_init(); // 6. Tạo task upload, nhưng task phải tự chờ Wi-Fi + time sync

    mdns_start_once(); // 7. mDNS (nếu cần)
    mdns_advertise_service_http(80);

    start_webserver(); // 8. HTTP server cho UI
}
