#include "app_mdns.h"
#include <string.h>
#include "esp_log.h"
#include "esp_netif.h"
#include "mdns.h"

static const char *TAG = "APP_MDNS";
static bool s_is_inited = false;

// --- Private Helpers ---

static void _register_interface(const char *if_key)
{
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey(if_key);
    if (netif)
    {
        esp_err_t err = mdns_register_netif(netif);
        if (err == ESP_OK)
        {
            ESP_LOGI(TAG, "Registered netif: %s", if_key);
        }
    }
}

esp_err_t app_mdns_init(const char *hostname, const char *friendly_name)
{
    if (s_is_inited)
        return ESP_OK;

    ESP_LOGI(TAG, "Init mDNS: %s.local (%s)", hostname, friendly_name);

    esp_err_t err = mdns_init();
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "mdns_init failed: %d", err);
        return err;
    }

    // Set hostname & instance name
    mdns_hostname_set(hostname);
    mdns_instance_name_set(friendly_name);

    s_is_inited = true;
    return ESP_OK;
}

esp_err_t app_mdns_advertise_web(uint16_t port)
{
    if (!s_is_inited)
    {
        ESP_LOGE(TAG, "mDNS not initialized! Call app_mdns_init first.");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Advertising HTTP service on port %u", port);

    mdns_txt_item_t txt_data[] = {
        {"device", "attendance-machine"},
        {"version", "1.0.0"}};

    if (mdns_service_exists("_http", "_tcp", NULL))
    {
        mdns_service_remove("_http", "_tcp");
    }

    esp_err_t err = mdns_service_add(NULL, "_http", "_tcp", port, txt_data, 2);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to add HTTP service: %d", err);
        return err;
    }

    return ESP_OK;
}

void app_mdns_stop(void)
{
    if (s_is_inited)
    {
        mdns_free();
        s_is_inited = false;
        ESP_LOGI(TAG, "mDNS stopped");
    }
}

void app_mdns_refresh(void)
{
    if (!s_is_inited)
        return;

    ESP_LOGI(TAG, "Refreshing mDNS interfaces...");
    _register_interface("WIFI_STA_DEF");
    _register_interface("WIFI_AP_DEF");
}