#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif
    void wifi_manager_init(void);

    esp_err_t wifi_manager_connect_new(const char *ssid, const char *password);

    esp_err_t wifi_manager_trigger_scan(void);
    char *wifi_manager_get_results(void);

    void wifi_manager_get_ssid(char *buf, size_t len);
    void wifi_manager_get_ip(char *buf, size_t len);
    bool wifi_manager_is_internet_connected(void);
    esp_err_t wifi_manager_wait_connected(uint32_t timeout_ms);
    void wifi_manager_stop(void);
    void wifi_manager_start(void);
    void wifi_manager_retain(void);
    void wifi_manager_release(void);
    bool wifi_manager_is_connected(void);
    void wifi_manager_connect_if_offline(void);

#ifdef __cplusplus
}
#endif

#endif // WIFI_MANAGER_H