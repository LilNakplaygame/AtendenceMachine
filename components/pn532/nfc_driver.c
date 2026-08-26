#include "nfc_driver.h"
#include "pn532_driver_i2c.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>

// ================= CONFIG DEBUG =================
// Đổi thành 0 nếu muốn tắt chế độ Debug (chỉ hiện lỗi)
// Đổi thành 1 để hiện chi tiết quá trình init và dữ liệu đọc/ghi
// #define DEBUG_NFC 1

static const char *TAG = "NFC_DRIVER";

static pn532_io_handle_t pn532_handle = NULL;

static esp_err_t _parse_autopoll_data(const uint8_t *blk, uint8_t blk_len, nfc_tag_info_t *out)
{
    if (!blk || !out || blk_len < 5)
        return ESP_ERR_INVALID_ARG;

    uint8_t idx = 0;
    out->tg = blk[idx++];
    out->atqa = ((uint16_t)blk[idx++] << 8);
    out->atqa |= blk[idx++];
    out->sak = blk[idx++];
    out->uid_len = blk[idx++];

    if (out->uid_len > sizeof(out->uid) || (idx + out->uid_len) > blk_len)
    {
        return ESP_ERR_INVALID_SIZE;
    }

    memcpy(out->uid, &blk[idx], out->uid_len);
    return ESP_OK;
}

esp_err_t nfc_driver_init(nfc_driver_config_t *config)
{
    ESP_LOGW(TAG, "Start: %s", __func__);
    if (!config)
    {
        ESP_LOGE(TAG, "Config structure is NULL");
        return ESP_ERR_INVALID_ARG;
    }
    // Cấp phát bộ nhớ cho handle
    if (pn532_handle == NULL)
    {
        pn532_handle = (pn532_io_handle_t)malloc(sizeof(pn532_io_t));
        if (!pn532_handle)
            return ESP_ERR_NO_MEM;
    }

    vTaskDelay(pdMS_TO_TICKS(100));

#if DEBUG_NFC
    ESP_LOGI(TAG, "Init I2C: SDA=%d, SCL=%d, Port=%d", config->sda_io_num, config->scl_io_num, config->i2c_port_num);
#endif

    // Khởi tạo I2C driver với thông số từ struct config
    esp_err_t ret = pn532_new_driver_i2c(
        config->sda_io_num,
        config->scl_io_num,
        config->rst_io_num,
        config->irq_io_num,
        config->i2c_port_num,
        pn532_handle);

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "I2C Driver Init Failed: %s", esp_err_to_name(ret));
        free(pn532_handle);
        pn532_handle = NULL;
        return ret;
    }

    vTaskDelay(pdMS_TO_TICKS(100));

    // Wakeup và bắt tay với PN532
    ret = pn532_init(pn532_handle);
    if (ret != ESP_OK)
    {
        // ESP_LOGE(TAG, "PN532 Handshake Failed");
        ESP_LOGE(TAG, "Loi: %s", esp_err_to_name(ret));
        pn532_delete_driver(pn532_handle); // Cleanup driver
        free(pn532_handle);
        pn532_handle = NULL;
        return ret;
    }
    return ESP_OK;
}

esp_err_t nfc_driver_scan_passive(nfc_tag_info_t *out_tag, uint32_t timeout_ms)
{
    if (!pn532_handle)
        return ESP_ERR_INVALID_STATE;

    memset(out_tag, 0, sizeof(nfc_tag_info_t));
    out_tag->uid_len = 10;

    // if (!_nfc_lock(timeout_ms + 100))
    //     return ESP_ERR_TIMEOUT;

    esp_err_t ret = pn532_read_passive_target_id(
        pn532_handle,
        PN532_BRTY_ISO14443A_106KBPS,
        out_tag->uid,
        &out_tag->uid_len,
        timeout_ms);

    // _nfc_unlock();

#if DEBUG_NFC
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Passive Scan: UID Found (%d bytes)", out_tag->uid_len);
        ESP_LOG_BUFFER_HEX(TAG, out_tag->uid, out_tag->uid_len);
    }
