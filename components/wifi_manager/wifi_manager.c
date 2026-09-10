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
#include "app_ui.h"
#include "lwip/inet.h"

#define DEBUG_WIFI_MANAGER 1
static const char *TAG = "WIFI_MGR";

#if DEBUG_WIFI_MANAGER
#define WIFI_LOGI(format, ...) ESP_LOGI(TAG, format, ##__VA_ARGS__)
#define WIFI_LOGW(format, ...) ESP_LOGW(TAG, format, ##__VA_ARGS__)
#define WIFI_LOGE(format, ...) ESP_LOGE(TAG, format, ##__VA_ARGS__)
#else
#define WIFI_LOGI(format, ...) ((void)0)
#define WIFI_LOGW(format, ...) ((void)0)
#define WIFI_LOGE(format, ...) ((void)0)
#endif

#define DEFAULT_STA_SSID "câm"
#define DEFAULT_STA_PASS "24042006"
#define DEFAULT_AP_SSID "ATTENDANCE MACHINE"
#define DEFAULT_AP_PASS ""
#define MAX_RETRY 4

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT BIT1

typedef enum
{
    WIFI_SCAN_IDLE,
    WIFI_SCAN_RUNNING,
    WIFI_SCAN_DONE
} wifi_scan_status_t;

typedef enum
{
    WIFI_CONN_IDLE,
    WIFI_CONN_CONNECTING,
    WIFI_CONN_SWITCHING
} wifi_conn_status_t;

typedef struct
{
    SemaphoreHandle_t sync_sem;
    bool is_connected;
} ping_context_t;

static EventGroupHandle_t s_wifi_event_group;
static esp_netif_t *s_netif_sta = NULL;
static int s_retry_num = 0;
static int s_wifi_user_count = 0;
static SemaphoreHandle_t s_wifi_mutex = NULL;
static wifi_scan_status_t s_scan_status = WIFI_SCAN_IDLE;
static wifi_conn_status_t s_conn_status = WIFI_CONN_IDLE;
static char *s_scan_result_json = NULL;

static wifi_config_t s_temp_wifi_config = {0};
static wifi_config_t s_old_wifi_config = {0};
static TaskHandle_t s_watchdog_task_handle = NULL;

static void test_on_ping_success(esp_ping_handle_t hdl, void *args)
{
    ping_context_t *ctx = (ping_context_t *)args;
    ctx->is_connected = true;
}

static void test_on_ping_timeout(esp_ping_handle_t hdl, void *args)
{
    ping_context_t *ctx = (ping_context_t *)args;
    ctx->is_connected = false;
}

static void test_on_ping_end(esp_ping_handle_t hdl, void *args)
{
    ping_context_t *ctx = (ping_context_t *)args;
    xSemaphoreGive(ctx->sync_sem);
}

static void wifi_watchdog_task(void *pvParameters)
{
    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(60000 * 5));
        EventBits_t bits = xEventGroupGetBits(s_wifi_event_group);
        if ((bits & WIFI_CONNECTED_BIT) == 0)
        {
            WIFI_LOGW("Mất mạng xưởng! Watchdog đang thử kết nối lại...");
            s_retry_num = 0;
            esp_wifi_connect();
        }
        else
        {
            s_watchdog_task_handle = NULL;
            vTaskDelete(NULL);
        }
    }
}

