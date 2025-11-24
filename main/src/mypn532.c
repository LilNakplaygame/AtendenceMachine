#include "mypn532.h"
#include "pn532_driver_i2c.h"
#include "pn532_driver.h"
#include "pn532.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "MYPN532";

static pn532_io_handle_t pn532 = NULL;
static SemaphoreHandle_t s_pn_mutex = NULL;

bool mypn532_lock(uint32_t timeout_ms)
{
    if (!s_pn_mutex)
        return false;
    return xSemaphoreTake(s_pn_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void mypn532_unlock(void)
{
    if (s_pn_mutex)
        xSemaphoreGive(s_pn_mutex);
}

esp_err_t mypn532_init(void)
{
    if (s_pn_mutex == NULL)
    {
        s_pn_mutex = xSemaphoreCreateMutex();
        if (!s_pn_mutex)
        {
            ESP_LOGE(TAG, "Create mutex failed");
            return ESP_ERR_NO_MEM;
        }
    }

    esp_err_t ret;

    ESP_LOGI(TAG, "Initializing PN532 NFC reader...");
    ESP_LOGI(TAG, "SDA Pin: GPIO%d, SCL Pin: GPIO%d", CONFIG_PN532_SDA_PIN, CONFIG_PN532_SCL_PIN);

    // Allocate memory for PN532 handle
    pn532 = (pn532_io_handle_t)malloc(sizeof(pn532_io_t));
    if (pn532 == NULL)
    {
        ESP_LOGE(TAG, "Failed to allocate memory for PN532");
        return ESP_ERR_NO_MEM;
    }

    // Give PN532 time to power up
    vTaskDelay(pdMS_TO_TICKS(500));

    // Initialize the PN532 with I2C driver with IRQ support
    ESP_LOGI(TAG, "Configuring I2C driver with IRQ on GPIO%d...", CONFIG_PN532_IRQ_PIN);
    ret = pn532_new_driver_i2c(CONFIG_PN532_SDA_PIN, CONFIG_PN532_SCL_PIN,
                               CONFIG_PN532_RST_PIN, CONFIG_PN532_IRQ_PIN, I2C_NUM_0, pn532);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to initialize PN532 I2C driver: %s", esp_err_to_name(ret));
        free(pn532);
        return ret;
    }

    // Wait a bit after I2C initialization
    vTaskDelay(pdMS_TO_TICKS(100));

    ESP_LOGI(TAG, "Initializing PN532 device...");
    if (!mypn532_lock(PN532_TIMEOUT_SHORT_MS))
    {
        ESP_LOGE(TAG, "Lock timeout (init)");
        // dọn tài nguyên ...
        return ESP_ERR_TIMEOUT;
    }
    ret = pn532_init(pn532);
    mypn532_unlock();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to initialize PN532: %s", esp_err_to_name(ret));
        pn532_delete_driver(pn532);
        free(pn532);
        return ret;
    }

    // Wait a bit after device initialization
    vTaskDelay(pdMS_TO_TICKS(100));

    // Get firmware version to verify communication
    ESP_LOGI(TAG, "Reading firmware version...");
    uint32_t firmware_version;
    ret = pn532_get_firmware_version(pn532, &firmware_version);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to get firmware version: %s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "Check I2C connections:");
        ESP_LOGE(TAG, "  - SDA should be connected to GPIO%d", CONFIG_PN532_SDA_PIN);
        ESP_LOGE(TAG, "  - SCL should be connected to GPIO%d", CONFIG_PN532_SCL_PIN);
        ESP_LOGE(TAG, "  - VCC should be 3.3V or 5V");
        ESP_LOGE(TAG, "  - GND should be connected");
        ESP_LOGE(TAG, "  - Make sure PN532 is in I2C mode (SEL0=OFF, SEL1=ON)");
        return ret;
    }

    ESP_LOGI(TAG, "PN532 firmware version: %lu.%lu",
             (firmware_version >> 16) & 0xFF,
             (firmware_version >> 8) & 0xFF);

    // Configure SAM (Security Access Module)
    ESP_LOGI(TAG, "Configuring SAM...");
    ret = pn532_SAM_config(pn532);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to configure SAM: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "PN532 initialized successfully");
    return ESP_OK;
}