#endif

    return ret;
}

esp_err_t nfc_driver_autopoll(nfc_tag_info_t *out_tag, uint32_t timeout_ms)
{
    if (!pn532_handle)
    {
        return ESP_ERR_INVALID_STATE;
    }

    const uint8_t types[] = {0x10}; // Mifare Type A
    pn532_autopoll_result_t res;
    memset(&res, 0, sizeof(res));

    uint8_t period = 1;  // Mặc định 1 đơn vị = 150ms
    uint8_t poll_nr = 1; // Mặc định quét 1 lần

    if (timeout_ms == portMAX_DELAY)
    {
        // Chế độ vĩnh viễn
        poll_nr = 0xFF; // 0xFF nghĩa là quét mãi mãi cho đến khi có thẻ
        period = 0x01;  // Quét mỗi 150ms một lần (nhanh nhạy)
    }
    else
    {

        uint32_t total_units = timeout_ms / 150;

        // Làm tròn: Nếu < 150ms thì vẫn quét ít nhất 1 lần
        if (total_units == 0 && timeout_ms > 0)
            total_units = 1;

        if (total_units <= 254)
        {
            // Trường hợp phổ biến: Thời gian < 38 giây (254 * 150ms = 38100ms)
            // Giữ Period = 1 (150ms) để phản hồi nhanh nhất
            poll_nr = (uint8_t)total_units;
            period = 1;
        }
        else
        {
            // Trường hợp hiếm: Thời gian > 38 giây
            // Bắt buộc phải tăng Period lên vì PollNr tối đa chỉ là 254 (0xFF là vĩnh viễn)

            // Tính Period cần thiết để nhét vừa vào PollNr = 254
            // period = total_units / 254 (Làm tròn lên)
            uint32_t calc_period = (total_units + 253) / 254;

            if (calc_period > 0xFF)
                calc_period = 0xFF; // Giới hạn max

            period = (uint8_t)calc_period;

            // Tính lại PollNr dựa trên Period mới
            poll_nr = (uint8_t)(total_units / period);
            if (poll_nr == 0)
                poll_nr = 1;
        }
    }

    // --- GỬI LỆNH ---

    // MẸO: Cộng thêm một chút thời gian (ví dụ 100ms) vào timeout của ESP32
    // Để đảm bảo ESP32 không bị timeout trước khi PN532 kịp trả về kết quả "Không thấy thẻ"
    uint32_t driver_timeout = (timeout_ms == portMAX_DELAY) ? 0 : (timeout_ms + 100);

    esp_err_t err = pn532_in_auto_poll(
        pn532_handle,
        poll_nr,
        period,
        types, 1,
        &res,
        driver_timeout);

    if (err != ESP_OK)
    {
        return err;
    }
    // Kiểm tra xem có bắt được thẻ nào không
    if (res.nb_targets == 0)
        return ESP_ERR_NOT_FOUND; // Hết giờ mà không thấy thẻ

    esp_err_t parse_ret = _parse_autopoll_data(res.targets[0].data, res.targets[0].len, out_tag);

#if DEBUG_NFC
    if (parse_ret == ESP_OK)
    {
        ESP_LOGI(TAG, "AutoPoll: Target Found. SAK: 0x%02X", out_tag->sak);
        ESP_LOG_BUFFER_HEX(TAG, out_tag->uid, out_tag->uid_len);
    }
    else
    {
        ESP_LOGW(TAG, "AutoPoll: Parse Error");
    }
#endif

    return parse_ret;
}