static void event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START)
    {
        esp_wifi_connect();
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED)
    {
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        app_ui_send_event(UI_EVT_WIFI_STATE_CHANGED, NULL, NULL, "0");

        xSemaphoreTake(s_wifi_mutex, portMAX_DELAY);
        int web_users = s_wifi_user_count;
        xSemaphoreGive(s_wifi_mutex);

        if (web_users > 0)
        {
            WIFI_LOGW("Web đang chạy nhưng mất Wi-Fi! Bật SoftAP khẩn cấp.");
            esp_wifi_set_mode(WIFI_MODE_APSTA);

            // CHỈ GỬI LỆNH WEB_ON NẾU KHÔNG PHẢI ĐANG TRONG QUÁ TRÌNH CHUYỂN MẠNG
            // Để chừa chỗ cho màn hình "FAILED" hoặc "CONNECTING" được hiển thị
            if (s_conn_status != WIFI_CONN_SWITCHING)
            {
                app_ui_send_event(UI_EVT_WEB_ON, NULL, NULL, "192.168.4.1");
            }
        }

        if (s_conn_status == WIFI_CONN_SWITCHING)
        {
            if (s_retry_num < MAX_RETRY)
            {
                esp_wifi_connect();
                s_retry_num++;
            }
            else
            {
                // Hết số lần thử -> Đổi mạng thất bại
                esp_wifi_set_config(WIFI_IF_STA, &s_old_wifi_config);
                s_retry_num = 0;
                esp_wifi_connect();
                app_ui_send_event(UI_EVT_WIFI_FAILED, NULL, NULL, (char *)s_temp_wifi_config.sta.ssid);

                // Báo hiệu cho task bên kia biết là đã FAILED
                xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
            }
        }
        else
        {
            if (s_retry_num < MAX_RETRY)
            {
                esp_wifi_connect();
                s_retry_num++;
            }
            else
            {
                xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
                if (s_watchdog_task_handle == NULL)
                {
                    xTaskCreatePinnedToCore(wifi_watchdog_task, "wifi_wd", 3072, NULL, 3, &s_watchdog_task_handle, 1);
                }
            }
        }
    }
    else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP)
    {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        esp_netif_set_default_netif(s_netif_sta);
        app_mdns_refresh();
        s_retry_num = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);

        app_ui_send_event(UI_EVT_WIFI_STATE_CHANGED, NULL, NULL, "1");

        char ip_str[32];
        snprintf(ip_str, sizeof(ip_str), "%d.%d.%d.%d", IP2STR(&event->ip_info.ip));
        app_ui_send_event(UI_EVT_WIFI_CONNECTED, NULL, NULL, ip_str);

        // Tắt SoftAP ngay lập tức để tiết kiệm pin
        esp_wifi_set_mode(WIFI_MODE_STA);

        xSemaphoreTake(s_wifi_mutex, portMAX_DELAY);
        int web_users = s_wifi_user_count;
        xSemaphoreGive(s_wifi_mutex);

        // NẾU KHÔNG PHẢI ĐANG TRONG QUÁ TRÌNH CHUYỂN MẠNG THÌ MỚI BẬT LẠI WEB NGAY
        if (web_users > 0 && s_conn_status != WIFI_CONN_SWITCHING)
        {
            app_ui_send_event(UI_EVT_WEB_ON, NULL, NULL, ip_str);
        }
    }
}

static void wifi_init_softap(void)
{
    esp_netif_create_default_wifi_ap();
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char ap_ssid_mac[32];
    snprintf(ap_ssid_mac, sizeof(ap_ssid_mac), "%s_%02X%02X%02X", DEFAULT_AP_SSID, mac[3], mac[4], mac[5]);

    wifi_config_t wifi_config = {
        .ap = {
            .channel = 1,
            .password = DEFAULT_AP_PASS,
            .max_connection = 4,
            .authmode = (strlen(DEFAULT_AP_PASS) == 0) ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {.required = false},
        },
    };
    strlcpy((char *)wifi_config.ap.ssid, ap_ssid_mac, sizeof(wifi_config.ap.ssid));
    wifi_config.ap.ssid_len = strlen(ap_ssid_mac);

    esp_err_t err = esp_wifi_set_config(WIFI_IF_AP, &wifi_config);
    if (err != ESP_OK) {
        WIFI_LOGE("Failed to set AP config: %s", esp_err_to_name(err));
    }
}

static void wifi_init_sta(void)
{
    s_netif_sta = esp_netif_create_default_wifi_sta();
    wifi_config_t wifi_config;
    if (esp_wifi_get_config(WIFI_IF_STA, &wifi_config) == ESP_OK && strlen((char *)wifi_config.sta.ssid) > 0)
    {
        WIFI_LOGI("Found saved config: %s", wifi_config.sta.ssid);
    }
    else
    {
        memset(&wifi_config, 0, sizeof(wifi_config));
        strcpy((char *)wifi_config.sta.ssid, DEFAULT_STA_SSID);
        strcpy((char *)wifi_config.sta.password, DEFAULT_STA_PASS);
        wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    }
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
    if (err != ESP_OK) {
        WIFI_LOGE("Failed to set STA config: %s", esp_err_to_name(err));
    }
}

void wifi_manager_init(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret != ESP_OK)
    {
        WIFI_LOGW("NVS Init failed: %s, erasing...", esp_err_to_name(ret));
        nvs_flash_erase();
        ret = nvs_flash_init();
        if (ret != ESP_OK) {
            WIFI_LOGE("NVS Init failed twice: %s", esp_err_to_name(ret));
        }
    }

    s_wifi_mutex = xSemaphoreCreateMutex();
    s_wifi_user_count = 0;
    s_wifi_event_group = xEventGroupCreate();
    esp_netif_init();
    esp_event_loop_create_default();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);

    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL, NULL);

    esp_wifi_set_mode(WIFI_MODE_APSTA);
    wifi_init_softap();
    wifi_init_sta();

    esp_wifi_start();
    esp_wifi_set_mode(WIFI_MODE_STA);
}

