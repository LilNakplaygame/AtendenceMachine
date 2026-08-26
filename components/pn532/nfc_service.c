#include "nfc_service.h"
#include "esp_log.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "NFC_SERVICE";

static inline bool _is_mifare_1k(uint8_t sak)
{
    return sak == MIFARE_1K_SAK;
}

esp_err_t nfc_service_init(nfc_driver_config_t *config)
{
    ESP_LOGI(TAG, "Initializing NFC Service (SDA=%d, SCL=%d, Port=%d)...",
             config->sda_io_num, config->scl_io_num, config->i2c_port_num);
    esp_err_t err = nfc_driver_init(config);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to init NFC Driver: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "NFC Service Initialized Successfully");
    return ESP_OK;
}

esp_err_t nfc_service_check_card(nfc_tag_info_t *out_tag, uint32_t timeout_ms)
{
    esp_err_t ret = nfc_driver_autopoll(out_tag, timeout_ms);

    if (ret == ESP_OK)
    {
        ESP_LOGD(TAG, "Card found. SAK: 0x%02X", out_tag->sak);

        if (_is_mifare_1k(out_tag->sak) && out_tag->uid_len > 0)
        {
            ESP_LOGI(TAG, "Enroll: Valid Mifare 1K detected!");
            ESP_LOG_BUFFER_HEX(TAG, out_tag->uid, out_tag->uid_len);
            return ESP_OK;
        }
        else
        {
            ESP_LOGW(TAG, "Ignored non-Mifare 1K card (SAK: 0x%02X)", out_tag->sak);
            return ESP_ERR_INVALID_ARG;
        }
    }
    // else
    // {
    //     ESP_LOGE(TAG, "%s write failed: %s!", __func__, esp_err_to_name(ret));
    // }
    return ret;
}

esp_err_t nfc_service_verify_and_read(nfc_tag_info_t *tag, uint8_t block, uint8_t *key, uint8_t *out_data)
{
    if (!tag || !key || !out_data)
    {
        return ESP_ERR_INVALID_ARG;
    }
    nfc_auth_info_t auth_info;

    auth_info.type = NFC_KEY_TYPE_A;

    memcpy(auth_info.key, key, 6);

    esp_err_t err = nfc_driver_mifare_auth(tag, block, &auth_info);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Auth failed for block %d", block);
        return err;
    }

    nfc_block_data_t temp_block;

    err = nfc_driver_read_block(block, &temp_block);

    if (err == ESP_OK)
    {
        memcpy(out_data, temp_block.bytes, 16);
    }
    else
    {
        ESP_LOGE(TAG, "Read failed for block %d", block);
    }

    return err;
}

esp_err_t nfc_service_sleep(void)
{
    return nfc_driver_sleep();
}

esp_err_t nfc_service_wake(void)
{
    return nfc_driver_wake();
}

void nfc_service_force_wakeup(void)
{
    nfc_driver_force_wakeup();
}