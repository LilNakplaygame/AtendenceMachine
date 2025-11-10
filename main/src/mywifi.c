#include "mywifi.h"
#include <string.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "cJSON.h"
#include "mdns_helper.h"
#include "esp_http_client.h"
#include "esp_sleep.h"

/* ========= Event bits ========= */
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_DISCONNECTED_BIT BIT1

static const char *TAG_AP = "WiFi_AP";
static const char *TAG_STA = "WiFi_STA";
static const char *TAG_SCAN = "WiFi_SCAN";
static const char *TAG_NET = "WiFi_NET";

/* ========= Globals ========= */
static EventGroupHandle_t s_wifi_event_group;
static esp_netif_t *s_netif_sta = NULL;
static esp_netif_t *s_netif_ap = NULL;
static bool s_wifi_started = false;
static int s_retry = 0;

/* ========= Event handler ========= */
static void wifi_event_handler(void *arg,
                               esp_event_base_t event_base,
                               int32_t event_id,
                               void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STACONNECTED)
    {
        wifi_event_ap_staconnected_t *e = (wifi_event_ap_staconnected_t *)event_data;
        ESP_LOGI(TAG_AP, "STA " MACSTR " joined, AID=%d", MAC2STR(e->mac), e->aid);
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STADISCONNECTED)
    {
        wifi_event_ap_stadisconnected_t *e = (wifi_event_ap_stadisconnected_t *)event_data;
        ESP_LOGI(TAG_AP, "STA " MACSTR " left, AID=%d", MAC2STR(e->mac), e->aid);
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START)
    {
        ESP_LOGI(TAG_STA, "STA start → esp_wifi_connect()");
        esp_wifi_connect();
        // Không start mDNS ở đây, chờ đến khi có IP
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED)
    {
        ESP_LOGW(TAG_STA, "STA disconnected");
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        xEventGroupSetBits(s_wifi_event_group, WIFI_DISCONNECTED_BIT);

        if (s_retry < WIFI_MAX_RETRY)
        {
            s_retry++;
            ESP_LOGW(TAG_STA, "Retry %d/%d", s_retry, WIFI_MAX_RETRY);
            esp_wifi_connect();
        }
        else
        {
            ESP_LOGE(TAG_STA, "Max retry reached");
        }
    }
    else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP)
    {
        const ip_event_got_ip_t *e = (const ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG_STA, "Got IP: " IPSTR, IP2STR(&e->ip_info.ip));
        s_retry = 0;
        xEventGroupClearBits(s_wifi_event_group, WIFI_DISCONNECTED_BIT);
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

/* ========= SoftAP setup ========= */
static void wifi_setup_softap(void)
{
    if (!s_netif_ap)
        s_netif_ap = esp_netif_create_default_wifi_ap();

    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = ESP_WIFI_AP_SSID,
            .ssid_len = 0, /* 0 = strlen */
            .channel = ESP_WIFI_CHANNEL,
            .password = ESP_WIFI_AP_PASS,
            .max_connection = MAX_STA_CONNECTION,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {.required = false},
        },
    };
    if (strlen(ESP_WIFI_AP_PASS) == 0)
    {
        ap_cfg.ap.authmode = WIFI_AUTH_OPEN;
    }

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    ESP_LOGI(TAG_AP, "SoftAP up: SSID=%s pass=%s ch=%d",
             ESP_WIFI_AP_SSID,
             strlen(ESP_WIFI_AP_PASS) ? ESP_WIFI_AP_PASS : "(open)",
             ESP_WIFI_CHANNEL);
}

/* ========= STA setup (from NVS if available) ========= */
static void wifi_setup_sta_from_nvs(void)
{
    if (!s_netif_sta)
        s_netif_sta = esp_netif_create_default_wifi_sta();

    wifi_config_t sta_cfg = {0};
    if (esp_wifi_get_config(WIFI_IF_STA, &sta_cfg) == ESP_OK && sta_cfg.sta.ssid[0])
    {
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
        ESP_LOGI(TAG_STA, "Use saved SSID=\"%s\"", sta_cfg.sta.ssid);
    }
    else
    {
        sta_cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        sta_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
        ESP_LOGW(TAG_STA, "No saved STA config in NVS");
    }
}