// ----------------------------------------------------
// TASK QUẢN LÝ QUÁ TRÌNH KẾT NỐI VÀ ĐIỀU HƯỚNG MÀN HÌNH TFT
// ----------------------------------------------------
static void wifi_connect_task(void *pvParameters)
{
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_wifi_disconnect();
    xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);

    // 1. Hiển thị chữ Connecting... trên màn hình TFT
    app_ui_send_event(UI_EVT_WIFI_CONNECTING, NULL, NULL, (char *)s_temp_wifi_config.sta.ssid);

    esp_wifi_set_config(WIFI_IF_STA, &s_temp_wifi_config);
    esp_wifi_connect();

    // 2. Chờ đợi kết quả kết nối (Thành công hoặc Thất bại) trong tối đa 15 giây
    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(15000));

    // 3. Lúc này màn hình đã chuyển sang SUCCESS hoặc FAILED. Ta DỪNG LẠI 3 GIÂY để người dùng kịp đọc.
    vTaskDelay(pdMS_TO_TICKS(3500));

    xSemaphoreTake(s_wifi_mutex, portMAX_DELAY);
    int web_users = s_wifi_user_count;
    s_conn_status = WIFI_CONN_IDLE; // Quá trình chuyển mạng kết thúc
    xSemaphoreGive(s_wifi_mutex);

    // 4. Trả lại màn hình Web (Báo IP cho người dùng) nếu máy đang trong phiên làm việc Web Admin
    if (web_users > 0)
    {
        char ip_str[32] = "192.168.4.1"; // Mặc định là SoftAP nếu thất bại
        if (bits & WIFI_CONNECTED_BIT)
        {
            esp_netif_ip_info_t ip_info;
            if (esp_netif_get_ip_info(s_netif_sta, &ip_info) == ESP_OK)
            {
                snprintf(ip_str, sizeof(ip_str), IPSTR, IP2STR(&ip_info.ip));
            }
        }
        app_ui_send_event(UI_EVT_WEB_ON, NULL, NULL, ip_str);
    }

    vTaskDelete(NULL);
}

esp_err_t wifi_manager_connect_new(const char *ssid, const char *password)
{
    if (s_wifi_mutex == NULL)
        s_wifi_mutex = xSemaphoreCreateMutex();
    xSemaphoreTake(s_wifi_mutex, portMAX_DELAY);
    if (s_conn_status == WIFI_CONN_SWITCHING)
    {
        xSemaphoreGive(s_wifi_mutex);
        return ESP_ERR_INVALID_STATE;
    }
    s_conn_status = WIFI_CONN_SWITCHING;
    xSemaphoreGive(s_wifi_mutex);

    esp_wifi_get_config(WIFI_IF_STA, &s_old_wifi_config);
    memset(&s_temp_wifi_config, 0, sizeof(wifi_config_t));
    strlcpy((char *)s_temp_wifi_config.sta.ssid, ssid, sizeof(s_temp_wifi_config.sta.ssid));
    if (password)
        strlcpy((char *)s_temp_wifi_config.sta.password, password, sizeof(s_temp_wifi_config.sta.password));
    s_temp_wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    xTaskCreatePinnedToCore(wifi_connect_task, "wifi_conn", 4096, NULL, 4, NULL, 0);
    return ESP_OK;
}

static void wifi_scan_task(void *pvParameters)
{
    wifi_scan_config_t scan_config = {.show_hidden = true, .scan_type = WIFI_SCAN_TYPE_ACTIVE};
    esp_wifi_scan_start(&scan_config, true);

    uint16_t ap_count = 0;
    esp_wifi_scan_get_ap_num(&ap_count);
    if (ap_count > 15)
        ap_count = 15;

    wifi_ap_record_t *ap_list = (wifi_ap_record_t *)malloc(sizeof(wifi_ap_record_t) * ap_count);
    if (ap_list)
    {
        esp_wifi_scan_get_ap_records(&ap_count, ap_list);
        cJSON *root = cJSON_CreateObject();
        cJSON *ssid_array = cJSON_CreateArray();
        cJSON_AddItemToObject(root, "SSID", ssid_array);

        for (int i = 0; i < ap_count; i++)
        {
            if (strlen((char *)ap_list[i].ssid) > 0)
                cJSON_AddItemToArray(ssid_array, cJSON_CreateString((char *)ap_list[i].ssid));
        }

        xSemaphoreTake(s_wifi_mutex, portMAX_DELAY);
        if (s_scan_result_json)
            free(s_scan_result_json);
        s_scan_result_json = cJSON_PrintUnformatted(root);
        s_scan_status = WIFI_SCAN_DONE;
        xSemaphoreGive(s_wifi_mutex);

        cJSON_Delete(root);
        free(ap_list);
    }
    vTaskDelete(NULL);
}