esp_err_t mypn532_read_mifare_card(uint8_t *uid, uint8_t *uid_len)
{
    if (!pn532)
        return ESP_ERR_INVALID_STATE;
    if (!uid || !uid_len)
        return ESP_ERR_INVALID_ARG;
    *uid_len = 7;

    if (!mypn532_lock(PN532_ATTENDANCE_TIMEOUT_MS + 100))
    {
        ESP_LOGD(TAG, "Attendance: Lock timeout (PN532 busy)");
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t ret = pn532_read_passive_target_id(pn532, PN532_BRTY_ISO14443A_106KBPS, uid, uid_len, PN532_ATTENDANCE_TIMEOUT_MS);
    mypn532_unlock();
    if (ret != ESP_OK)
    {
        if (ret == ESP_ERR_TIMEOUT)
        {
            ESP_LOGD(TAG, "No card detected");
        }
        else
        {
            ESP_LOGE(TAG, "Failed to read passive target");
        }
        return ret;
    }

    // Print UID
    ESP_LOGI(TAG, "Card detected! UID length: %d bytes", *uid_len);
    ESP_LOG_BUFFER_HEX(TAG, uid, *uid_len);

    return ESP_OK;
}

static esp_err_t parse_autopoll_typeA(const uint8_t *blk, uint8_t blk_len, mifare_a_info_t *out)
{
    if (!blk || !out)
        return ESP_ERR_INVALID_ARG;
    if (blk_len < 5)
        return ESP_FAIL; // Tg + ATQA(2) + SAK + Len

    uint8_t idx = 0;
    memset(out, 0, sizeof(*out));

    out->tg = blk[idx++];
    out->atqa = ((uint16_t)blk[idx++] << 8);
    out->atqa |= blk[idx++];
    out->sak = blk[idx++];
    out->uid_len = blk[idx++];

    if (out->uid_len > sizeof(out->uid) || (idx + out->uid_len) > blk_len)
        return ESP_FAIL;

    memcpy(out->uid, &blk[idx], out->uid_len);
    return ESP_OK;
}

static inline bool is_mifare_1k(uint8_t sak) { return sak == 0x08; }

esp_err_t mypn532_read_mifare_card_for_enroll(
    uint8_t *uid,
    uint8_t *uid_len,
    int max_retries,
    uint32_t timeout)
{
    (void)max_retries;

    if (!pn532)
        return ESP_ERR_INVALID_STATE;
    if (!uid || !uid_len)
        return ESP_ERR_INVALID_ARG;

    *uid_len = 0;

    const uint8_t types[] = {0x10};

    uint8_t poll_nr = 2;
    uint8_t period = 3;

    if (timeout == 0)
    {
        timeout = 5000;
    }

    TickType_t start_ticks = xTaskGetTickCount();

    ESP_LOGI(TAG,
             "Enroll(AP-direct): start waiting for card, total timeout=%lums",
             timeout);

    while (1)
    {
        TickType_t now = xTaskGetTickCount();
        uint32_t elapsed_ms =
            (uint32_t)((now - start_ticks) * portTICK_PERIOD_MS);

        if (elapsed_ms >= timeout)
        {
            ESP_LOGI(TAG,
                     "Enroll(AP-direct): timeout after %lums, no card",
                     elapsed_ms);
            return ESP_ERR_TIMEOUT; // hết 10s mà không có thẻ
        }

        // thời gian còn lại
        uint32_t remain_ms = timeout - elapsed_ms;

        // mỗi vòng chỉ chờ IRQ tối đa 500ms để còn check lại timeout tổng
        int32_t round_timeout =
            (remain_ms > 500) ? 500 : (int32_t)remain_ms;

        pn532_autopoll_result_t res;
        memset(&res, 0, sizeof(res));

        ESP_LOGD(TAG,
                 "Enroll(AP-direct): InAutoPoll (poll_nr=%u, period=%u, round_timeout=%ld)",
                 poll_nr, period, (long)round_timeout);

        esp_err_t err = pn532_in_auto_poll(
            pn532,
            poll_nr,
            period,
            types, 1,
            &res,
            round_timeout); // đây chỉ là thời gian chờ IRQ 1 vòng

        // ====== XỬ LÝ KẾT QUẢ 1 VÒNG ======

        if (err == ESP_ERR_TIMEOUT)
        {
            // vòng này không có IRQ, coi như chưa thấy thẻ → quay lại while nếu chưa hết 10s
            ESP_LOGD(TAG, "Enroll(AP-direct): round timeout, no IRQ");
            continue;
        }
        else if (err != ESP_OK)
        {
            ESP_LOGW(TAG,
                     "Enroll(AP-direct): InAutoPoll error: %s",
                     esp_err_to_name(err));
            continue;
            // return err;
        }

        if (res.nb_targets == 0)
        {
            ESP_LOGD(TAG,
                     "Enroll(AP-direct): round finished, nb_targets=0, continue");
            continue;
        }

        for (uint8_t i = 0; i < res.nb_targets; ++i)
        {
            const pn532_autopoll_target_t *t = &res.targets[i];

            mifare_a_info_t info;
            if (parse_autopoll_typeA(t->data, t->len, &info) == ESP_OK)
            {
                ESP_LOGD(TAG,
                         "Enroll(AP-direct): Target %u -> Tg=%u ATQA=0x%04X SAK=0x%02X UIDlen=%u",
                         i, info.tg, info.atqa, info.sak, info.uid_len);

                if (is_mifare_1k(info.sak) && info.uid_len > 0)
                {
                    *uid_len = info.uid_len;
                    memcpy(uid, info.uid, info.uid_len);

                    ESP_LOGI(TAG, "Enroll(AP-direct): Mifare 1K detected, UID:");
                    ESP_LOG_BUFFER_HEX(TAG, uid, *uid_len);
                    return ESP_OK;
                }
            }
            else
            {
                ESP_LOGW(TAG,
                         "Enroll(AP-direct): parse_autopoll_typeA failed for target %u",
                         i);
            }
        }

        ESP_LOGD(TAG,
                 "Enroll(AP-direct): round had targets but none is Mifare 1K, continue");
        // quay lại while; nếu chưa đủ timeout tổng thì tiếp tục chờ
    }
}

esp_err_t mypn532_authenticate(uint8_t *uid, uint8_t uid_len, uint8_t block_number,
                               uint8_t key_number, uint8_t *key)
{
    if (!pn532)
        return ESP_ERR_INVALID_STATE;
    if (!uid || !key)
        return ESP_ERR_INVALID_ARG;
    if (!(uid_len == 4 || uid_len == 7))
        uid_len = 7; // chốt 4/7; nếu khác thì thử 7

    esp_err_t ret = ESP_FAIL;
    uint8_t cmd[12]; // 2 + 6 + max 4 (nếu UID 7 thì cmd cần to hơn)
    uint8_t response[2];
    uint8_t response_len = sizeof(response);

    // Nếu UID 7 bytes, cần buffer lớn hơn 12 → dùng stack tạm
    uint8_t tmp_cmd[16];
    uint8_t *pcmd = (uid_len > 4) ? tmp_cmd : cmd;

    pcmd[0] = key_number ? MIFARE_CMD_AUTH_B : MIFARE_CMD_AUTH_A;
    pcmd[1] = block_number;
    memcpy(&pcmd[2], key, 6);
    memcpy(&pcmd[8], uid, uid_len);

    if (!mypn532_lock(PN532_TIMEOUT_SHORT_MS))
        return ESP_ERR_TIMEOUT;

    ret = pn532_in_data_exchange(pn532, pcmd, 8 + uid_len, response, &response_len);

    mypn532_unlock();

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Auth block %u failed: %s", block_number, esp_err_to_name(ret));
        return ret;
    }

    if (response_len < 1 || (response[0] & 0x3F) != 0)
    {
        ESP_LOGE(TAG, "Auth status 0x%02X for block %u", response[0], block_number);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Authenticated block %u OK", block_number);
    return ESP_OK;
}

esp_err_t mypn532_read_block(uint8_t block_number, uint8_t *data)
{
    if (!pn532)
        return ESP_ERR_INVALID_STATE;
    if (!data)
        return ESP_ERR_INVALID_ARG;

    esp_err_t ret = ESP_FAIL;
    uint8_t cmd[2] = {MIFARE_CMD_READ, block_number};
    uint8_t response[18]; // status + 16 data + pad
    uint8_t response_len = sizeof(response);

    if (!mypn532_lock(PN532_TIMEOUT_SHORT_MS))
        return ESP_ERR_TIMEOUT;

    ret = pn532_in_data_exchange(pn532, cmd, sizeof(cmd), response, &response_len);

    mypn532_unlock();

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Read block %u failed: %s", block_number, esp_err_to_name(ret));
        return ret;
    }

    if (response_len < 17 || (response[0] & 0x3F) != 0)
    {
        ESP_LOGE(TAG, "Read block %u status=0x%02X len=%u", block_number, response[0], response_len);
        return ESP_FAIL;
    }

    memcpy(data, &response[1], 16);
    ESP_LOGI(TAG, "Block %u data:", block_number);
    ESP_LOG_BUFFER_HEX(TAG, data, 16);
    return ESP_OK;
}

