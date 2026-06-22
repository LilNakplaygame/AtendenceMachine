#include "spiffs_mgr.h"
#include "esp_spiffs.h"
#include "esp_log.h"

static const char *TAG = "SPIFFS_MGR";

esp_err_t SPIFFS_Manager_Mount(void)
{
    ESP_LOGI(TAG, "Mounting SPIFFS partition...");
    esp_vfs_spiffs_conf_t conf = {
        .base_path = "/spiffs",
        .partition_label = "storage",
        .max_files = 5,
        .format_if_mount_failed = true};
    esp_err_t ret = esp_vfs_spiffs_register(&conf);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to mount SPIFFS (%s)", esp_err_to_name(ret));
        return ret;
    }
    size_t total = 0, used = 0;
    if (esp_spiffs_info(conf.partition_label, &total, &used) == ESP_OK)
    {
        ESP_LOGI(TAG, "SPIFFS Mounted. Total: %d, Used: %d", total, used);
    }
    return ESP_OK;
}

void SPIFFS_Manager_Unmount(void)
{
    esp_vfs_spiffs_unregister("storage");
    ESP_LOGI(TAG, "SPIFFS Unmounted.");
}