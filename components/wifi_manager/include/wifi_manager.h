#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Khởi tạo WiFi stack (NVS, Netif, Event Loop) và chạy Dual Mode (AP + STA)
     */
    void wifi_manager_init(void);

    /**
     * @brief Kết nối tới một WiFi mới và lưu vào NVS nếu thành công
     * @param ssid Tên WiFi
     * @param password Mật khẩu
     * @return ESP_OK nếu kết nối thành công, ESP_FAIL hoặc ESP_ERR_TIMEOUT nếu thất bại
     */
    esp_err_t wifi_manager_connect_new(const char *ssid, const char *password);

    /**
     * @brief Scan các mạng WiFi xung quanh và trả về chuỗi JSON
     * @param json_buf Buffer để chứa chuỗi JSON
     * @param len Độ dài của buffer
     * @return ESP_OK nếu thành công
     */
    esp_err_t wifi_manager_trigger_scan(void);
    char *wifi_manager_get_results(void);
    /**
     * @brief Lấy SSID đang kết nối
     */
    void wifi_manager_get_ssid(char *buf, size_t len);

    /**
     * @brief Lấy địa chỉ IP hiện tại
     */
    void wifi_manager_get_ip(char *buf, size_t len);

    bool wifi_manager_is_internet_connected(void);

    esp_err_t wifi_manager_wait_connected(uint32_t timeout_ms);

    void wifi_manager_stop(void);

    void wifi_manager_start(void);
    void wifi_manager_retain(void);
    void wifi_manager_release(void);

#ifdef __cplusplus
}
#endif

#endif // WIFI_MANAGER_H