esp_err_t mypn532_write_block(uint8_t block_number, uint8_t *data)
{
    if (!pn532)
        return ESP_ERR_INVALID_STATE;
    if (!data)
        return ESP_ERR_INVALID_ARG;

    esp_err_t ret = ESP_FAIL;
    uint8_t cmd[18];
    uint8_t response[2];
    uint8_t response_len = sizeof(response);

    cmd[0] = MIFARE_CMD_WRITE;
    cmd[1] = block_number;
    memcpy(&cmd[2], data, 16);

    if (!mypn532_lock(PN532_TIMEOUT_MED_MS))
        return ESP_ERR_TIMEOUT;

    ret = pn532_in_data_exchange(pn532, cmd, sizeof(cmd), response, &response_len);

    mypn532_unlock();

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Write block %u failed: %s", block_number, esp_err_to_name(ret));
        return ret;
    }

    if (response_len < 1 || (response[0] & 0x3F) != 0)
    {
        ESP_LOGE(TAG, "Write block %u status=0x%02X", block_number, response[0]);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Write block %u OK", block_number);
    return ESP_OK;
}

esp_err_t mypn532_autopoll_read_mifare1k_uid(uint8_t *uid, uint8_t *uid_len,
                                             uint8_t poll_nr, uint8_t period,
                                             int32_t timeout_ms)
{
    if (!pn532)
        return ESP_ERR_INVALID_STATE;
    if (!uid || !uid_len)
        return ESP_ERR_INVALID_ARG;

    const uint8_t types[] = {0x10};

    pn532_autopoll_result_t res;
    memset(&res, 0, sizeof(res));

    esp_err_t err = pn532_in_auto_poll(pn532,
                                       poll_nr,
                                       period,
                                       types, 1,
                                       &res,
                                       timeout_ms);

    if (err != ESP_OK)
    {
        ESP_LOGW(TAG, "InAutoPoll error: %s", esp_err_to_name(err));
        return err;
    }
    // uint32_t est_ms = (uint32_t)poll_nr * (uint32_t)period * 150u + 1500u;
    // if (timeout_ms > 0 && (uint32_t)timeout_ms > est_ms)
    //     est_ms = timeout_ms + 500;
    // if (!mypn532_lock(est_ms))
    // {
    //     ESP_LOGW(TAG, "InAutoPoll: lock timeout");
    //     return ESP_ERR_TIMEOUT;
    // }

    if (res.nb_targets == 0)
    {
        ESP_LOGI(TAG, "InAutoPoll: không thấy thẻ");
        // mypn532_unlock();
        return ESP_ERR_NOT_FOUND;
    }

    for (uint8_t i = 0; i < res.nb_targets; ++i)
    {
        const pn532_autopoll_target_t *t = &res.targets[i];

        mifare_a_info_t info;
        if (parse_autopoll_typeA(t->data, t->len, &info) == ESP_OK)
        {
            ESP_LOGD(TAG, "Tg=%u ATQA=0x%04X SAK=0x%02X UIDlen=%u",
                     info.tg, info.atqa, info.sak, info.uid_len);
            if (is_mifare_1k(info.sak) && info.uid_len > 0)
            {
                *uid_len = info.uid_len;
                memcpy(uid, info.uid, info.uid_len);
                ESP_LOGI(TAG, "InAutoPoll: Mifare 1K detected, UID:");
                ESP_LOG_BUFFER_HEX(TAG, uid, *uid_len);
                // mypn532_unlock();
                return ESP_OK;
            }
        }
    }
    ESP_LOGI(TAG, "InAutoPoll: có thẻ nhưng không phải Mifare 1K");
    // mypn532_unlock();
    return ESP_ERR_NOT_FOUND;
}