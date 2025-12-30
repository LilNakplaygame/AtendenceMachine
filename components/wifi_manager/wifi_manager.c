#include "wifi_manager.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_mac.h"
#include "ping/ping_sock.h"
#include "cJSON.h"
#include "app_mdns.h"

/* ============================================================ */
/* ================== DEBUG CONFIGURATION ===================== */
/* ============================================================ */

// Set 1 để BẬT log, 0 để TẮT toàn bộ log của module này
#define DEBUG_WIFI_MANAGER 1

static const char *TAG = "WIFI_MGR";

#if DEBUG_WIFI_MANAGER
#define WIFI_LOGI(format, ...) ESP_LOGI(TAG, format, ##__VA_ARGS__)
#define WIFI_LOGW(format, ...) ESP_LOGW(TAG, format, ##__VA_ARGS__)
#define WIFI_LOGE(format, ...) ESP_LOGE(TAG, format, ##__VA_ARGS__)
#else
// Khi tắt debug, code log sẽ bị xóa khỏi chương trình, tiết kiệm bộ nhớ
#define WIFI_LOGI(format, ...) ((void)0)
#define WIFI_LOGW(format, ...) ((void)0)
// Lưu ý: Thường thì LOG ERROR (Lỗi nghiêm trọng) vẫn nên giữ lại ngay cả khi tắt debug
// Nhưng nếu bạn muốn tắt sạch sẽ thì dùng dòng dưới:
#define WIFI_LOGE(format, ...) ((void)0)
#endif

/* ============================================================ */

/* --- Config Defaults --- */
#define DEFAULT_STA_SSID "câm"
#define DEFAULT_STA_PASS "24042006"
#define DEFAULT_AP_SSID "ATTENDENCE MACHINE"
#define DEFAULT_AP_PASS ""
#define MAX_RETRY 3
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT BIT1

static EventGroupHandle_t s_wifi_event_group;
static esp_netif_t *s_netif_sta = NULL;
static int s_retry_num = 0;
static int s_wifi_user_count = 0;
static SemaphoreHandle_t s_wifi_mutex = NULL;

/* --- Ping Callback --- */
static void test_on_ping_success(esp_ping_handle_t hdl, void *args)
{
    bool *is_connected = (bool *)args;
    *is_connected = true;
}

static void test_on_ping_timeout(esp_ping_handle_t hdl, void *args)
{
    bool *is_connected = (bool *)args;
    *is_connected = false;
}

/* --- Event Handler --- */
static void event_handler(void *arg, esp_event_base_t event_base,
                          int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START)
    {
        WIFI_LOGI("Station start -> connecting...");
        esp_wifi_connect();
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED)
    {
        if (s_retry_num < MAX_RETRY)
        {
            esp_wifi_connect();
            s_retry_num++;
            WIFI_LOGW("Retry connect to AP (%d/%d)", s_retry_num, MAX_RETRY);
        }
        else
        {
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
            WIFI_LOGE("Connect to AP failed after max retries");
        }
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
    else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP)
    {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        WIFI_LOGI("Got IP: " IPSTR, IP2STR(&event->ip_info.ip));
        esp_netif_set_default_netif(s_netif_sta);
        WIFI_LOGI("Set Default Netif to STA");
        app_mdns_refresh();
        s_retry_num = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STACONNECTED)
    {
        wifi_event_ap_staconnected_t *event = (wifi_event_ap_staconnected_t *)event_data;
        WIFI_LOGI("Station " MACSTR " joined, AID=%d", MAC2STR(event->mac), event->aid);
        app_mdns_refresh();
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STADISCONNECTED)
    {
        wifi_event_ap_stadisconnected_t *event = (wifi_event_ap_stadisconnected_t *)event_data;
        WIFI_LOGI("Station " MACSTR " left, AID=%d", MAC2STR(event->mac), event->aid);
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_START)
    {
        WIFI_LOGI("SoftAP started. IP default: 192.168.4.1");
        app_mdns_refresh();
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STOP)
    {
        WIFI_LOGI("SoftAP stopped");
    }
}

/* --- Internal Helper --- */
static void wifi_init_softap(void)
{
    esp_netif_create_default_wifi_ap();
    wifi_config_t wifi_config = {
        .ap = {
            .ssid = DEFAULT_AP_SSID,
            .ssid_len = strlen(DEFAULT_AP_SSID),
            .channel = 1,
            .password = DEFAULT_AP_PASS,
            .max_connection = 4,
            .authmode = (strlen(DEFAULT_AP_PASS) == 0) ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {.required = false},
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config));
    WIFI_LOGI("SoftAP init finished. SSID:%s", DEFAULT_AP_SSID);
}

