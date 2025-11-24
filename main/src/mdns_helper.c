#include "mdns_helper.h"
#include "sdkconfig.h"
#include "mdns.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_wifi.h"
#include "esp_netif.h"

#define MDNS_INSTANCE_NAME "ESP32 Attendance Machine"
#define MDNS_HOSTNAME "attendance-device"

static const char *TAG = "mDNS_HELPER";

static bool s_mdns_inited = false;
static bool s_http_running = false;
static uint16_t s_http_port = 0;

// Chỉ dùng để log IP, không dùng API per-netif
static esp_netif_t *s_netif_ap = NULL;
static esp_netif_t *s_netif_sta = NULL;

/* ========== Helpers ========== */

static void refresh_netif_handles(void)
{
    if (!s_netif_ap)
    {
        s_netif_ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
        if (s_netif_ap)
        {
            ESP_LOGI(TAG, "Found AP netif: WIFI_AP_DEF");
        }
    }

    if (!s_netif_sta)
    {
        s_netif_sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (s_netif_sta)
        {
            ESP_LOGI(TAG, "Found STA netif: WIFI_STA_DEF");
        }
    }
}

static void register_mdns_netifs(void)
{
    refresh_netif_handles();

    if (s_netif_ap)
    {
        esp_err_t r = mdns_register_netif(s_netif_ap);
        if (r == ESP_OK)
        {
            ESP_LOGI(TAG, "mDNS registered on AP netif");
        }
        else if (r != ESP_ERR_INVALID_STATE) // đã đăng ký rồi thì bỏ qua
        {
            ESP_LOGW(TAG, "mDNS register AP failed: %s", esp_err_to_name(r));
        }
    }

    if (s_netif_sta)
    {
        esp_err_t r = mdns_register_netif(s_netif_sta);
        if (r == ESP_OK)
        {
            ESP_LOGI(TAG, "mDNS registered on STA netif");
        }
        else if (r != ESP_ERR_INVALID_STATE)
        {
            ESP_LOGW(TAG, "mDNS register STA failed: %s", esp_err_to_name(r));
        }
    }
}

static void log_wifi_mode(void)
{
    wifi_mode_t mode;
    esp_err_t err = esp_wifi_get_mode(&mode);
    if (err != ESP_OK)
    {
        ESP_LOGW(TAG, "esp_wifi_get_mode failed: %s", esp_err_to_name(err));
        return;
    }

    const char *mode_str =
        (mode == WIFI_MODE_STA) ? "STA" : (mode == WIFI_MODE_AP)  ? "AP"
                                      : (mode == WIFI_MODE_APSTA) ? "AP+STA"
                                                                  : "NULL";

    ESP_LOGI(TAG, "WiFi mode for mDNS: %s", mode_str);
}

static void log_ip_info(void)
{
    refresh_netif_handles();

    esp_netif_ip_info_t ip;

    if (s_netif_ap && esp_netif_get_ip_info(s_netif_ap, &ip) == ESP_OK)
    {
        ESP_LOGI(TAG, "AP  IP: " IPSTR, IP2STR(&ip.ip));
    }
    else
    {
        ESP_LOGI(TAG, "AP  IP: (none / netif null)");
    }

    if (s_netif_sta && esp_netif_get_ip_info(s_netif_sta, &ip) == ESP_OK)
    {
        ESP_LOGI(TAG, "STA IP: " IPSTR, IP2STR(&ip.ip));
    }
    else
    {
        ESP_LOGI(TAG, "STA IP: (none / netif null)");
    }
}

/* ========== Public API ========== */

esp_err_t mdns_helper_init(void)
{
    if (s_mdns_inited)
    {
        ESP_LOGI(TAG, "mDNS already inited");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Initializing mDNS");

    esp_err_t ret = mdns_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "mdns_init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    // Đặt hostname chung cho thiết bị
    ret = mdns_hostname_set(MDNS_HOSTNAME);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to set mDNS hostname: %s", esp_err_to_name(ret));
        mdns_free();
        return ret;
    }

    // Đặt instance name (tên hiển thị)
    ret = mdns_instance_name_set(MDNS_INSTANCE_NAME);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to set mDNS instance name: %s", esp_err_to_name(ret));
        mdns_free();
        return ret;
    }
    register_mdns_netifs();
    s_mdns_inited = true;

    ESP_LOGI(TAG, "mDNS inited: %s.local (%s)",
             MDNS_HOSTNAME,
             MDNS_INSTANCE_NAME);

    log_wifi_mode();
    log_ip_info();
    return ESP_OK;
}