esp_err_t wifi_manager_trigger_scan(void)
{
    if (s_wifi_mutex == NULL)
        s_wifi_mutex = xSemaphoreCreateMutex();
    xSemaphoreTake(s_wifi_mutex, portMAX_DELAY);
    if (s_scan_status == WIFI_SCAN_RUNNING)
    {
        xSemaphoreGive(s_wifi_mutex);
        return ESP_ERR_INVALID_STATE;
    }
    s_scan_status = WIFI_SCAN_RUNNING;
    xSemaphoreGive(s_wifi_mutex);
    xTaskCreatePinnedToCore(wifi_scan_task, "wifi_scan", 4096, NULL, 3, NULL, 0);
    return ESP_OK;
}

char *wifi_manager_get_results(void)
{
    char *out = NULL;
    xSemaphoreTake(s_wifi_mutex, portMAX_DELAY);
    if (s_scan_status == WIFI_SCAN_DONE && s_scan_result_json)
    {
        out = strdup(s_scan_result_json);
    }
    xSemaphoreGive(s_wifi_mutex);
    return out;
}

void wifi_manager_get_ssid(char *buf, size_t len)
{
    if (!buf || len == 0)
        return;
    wifi_config_t conf;
    if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK)
    {
        strlcpy(buf, (char *)conf.sta.ssid, len);
    }
    else
        buf[0] = '\0';
}

void wifi_manager_get_ip(char *buf, size_t len)
{
    esp_netif_ip_info_t ip_info;
    esp_netif_get_ip_info(s_netif_sta, &ip_info);
    snprintf(buf, len, IPSTR, IP2STR(&ip_info.ip));
}

bool wifi_manager_is_internet_connected(void)
{
    ping_context_t ctx;
    ctx.is_connected = false;
    ctx.sync_sem = xSemaphoreCreateBinary();

    esp_ping_config_t ping_config = ESP_PING_DEFAULT_CONFIG();
    ip_addr_t target_addr;
    ipaddr_aton("8.8.8.8", &target_addr);
    ping_config.target_addr = target_addr;
    ping_config.count = 3;
    ping_config.interval_ms = 100;
    ping_config.timeout_ms = 1000;

    esp_ping_callbacks_t cbs = {
        .on_ping_success = test_on_ping_success,
        .on_ping_timeout = test_on_ping_timeout,
        .on_ping_end = test_on_ping_end,
        .cb_args = &ctx};

    esp_ping_handle_t ping;
    if (esp_ping_new_session(&ping_config, &cbs, &ping) == ESP_OK)
    {
        esp_ping_start(ping);
        xSemaphoreTake(ctx.sync_sem, pdMS_TO_TICKS(4000));
        esp_ping_stop(ping);
        esp_ping_delete_session(ping);
    }

    vSemaphoreDelete(ctx.sync_sem);
    return ctx.is_connected;
}

esp_err_t wifi_manager_wait_connected(uint32_t timeout_ms)
{
    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms));
    return (bits & WIFI_CONNECTED_BIT) ? ESP_OK : ESP_ERR_TIMEOUT;
}

void wifi_manager_stop(void)
{
    if (s_wifi_event_group)
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    esp_wifi_disconnect();
    esp_wifi_stop();
}

void wifi_manager_start(void)
{
    esp_wifi_start();
}

void wifi_manager_retain(void)
{
    if (!s_wifi_mutex)
        return;
    xSemaphoreTake(s_wifi_mutex, portMAX_DELAY);

    s_wifi_user_count++;

    if ((xEventGroupGetBits(s_wifi_event_group) & WIFI_CONNECTED_BIT) == 0)
    {
        esp_wifi_set_mode(WIFI_MODE_APSTA);
    }

    xSemaphoreGive(s_wifi_mutex);
}

void wifi_manager_release(void)
{
    if (!s_wifi_mutex)
        return;
    xSemaphoreTake(s_wifi_mutex, portMAX_DELAY);

    if (s_wifi_user_count > 0)
        s_wifi_user_count--;

    if (s_wifi_user_count == 0)
    {
        esp_wifi_set_mode(WIFI_MODE_STA);
    }

    xSemaphoreGive(s_wifi_mutex);
}

bool wifi_manager_is_connected(void)
{
    if (!s_wifi_event_group)
        return false;
    return (xEventGroupGetBits(s_wifi_event_group) & WIFI_CONNECTED_BIT) != 0;
}

void wifi_manager_connect_if_offline(void)
{
    if (!wifi_manager_is_connected())
    {
        s_retry_num = 0;
        esp_wifi_connect();
    }
}