static void wifi_init_sta(void)
{
    s_netif_sta = esp_netif_create_default_wifi_sta();

    wifi_config_t wifi_config;
    if (esp_wifi_get_config(WIFI_IF_STA, &wifi_config) == ESP_OK && strlen((char *)wifi_config.sta.ssid) > 0)
    {
        WIFI_LOGI("Found saved config, connecting to: %s", wifi_config.sta.ssid);
    }
    else
    {
        WIFI_LOGI("No saved config, using default: %s", DEFAULT_STA_SSID);
        memset(&wifi_config, 0, sizeof(wifi_config));
        strcpy((char *)wifi_config.sta.ssid, DEFAULT_STA_SSID);
        strcpy((char *)wifi_config.sta.password, DEFAULT_STA_PASS);
        wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    }
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
}

/* --- Public Functions --- */

void wifi_manager_init(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    s_wifi_mutex = xSemaphoreCreateMutex();
    s_wifi_user_count = 0;

    s_wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    wifi_init_softap();
    wifi_init_sta();

    // ESP_ERROR_CHECK(esp_wifi_start());
    // WIFI_LOGI("WiFi Manager Started");
    WIFI_LOGI("WiFi Manager Initialized");
}

esp_err_t wifi_manager_connect_new(const char *ssid, const char *password)
{
    wifi_config_t wifi_config = {0};
    strlcpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid));
    if (password)
    {
        strlcpy((char *)wifi_config.sta.password, password, sizeof(wifi_config.sta.password));
    }
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    WIFI_LOGI("Attempting to connect to new SSID: %s", ssid);

    esp_wifi_disconnect();
    s_retry_num = 0;
    xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    esp_wifi_connect();

    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
                                           WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                                           pdFALSE, pdFALSE,
                                           pdMS_TO_TICKS(10000));

    if (bits & WIFI_CONNECTED_BIT)
    {
        WIFI_LOGI("Connected to %s! Saving to NVS...", ssid);
        esp_wifi_set_storage(WIFI_STORAGE_FLASH);
        esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
        esp_wifi_set_storage(WIFI_STORAGE_RAM);
        return ESP_OK;
    }

    WIFI_LOGE("Failed to connect to %s", ssid);
    return ESP_FAIL;
}

esp_err_t wifi_manager_scan(char *json_buf, size_t len)
{
    WIFI_LOGI("Starting WiFi Scan...");
    wifi_scan_config_t scan_config = {.show_hidden = true, .scan_type = WIFI_SCAN_TYPE_ACTIVE};

    esp_err_t ret = esp_wifi_scan_start(&scan_config, true);
    if (ret != ESP_OK)
        return ret;

    uint16_t ap_count = 0;
    esp_wifi_scan_get_ap_num(&ap_count);
    WIFI_LOGI("Scan done. Found %d APs", ap_count);

    if (ap_count > 10)
        ap_count = 10;
    wifi_ap_record_t *ap_list = (wifi_ap_record_t *)malloc(sizeof(wifi_ap_record_t) * ap_count);

    if (!ap_list)
        return ESP_ERR_NO_MEM;

    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_records(&ap_count, ap_list));

    cJSON *root = cJSON_CreateObject();
    cJSON *ssid_array = cJSON_CreateArray();
    cJSON_AddItemToObject(root, "SSID", ssid_array);

    for (int i = 0; i < ap_count; i++)
    {
        cJSON_AddItemToArray(ssid_array, cJSON_CreateString((char *)ap_list[i].ssid));
    }

    char *json_str = cJSON_PrintUnformatted(root);
    if (json_str)
    {
        strlcpy(json_buf, json_str, len);
        free(json_str);
    }
    else
    {
        ret = ESP_FAIL;
    }

    cJSON_Delete(root);
    free(ap_list);
    return ret;
}

void wifi_manager_get_ssid(char *buf, size_t len)
{
    if (buf == NULL || len == 0)
    {
        return;
    }

    wifi_config_t conf;
    memset(&conf, 0, sizeof(wifi_config_t));

    esp_err_t err = esp_wifi_get_config(WIFI_IF_STA, &conf);

    if (err == ESP_OK)
    {
        strlcpy(buf, (char *)conf.sta.ssid, len);
    }
    else
    {
        buf[0] = '\0';
        WIFI_LOGE("Failed to get SSID configuration");
    }
}

