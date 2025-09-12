#include "nvs_storage.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"

#define WIFI_NAMESPACE "wifi_storage"

static const char *TAG = "NVS STORAGE";

esp_err_t save_wifi_infor(const char *ssid, const char *password)
{
    nvs_handle_t handle;
    esp_err_t ret = nvs_open(WIFI_NAMESPACE, NVS_READWRITE, &handle);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi mo NVS");
        return ret;
    }
    ret = nvs_set_str(handle, "ssid", ssid);
    if (ret != ESP_OK)
    {
        LOGE(TAG, "Loi khi luu ssid");
        nvs_close(handle);
        return ret;
    }
    ret = nvs_set_str(handle, "password", password);
    if (ret != ESP_OK)
    {
        LOGE(TAG, "Loi khi luu password");
        nvs_close(handle);
        return ret;
    }
    ret = nvs_commit(handle);
    if (ret != ESP_OK)
    {
        LOGE(TAG, "Loi khi commit");
        nvs_close(handle);
        return ret
    }
    nvs_close(handle);
    ESP_LOGI(TAG, "Luu wifi thanh cong: SSID = %s", ssid);
    return ESP_OK
}

esp_err_t load_wifi_infor(char *ssid, size_t ssid_len, char *password, size_t pass_len)
{
    nvs_handle handle;
    esp_err_t ret = nvs_open(WIFI_NAMESPACE, NVS_READONLY, &handle);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi mo NVS");
        return ret;
    }
    ret = nvs_get_str(handle, "ssid", ssid, &ssid_len);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi lay ssid");
        nvs_close(handle);
        return ret;
    }
    ret = nvs_get_str(handle, "password", password, &pass_len);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi lay password");
        nvs_close(handle);
        return ret;
    }
    nvs_close(handle);
    ESP_LOGI(TAG, "Lay thong tin wifi thanh cong");
    return ESP_OK
}

esp_err_t erase_wifi_infor()
{
    nvs_handle_t handle;
    esp_err_t ret = nvs_open(WIFI_NAMESPACE, NVS_READWRITE, &handle);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi mo nvs");
        return ret;
    }
    ret = nvs_erase_all(handle);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi xoa nvs");
        nvs_close(handle);
        return ret
    }
    ret = nvs_commit(handle);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi commit");
        nvs_close(handle);
        return ret;
    }
    ESP_LOGI(TAG, "Xoa thong tin wifi thanh cong");
    return ESP_OK;
}