/* ========= Public: init ========= */
void wifi_init(void)
{
    /* NVS */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    /* Netif & event loop */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_wifi_event_group = xEventGroupCreate();

    /* Wi-Fi driver & handlers */
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    /* Always AP+STA */
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));

    /* Configure AP and STA */
    wifi_setup_softap();
    wifi_setup_sta_from_nvs();

    /* Outbound mặc định đi qua STA */
    if (s_netif_sta)
        esp_netif_set_default_netif(s_netif_sta);
}

esp_err_t wifi_start(void)
{
    if (s_wifi_started)
    {
        ESP_LOGI(TAG_NET, "WiFi already started");
        return ESP_OK;
    }

    esp_err_t ret = esp_wifi_start();
    if (ret == ESP_OK)
    {
        s_wifi_started = true;
        ESP_LOGI(TAG_NET, "WiFi started");
    }
    else
    {
        ESP_LOGE(TAG_NET, "esp_wifi_start failed: %s", esp_err_to_name(ret));
    }
    return ret;
}

esp_err_t wifi_stop(void)
{
    if (!s_wifi_started)
    {
        ESP_LOGI(TAG_NET, "WiFi already stopped");
        return ESP_OK;
    }

    esp_err_t ret = esp_wifi_stop();
    if (ret == ESP_OK)
    {
        s_wifi_started = false;
        ESP_LOGI(TAG_NET, "WiFi stopped");
    }
    else
    {
        ESP_LOGE(TAG_NET, "esp_wifi_stop failed: %s", esp_err_to_name(ret));
    }
    return ret;
}

/* ========= Public: connect new Wi-Fi (ghi NVS) ========= */
esp_err_t Connect_New_Wifi(const char *nssid, const char *npass)
{
    if (!nssid || !nssid[0])
        return ESP_ERR_INVALID_ARG;
    if (!s_netif_sta)
        s_netif_sta = esp_netif_create_default_wifi_sta();

    wifi_config_t new_cfg = {0};
    size_t ssid_len = strnlen(nssid, sizeof(new_cfg.sta.ssid) - 1);
    memcpy(new_cfg.sta.ssid, nssid, ssid_len);
    new_cfg.sta.ssid[ssid_len] = 0;

    if (npass && npass[0])
    {
        size_t pass_len = strnlen(npass, sizeof(new_cfg.sta.password) - 1);
        memcpy(new_cfg.sta.password, npass, pass_len);
        new_cfg.sta.password[pass_len] = 0;
    }
    new_cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    new_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    /* Tạm thời dùng RAM để test kết nối trước */
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &new_cfg));

    /* Kết nối */
    s_retry = 0;
    xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT | WIFI_DISCONNECTED_BIT);
    (void)esp_wifi_disconnect();
    ESP_ERROR_CHECK(esp_wifi_connect());

    EventBits_t bits = xEventGroupWaitBits(
        s_wifi_event_group,
        WIFI_CONNECTED_BIT | WIFI_DISCONNECTED_BIT,
        pdFALSE, pdFALSE, pdMS_TO_TICKS(12000));

    if (bits & WIFI_CONNECTED_BIT)
    {
        ESP_LOGI(TAG_STA, "Connected SSID=\"%s\" - saving to flash", new_cfg.sta.ssid);

        /* CHỈ ghi vào FLASH khi kết nối thành công */
        ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_FLASH));

        /* CLEAR WiFi config cũ trước khi lưu config mới */
        wifi_config_t empty_cfg = {0};
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &empty_cfg));
        ESP_LOGI(TAG_STA, "Cleared old WiFi credentials from flash");

        /* Lưu WiFi config mới */
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &new_cfg));
        ESP_LOGI(TAG_STA, "Saved new WiFi credentials to flash");
        mdns_restart();
        // mDNS sẽ được restart tự động trong IP_EVENT_STA_GOT_IP
        return ESP_OK;
    }

    ESP_LOGW(TAG_STA, "Connect to \"%s\" failed - not saving to flash", new_cfg.sta.ssid);

    /* Kết nối thất bại - khôi phục config cũ từ flash */
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_FLASH));
    wifi_config_t old_cfg;
    if (esp_wifi_get_config(WIFI_IF_STA, &old_cfg) == ESP_OK && old_cfg.sta.ssid[0])
    {
        ESP_LOGI(TAG_STA, "Restoring previous WiFi config");
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &old_cfg));
        esp_wifi_connect(); // Thử kết nối lại với config cũ
    }

    return (bits == 0) ? ESP_ERR_TIMEOUT : ESP_FAIL;
}

