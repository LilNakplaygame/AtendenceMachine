#ifndef WIFI_H
#define WIFI_H

#include "esp_err.h"
#include <stddef.h>
#include <stdbool.h> // For bool type

#define WIFI_SSID "KTMT - SinhVien"
#define WIFI_PASS "sinhvien"
#define WIFI_MAX_RETRY 5
#define ESP_WIFI_AP_SSID "ATTENDENCE MACHINE"
#define ESP_WIFI_CHANNEL 1
#define ESP_WIFI_AP_PASS ""
#define MAX_STA_CONNECTION 4
#define DEFAULT_SCAN_LIST_SIZE 5

void wifi_init(void);
esp_err_t Connect_New_Wifi(const char nssid[], const char npass[]);
esp_err_t Scan_Wifi(char *str, size_t len);
void Get_SSID(char *str, size_t len);
void Get_IP(char *str, size_t len);
bool is_internet_connected(void);
esp_err_t wifi_enter_sleep_mode(void);
esp_err_t wifi_wake_up(void);
esp_err_t wifi_enter_deep_sleep_until(int hour, int minute);

#endif