esp_err_t mdns_helper_start_http(uint16_t port)
{
    esp_err_t ret;

    if (!s_mdns_inited)
    {
        ret = mdns_helper_init();
        if (ret != ESP_OK)
        {
            return ret;
        }
    }

    refresh_netif_handles();
    register_mdns_netifs(); //

    if (s_http_running && s_http_port == port)
    {
        ESP_LOGI(TAG, "HTTP mDNS service already running on port %u", port);
        return ESP_OK;
    }

    // Nếu đã có service cũ thì remove
    if (s_http_running)
    {
        ESP_LOGI(TAG, "Removing previous HTTP mDNS service (port %u)", s_http_port);
        ret = mdns_service_remove("_http", "_tcp");
        if (ret != ESP_OK)
        {
            ESP_LOGW(TAG, "Failed to remove old HTTP service: %s", esp_err_to_name(ret));
        }
        s_http_running = false;
        s_http_port = 0;
    }

    ESP_LOGI(TAG, "Advertising HTTP mDNS service on port %u", port);

    mdns_txt_item_t txt_records[] = {
        {"version", "1.0"},
        {"device", "attendance"},
        {"vendor", "ESP32"},
        {"model", "ESP32-AttendanceDevice"},
        {"mode", "ap_sta"},
    };
    size_t txt_count = sizeof(txt_records) / sizeof(txt_records[0]);

    // API cũ: mdns_service_add cho tất cả netif
    ret = mdns_service_add(
        MDNS_INSTANCE_NAME, // instance name (có thể NULL để dùng default)
        "_http",
        "_tcp",
        port,
        txt_records,
        txt_count);

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to add HTTP service: %s", esp_err_to_name(ret));
        return ret;
    }

    s_http_running = true;
    s_http_port = port;

    ESP_LOGI(TAG, "HTTP service over mDNS ready");
    ESP_LOGI(TAG, "Hostname (STA): http://%s.local/", MDNS_HOSTNAME);
    ESP_LOGI(TAG, "SoftAP IP     : http://192.168.4.1/  (nên vào bằng IP)");
    log_ip_info();

    return ESP_OK;
}

esp_err_t mdns_helper_restart_http(uint16_t port)
{
    ESP_LOGI(TAG, "Restarting mDNS HTTP service (port %u)", port);

    if (!s_mdns_inited)
    {
        esp_err_t ret = mdns_helper_init();
        if (ret != ESP_OK)
        {
            return ret;
        }
    }

    // Chỉ remove HTTP service, không free toàn bộ mDNS
    if (s_http_running)
    {
        esp_err_t ret = mdns_service_remove("_http", "_tcp");
        if (ret != ESP_OK)
        {
            ESP_LOGW(TAG, "Failed to remove old HTTP service in restart: %s", esp_err_to_name(ret));
        }
        s_http_running = false;
        s_http_port = 0;
    }

    return mdns_helper_start_http(port);
}

void mdns_helper_stop(void)
{
    if (!s_mdns_inited)
    {
        return;
    }

    ESP_LOGI(TAG, "Stopping mDNS");

    if (s_http_running)
    {
        esp_err_t ret = mdns_service_remove("_http", "_tcp");
        if (ret != ESP_OK)
        {
            ESP_LOGW(TAG, "Failed to remove HTTP service on stop: %s", esp_err_to_name(ret));
        }
        s_http_running = false;
        s_http_port = 0;
    }

    mdns_free();
    s_mdns_inited = false;

    s_netif_ap = NULL;
    s_netif_sta = NULL;

    ESP_LOGI(TAG, "mDNS stopped");
}