/* ========= Public: scan Wi-Fi (JSON) ========= */
esp_err_t Scan_Wifi(char *out_buf, size_t buf_size)
{
    if (!out_buf || buf_size == 0)
        return ESP_ERR_INVALID_ARG;

    wifi_mode_t mode;
    ESP_ERROR_CHECK(esp_wifi_get_mode(&mode));
    if (!(mode & WIFI_MODE_STA))
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));

    wifi_scan_config_t sc = {0};
    sc.show_hidden = true;
    sc.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    sc.scan_time.active.min = 100;
    sc.scan_time.active.max = 300;

    esp_err_t ret = esp_wifi_scan_start(&sc, true);
    if (ret == ESP_ERR_WIFI_STATE)
    {
        (void)esp_wifi_scan_stop();
        ret = esp_wifi_scan_start(&sc, true);
    }
    if (ret != ESP_OK)
        return ret;

    uint16_t ap_cnt = 0, want = DEFAULT_SCAN_LIST_SIZE;
    wifi_ap_record_t recs[DEFAULT_SCAN_LIST_SIZE] = {0};
    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_num(&ap_cnt));
    if (ap_cnt > want)
        ap_cnt = want;
    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_records(&ap_cnt, recs));

    cJSON *root = cJSON_CreateObject();
    cJSON *arr = cJSON_CreateArray();
    cJSON_AddItemToObject(root, "SSID", arr);
    for (int i = 0; i < ap_cnt; ++i)
    {
        cJSON_AddItemToArray(arr, cJSON_CreateString((char *)recs[i].ssid));
    }

    char *json = cJSON_PrintUnformatted(root);
    if (!json)
    {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    /* Copy an toàn vào out_buf */
    size_t need = strlen(json) + 1;
    if (need > buf_size)
    {
        strncpy(out_buf, json, buf_size - 1);
        out_buf[buf_size - 1] = '\0';
    }
    else
    {
        strcpy(out_buf, json);
    }
    free(json);
    cJSON_Delete(root);

    ESP_LOGI(TAG_SCAN, "Scanned %u APs", ap_cnt);
    return ESP_OK;
}

/* ========= Public: getters ========= */
void Get_SSID(char *str, size_t len)
{
    if (!str || !len)
        return;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
    {
        strncpy(str, (char *)ap.ssid, len - 1);
        str[len - 1] = 0;
    }
    else
    {
        str[0] = 0;
    }
}

void Get_IP(char *str, size_t len)
{
    if (!str || !len || !s_netif_sta)
        return;
    esp_netif_ip_info_t ip;
    if (esp_netif_get_ip_info(s_netif_sta, &ip) == ESP_OK)
    {
        snprintf(str, len, IPSTR, IP2STR(&ip.ip));
    }
    else
    {
        str[0] = 0;
    }
}

