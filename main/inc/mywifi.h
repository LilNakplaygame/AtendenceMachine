#ifndef WIFI_H
#define WIFI_H

#include "esp_err.h"
#include <stddef.h>
#include <stdbool.h> // For bool type

void wifi_init(void);
esp_err_t wifi_start(void);
esp_err_t wifi_stop(void);
esp_err_t Connect_New_Wifi(const char nssid[], const char npass[]);
esp_err_t Scan_Wifi(char *str, size_t len);
void Get_SSID(char *str, size_t len);
void Get_IP(char *str, size_t len);
bool is_internet_connected(void);
esp_err_t wifi_wait_connected(uint32_t timeout_ms);
void wifi_debug_print_sta_ip(void);

#endif
