#ifndef APP_MDNS_H
#define APP_MDNS_H

#include "esp_err.h"
#include <stdint.h>

/**
 * @brief Khởi tạo mDNS, đặt hostname.
 * @param hostname Tên định danh trên mạng (VD: attendance-device)
 * @param friendly_name Tên hiển thị (VD: ESP32 Timekeeper)
 */
esp_err_t app_mdns_init(const char *hostname, const char *friendly_name);

/**
 * @brief Bắt đầu quảng bá dịch vụ HTTP (Web Server)
 * @param port Port của Web Server (thường là 80)
 */
esp_err_t app_mdns_advertise_web(uint16_t port);

/**
 * @brief Dừng mDNS service (dùng khi OTA hoặc reset wifi)
 */
void app_mdns_stop(void);
void app_mdns_refresh(void);

#endif // APP_MDNS_H