esp_err_t nfc_driver_mifare_auth(const nfc_tag_info_t *tag, uint8_t block_num,
                                 const nfc_auth_info_t *auth_info)
{
    if (!pn532_handle || !tag || !auth_info)
        return ESP_ERR_INVALID_ARG;

    uint8_t cmd[16];
    uint8_t resp[2];
    uint8_t resp_len = sizeof(resp);

    // Lắp ghép lệnh Auth theo cấu trúc PN532 yêu cầu
    cmd[0] = auth_info->type;                // 0x60 (A) hoặc 0x61 (B)-
    cmd[1] = block_num;                      // Block muốn auth
    memcpy(&cmd[2], auth_info->key, 6);      // 6 bytes Key
    memcpy(&cmd[8], tag->uid, tag->uid_len); // UID thẻ (4 hoặc 7 bytes)

    // Tính tổng độ dài lệnh gửi đi (quan trọng vì UID có thể 4 hoặc 7 bytes)
    uint8_t total_cmd_len = 8 + tag->uid_len;

    // Gửi lệnh xuống PN532
    esp_err_t ret = pn532_in_data_exchange(pn532_handle, cmd, total_cmd_len, resp, &resp_len);

    if (ret != ESP_OK)
    {
#if DEBUG_NFC
        ESP_LOGW(TAG, "Auth Block %d: Exchange Failed", block_num);
#endif
        return ret;
    }

    // Kiểm tra byte trạng thái trả về từ thẻ
    if (resp_len < 1 || (resp[0] & 0x3F) != 0)
    {
#if DEBUG_NFC
        ESP_LOGE(TAG, "Auth Block %d: Refused (Status: 0x%02X)", block_num, resp[0]);
#endif
        return ESP_FAIL;
    }

    return ESP_OK;
}

esp_err_t nfc_driver_read_block(uint8_t block_num, nfc_block_data_t *out_block)
{
    if (!pn532_handle || !out_block)
        return ESP_ERR_INVALID_ARG;

    uint8_t cmd[] = {MIFARE_CMD_READ, block_num};
    uint8_t resp[18];
    uint8_t resp_len = sizeof(resp);

    esp_err_t ret = pn532_in_data_exchange(pn532_handle, cmd, sizeof(cmd), resp, &resp_len);

    if (ret != ESP_OK)
        return ret;
    if (resp_len < 17 || (resp[0] & 0x3F) != 0)
    {
        return ESP_FAIL;
    }

    // Copy dữ liệu an toàn vào struct (bỏ byte đầu là status)
    memcpy(out_block->bytes, &resp[1], 16);

#if DEBUG_NFC
    ESP_LOGI(TAG, "Read Block %d Data:", block_num);
    ESP_LOG_BUFFER_HEX(TAG, out_block->bytes, 16);
#endif

    return ESP_OK;
}

esp_err_t nfc_driver_write_block(uint8_t block_num, const nfc_block_data_t *in_block)
{
    if (!pn532_handle || !in_block)
        return ESP_ERR_INVALID_ARG;

    uint8_t cmd[18]; // 1 byte cmd + 1 byte addr + 16 bytes data
    uint8_t resp[2];
    uint8_t resp_len = sizeof(resp);

    cmd[0] = MIFARE_CMD_WRITE;
    cmd[1] = block_num;
    // Copy dữ liệu từ struct vào buffer lệnh
    memcpy(&cmd[2], in_block->bytes, 16);

    esp_err_t ret = pn532_in_data_exchange(pn532_handle, cmd, sizeof(cmd), resp, &resp_len);

    if (ret != ESP_OK)
        return ret;

    // Kiểm tra status byte
    if (resp_len < 1 || (resp[0] & 0x3F) != 0)
    {
        return ESP_FAIL;
    }

#if DEBUG_NFC
    ESP_LOGI(TAG, "Write Block %d: Success", block_num);
#endif

    return ESP_OK;
}

esp_err_t nfc_driver_sleep(void)
{
    if (!pn532_handle)
        return ESP_FAIL;
    return pn532_hard_power_down(pn532_handle);
}

esp_err_t nfc_driver_wake(void)
{
    if (!pn532_handle)
    {
        return ESP_FAIL;
    }
    return pn532_hard_wake_up(pn532_handle);
}

void nfc_driver_force_wakeup(void)
{
    if (pn532_handle)
    {
        pn532_force_wakeup(pn532_handle);
    }
}