void wifi_manager_get_ip(char *buf, size_t len)
{
    esp_netif_ip_info_t ip_info;
    esp_netif_get_ip_info(s_netif_sta, &ip_info);
    snprintf(buf, len, IPSTR, IP2STR(&ip_info.ip));
}

bool wifi_manager_is_internet_connected(void)
{
    bool is_connected = false;
    esp_ping_config_t ping_config = ESP_PING_DEFAULT_CONFIG();

    // --- SỬA LẠI ĐOẠN NÀY ---
    // Cách gán IP chuẩn cho ESP-IDF để tránh lỗi send error
    ip_addr_t target_addr;
    memset(&target_addr, 0, sizeof(target_addr));
    ipaddr_aton("8.8.8.8", &target_addr); // Chuyển chuỗi sang struct IP chuẩn
    ping_config.target_addr = target_addr;

    ping_config.count = 3;         // Ping 3 lần cho chắc ăn (tránh rớt gói lẻ)
    ping_config.interval_ms = 100; // Giãn cách giữa các gói nhanh hơn chút
    ping_config.timeout_ms = 1000;

    esp_ping_callbacks_t cbs = {
        .on_ping_success = test_on_ping_success,
        .on_ping_timeout = test_on_ping_timeout,
        .on_ping_end = NULL,
        .cb_args = &is_connected};

    esp_ping_handle_t ping;
    if (esp_ping_new_session(&ping_config, &cbs, &ping) == ESP_OK)
    {
        esp_ping_start(ping);
        vTaskDelay(pdMS_TO_TICKS(1100));
        esp_ping_stop(ping);
        esp_ping_delete_session(ping);
    }

    if (is_connected)
    {
        WIFI_LOGI("Internet check: CONNECTED");
    }
    else
    {
        WIFI_LOGW("Internet check: DISCONNECTED");
    }

    return is_connected;
}

esp_err_t wifi_manager_wait_connected(uint32_t timeout_ms)
{
    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT,
                                           pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms));
    return (bits & WIFI_CONNECTED_BIT) ? ESP_OK : ESP_ERR_TIMEOUT;
}

void wifi_manager_stop(void)
{
    if (s_wifi_event_group)
    {
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }

    esp_wifi_disconnect();

    esp_err_t err = esp_wifi_stop();

    if (err == ESP_OK)
    {
        WIFI_LOGI("WiFi Stopped (Radio OFF)");
    }
    else
    {
        WIFI_LOGE("Failed to stop WiFi: %s", esp_err_to_name(err));
    }
}

void wifi_manager_start(void)
{
    esp_err_t err = esp_wifi_start();
    if (err == ESP_OK)
    {
        // esp_wifi_set_ps(WIFI_PS_NONE);
        WIFI_LOGI("WiFi Started");
    }
    else
    {
        WIFI_LOGE("Failed to start WiFi: %s", esp_err_to_name(err));
    }
}

void wifi_manager_retain(void)
{
    if (s_wifi_mutex == NULL)
    {
        WIFI_LOGE("Error: Mutex not initialized! Call init() first.");
        return;
    }

    xSemaphoreTake(s_wifi_mutex, portMAX_DELAY); // Khóa lại để tránh tranh chấp

    // Nếu biến đếm đang là 0, nghĩa là WiFi đang tắt, cần bật lên
    if (s_wifi_user_count == 0)
    {
        WIFI_LOGI("[Power] First user detected. Starting WiFi...");
        wifi_manager_start();
    }

    s_wifi_user_count++;
    WIFI_LOGI("[Power] Retain called. Users count: %d", s_wifi_user_count);

    xSemaphoreGive(s_wifi_mutex); // Mở khóa
}

void wifi_manager_release(void)
{
    if (s_wifi_mutex == NULL)
        return;

    xSemaphoreTake(s_wifi_mutex, portMAX_DELAY); // Khóa lại

    if (s_wifi_user_count > 0)
    {
        s_wifi_user_count--; // Giảm số lượng người dùng
    }

    if (s_wifi_user_count == 0)
    {
        // Nếu không còn ai dùng nữa -> Tắt WiFi và Đi ngủ
        WIFI_LOGI("[Power] No users left (Count=0). Stopping Wifi.");

        wifi_manager_stop(); // Tắt WiFi
    }
    else
    {
        WIFI_LOGI("[Power] Release called. Users remaining: %d. Keeping WiFi ON.", s_wifi_user_count);
    }

    xSemaphoreGive(s_wifi_mutex); // Mở khóa
}