/* ========= Public: check internet connectivity ========= */
bool is_internet_connected(void)
{
    // First check if WiFi is connected
    EventBits_t bits = xEventGroupGetBits(s_wifi_event_group);
    if (!(bits & WIFI_CONNECTED_BIT))
    {
        ESP_LOGW(TAG_NET, "WiFi not connected");
        return false;
    }

    // Check if we have an IP address
    char ip_str[16] = {0};
    Get_IP(ip_str, sizeof(ip_str));
    if (strlen(ip_str) == 0)
    {
        ESP_LOGW(TAG_NET, "No IP address");
        return false;
    }

    // Simple HTTP client configuration for connectivity test
    esp_http_client_config_t config = {
        .url = "http://httpbin.org/get",
        .timeout_ms = 5000,
        .method = HTTP_METHOD_GET,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL)
    {
        ESP_LOGE(TAG_NET, "Failed to init HTTP client");
        return false;
    }

    esp_err_t err = esp_http_client_perform(client);
    int status_code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err == ESP_OK && status_code == 200)
    {
        ESP_LOGI(TAG_NET, "Internet connectivity confirmed");
        return true;
    }
    else
    {
        ESP_LOGW(TAG_NET, "Internet check failed: err=%s, status=%d",
                 esp_err_to_name(err), status_code);
        return false;
    }
}

esp_err_t wifi_connect_blocking(uint32_t timeout_ms)
{
    // 1. Đảm bảo WiFi driver đã start
    esp_err_t ret = wifi_start();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG_NET, "wifi_start failed: %s", esp_err_to_name(ret));
        return ret;
    }

    // 2. Nếu đã có kết nối rồi thì thôi, khỏi chờ
    EventBits_t bits_now = xEventGroupGetBits(s_wifi_event_group);
    if (bits_now & WIFI_CONNECTED_BIT)
    {
        ESP_LOGI(TAG_NET, "WiFi already connected");
        return ESP_OK;
    }

    // 3. Chưa kết nối → clear cờ, chuẩn bị connect
    xEventGroupClearBits(s_wifi_event_group,
                         WIFI_CONNECTED_BIT | WIFI_DISCONNECTED_BIT);

    // Reset retry cho sạch (để handler STA_DISCONNECTED retry lại từ đầu nếu có)
    s_retry = 0;

    // 4. Đảm bảo trạng thái sạch rồi mới connect (kick 1 lần)
    (void)esp_wifi_disconnect(); // ignore error nếu chưa từng connect
    ret = esp_wifi_connect();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG_NET, "esp_wifi_connect failed: %s", esp_err_to_name(ret));
        return ret;
    }

    // 5. Ngồi chờ tới khi CONNECTED hoặc hết timeout.
    //    DISCONNECTED chỉ log, KHÔNG return sớm.
    uint32_t waited_ms = 0;
    const uint32_t step_ms = 1000;

    while (waited_ms < timeout_ms)
    {
        uint32_t this_wait = timeout_ms - waited_ms;
        if (this_wait > step_ms)
            this_wait = step_ms;

        EventBits_t bits = xEventGroupWaitBits(
            s_wifi_event_group,
            WIFI_CONNECTED_BIT | WIFI_DISCONNECTED_BIT,
            pdTRUE,  // clear on exit
            pdFALSE, // OR giữa 2 bit
            pdMS_TO_TICKS(this_wait));

        if (bits & WIFI_CONNECTED_BIT)
        {
            waited_ms += this_wait;
            ESP_LOGI(TAG_NET,
                     "wifi_connect_blocking: connected after %u ms",
                     (unsigned)waited_ms);
            return ESP_OK;
        }

        if (bits & WIFI_DISCONNECTED_BIT)
        {
            // Handler STA_DISCONNECTED sẽ tự esp_wifi_connect() retry cho m.
            waited_ms += this_wait;
            ESP_LOGW(TAG_NET,
                     "wifi_connect_blocking: got DISCONNECTED while waiting (waited=%u/%u ms)",
                     (unsigned)waited_ms, (unsigned)timeout_ms);
            // không return, tiếp tục chờ tới khi timeout
        }
        else
        {
            // Không có event nào, chỉ là timeout của xEventGroupWaitBits cho step này
            waited_ms += this_wait;
        }
    }

    ESP_LOGW(TAG_NET,
             "wifi_connect_blocking: TOTAL timeout after %u ms",
             (unsigned)timeout_ms);
    return ESP_ERR_TIMEOUT;
}
