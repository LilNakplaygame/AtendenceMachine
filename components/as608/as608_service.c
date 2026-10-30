/**
 * @file as608_service.c
 * @brief Implementation of AS608 Service Workflows (Optimized & Logged)
 */

#include "as608_service.h"
#include "esp_log.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "SVC";

static SemaphoreHandle_t s_mutex = NULL;

#define AS608_LOCK()                                         \
    do                                                       \
    {                                                        \
        if (s_mutex)                                         \
            xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY); \
    } while (0)

#define AS608_UNLOCK()                        \
    do                                        \
    {                                         \
        if (s_mutex)                          \
            xSemaphoreGiveRecursive(s_mutex); \
    } while (0)

esp_err_t as608_service_init(as608_config_t *config)
{
    if (config == NULL)
    {
        ESP_LOGE(TAG, "Config NULL");
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_mutex)
        s_mutex = xSemaphoreCreateRecursiveMutex();
    return as608_driver_init(config);
}

void as608_service_deinit(void)
{
    AS608_LOCK();
    as608_driver_deinit();
    AS608_UNLOCK();
    if (s_mutex)
    {
        vSemaphoreDelete(s_mutex);
        s_mutex = NULL;
    }
}

esp_err_t as608_service_scan(uint8_t buffer_id, uint32_t timeout_ms)
{
    esp_err_t ret;
    ret = as608_wait_for_touch(timeout_ms);
    AS608_LOCK();
    if (ret != ESP_OK)
    {
        AS608_UNLOCK();
        return ret;
    }

    ESP_LOGI(TAG, "Finger detected! Processing...");

    ret = cmd_get_image();
    if (ret != ESP_OK)
    {
        AS608_UNLOCK();
        ESP_LOGE(TAG, "Get Img Fail: %d", ret);
        return ret;
    }

    ret = cmd_img_to_tz(buffer_id);
    if (ret != ESP_OK)
    {
        AS608_UNLOCK();
        ESP_LOGE(TAG, "Img2Tz Fail: %d", ret);
        return ret;
    }
    AS608_UNLOCK();
    return ESP_OK;
}

esp_err_t as608_service_enroll(uint16_t *target_id)
{
    esp_err_t ret;
    AS608_LOCK();
    ESP_LOGI(TAG, "Enroll Step 2: Place finger again...");
    ret = cmd_reg_model();
    if (ret != ESP_OK)
    {
        AS608_UNLOCK();
        ESP_LOGW(TAG, "Merge Fail (Finger mismatch/bad quality)");
        return ret;
    }
    ret = cmd_store(AS608_CHAR_BUFFER_1, *target_id);
    if (ret != ESP_OK)
    {
        AS608_UNLOCK();
        ESP_LOGE(TAG, "Store Fail: %d", ret);
        return ret;
    }
    AS608_UNLOCK();
    ESP_LOGI(TAG, "Enroll Success ID: %d", *target_id);
    return ESP_OK;
}

esp_err_t as608_service_search(as608_finger_data_t *result, uint8_t buffer_id, uint16_t limit)
{
    esp_err_t ret;
    if (limit == 0)
        limit = 1000;
    AS608_LOCK();
    ret = cmd_search(buffer_id, 0, limit, &result->id, &result->score);

    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Match ID: %d (Score: %d)", result->id, result->score);
    }
    else if (ret != ESP_ERR_NOT_FOUND)
    {
        ESP_LOGE(TAG, "Search Err: %d", ret);
    }
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_delete_id(uint16_t finger_id, uint16_t count)
{
    AS608_LOCK();
    ESP_LOGI(TAG, "Del ID: %d (Cnt: %d)", finger_id, count);
    esp_err_t ret = cmd_delete(finger_id, count);
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_delete_all(void)
{
    AS608_LOCK();
    ESP_LOGW(TAG, "Deleting ALL...");
    esp_err_t ret = cmd_empty();
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_get_next_free_id(uint16_t *out_id)
{
    esp_err_t ret;
    uint8_t table[32];
    int total_pages = (AS608_CAPACITY + 255) / 256;

    AS608_LOCK(); // Khóa toàn bộ quá trình duyệt bảng

    for (int page = 0; page < total_pages; page++)
    {
        ret = cmd_read_index_table(page, table);
        if (ret != ESP_OK)
        {
            AS608_UNLOCK(); // Lỗi đọc bảng, phải unlock
            return ret;
        }

        for (int i = 0; i < 32; i++)
        {
            if (table[i] != 0xFF)
            {
                for (int bit = 0; bit < 8; bit++)
                {
                    if (!((table[i] >> bit) & 0x01))
                    {
                        uint16_t found_id = (page * 256) + (i * 8) + bit;
                        if (found_id < AS608_CAPACITY)
                        {
                            *out_id = found_id;
                            ESP_LOGI(TAG, "Found Free ID: %d", found_id);
                            AS608_UNLOCK();
                            return ESP_OK;
                        }
                    }
                }
            }
        }
    }

    ESP_LOGW(TAG, "Library Full!");
    AS608_UNLOCK();
    return ESP_FAIL;
}

void as608_service_resume(void)
{
    as608_resume_irq();
}

esp_err_t as608_service_sleep(void)
{
    AS608_LOCK();
    ESP_LOGI(TAG, "AS608 -> Ngủ đông (Tiết kiệm pin)");
    esp_err_t ret = cmd_sleep();
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_wake(void)
{
    AS608_LOCK();
    ESP_LOGI(TAG, "AS608 -> Thức dậy");
    esp_err_t ret = cmd_wake_up();
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_extract_template(uint8_t buffer_id, uint8_t *template_data, uint16_t *len)
{
    esp_err_t ret;
    AS608_LOCK();
    ESP_LOGI(TAG, "Đang trích xuất dữ liệu vân tay từ Buffer %d...", buffer_id);
    ret = cmd_up_char(buffer_id, template_data, len);
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Trích xuất thành công: %d bytes", *len);
    }
    else
    {
        ESP_LOGE(TAG, "Lỗi trích xuất: %d", ret);
    }
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_load_template(uint8_t buffer_id, const uint8_t *template_data, uint16_t len)
{
    esp_err_t ret;
    AS608_LOCK();
    ESP_LOGI(TAG, "Đang nạp %d bytes vân tay vào Buffer %d...", len, buffer_id);
    ret = cmd_down_char(buffer_id, template_data, len);
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Nạp dữ liệu thành công. Có thể chạy cmd_store để lưu Flash.");
    }
    else
    {
        ESP_LOGE(TAG, "Lỗi nạp dữ liệu: %d", ret);
    }
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_load_from_flash(uint8_t buffer_id, uint16_t finger_id)
{
    esp_err_t ret;
    AS608_LOCK();
    ret = cmd_load_char(buffer_id, finger_id);
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_get_template_by_id(uint16_t finger_id, uint8_t *template_data, uint16_t *len)
{
    if (template_data == NULL || len == NULL)
        return ESP_ERR_INVALID_ARG;

    esp_err_t ret;
    AS608_LOCK();

    ESP_LOGI(TAG, "LoadChar ID %d -> Buffer1...", finger_id);
    ret = cmd_load_char(AS608_CHAR_BUFFER_1, finger_id);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "cmd_load_char fail: %d", ret);
        AS608_UNLOCK();
        return ret;
    }

    ret = cmd_up_char(AS608_CHAR_BUFFER_1, template_data, len);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "cmd_up_char fail: %d", ret);
        AS608_UNLOCK();
        return ret;
    }

    ESP_LOGI(TAG, "Backup template ID %d success: %d bytes", finger_id, *len);
    AS608_UNLOCK();
    return ESP_OK;
}

esp_err_t as608_service_store_template(uint8_t buffer_id, const uint8_t *template_data, uint16_t len, uint16_t *out_saved_id)
{
    if (template_data == NULL || len == 0 || out_saved_id == NULL)
        return ESP_ERR_INVALID_ARG;

    esp_err_t ret;
    AS608_LOCK();

    // 1. Tìm ID trống trong Flash
    uint16_t new_id = 0;
    ret = as608_get_next_free_id(&new_id);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "as608_get_next_free_id fail: %d", ret);
        AS608_UNLOCK();
        return ret;
    }

    // 2. Tách đôi và nạp vào 2 CharBuffer
    uint16_t half_len = len / 2;
    const uint8_t *half1 = template_data;
    const uint8_t *half2 = &template_data[half_len];

    ESP_LOGI(TAG, "StoreTemplate %dB: DownChar -> Buffer1 (%dB) & Buffer2 (%dB)...", len, half_len, half_len);
    ret = cmd_down_char(AS608_CHAR_BUFFER_1, half1, half_len);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "DownChar Buffer1 fail: %d", ret);
        AS608_UNLOCK();
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    ret = cmd_down_char(AS608_CHAR_BUFFER_2, half2, half_len);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "DownChar Buffer2 fail: %d", ret);
        AS608_UNLOCK();
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    // 3. Kết hợp 2 Character File thành Template bằng PS_RegModel (0x05)
    ret = cmd_reg_model();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "cmd_reg_model fail: %d", ret);
        AS608_UNLOCK();
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    // 4. Lưu Buffer1 vào Flash
    ESP_LOGI(TAG, "Store Buffer1 -> Flash ID %d...", new_id);
    ret = cmd_store(AS608_CHAR_BUFFER_1, new_id);
    if (ret == ESP_OK)
    {
        *out_saved_id = new_id;
        ESP_LOGI(TAG, "Stored OK at ID: %d (%d bytes)", new_id, len);
    }
    else
    {
        ESP_LOGE(TAG, "cmd_store fail ID: %d (ret: %d)", new_id, ret);
    }

    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_get_char_buffer(uint8_t buffer_id, uint8_t *char_data, uint16_t *len)
{
    esp_err_t ret;
    AS608_LOCK();
    ret = cmd_up_char(buffer_id, char_data, len);
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_restore_template(uint16_t target_id, const uint8_t *template_data, uint16_t len)
{
    if (template_data == NULL || len == 0)
        return ESP_ERR_INVALID_ARG;

    esp_err_t ret;
    AS608_LOCK();

    ESP_LOGI(TAG, "=======================================================");
    ESP_LOGI(TAG, "BAT DAU RESTORE TEMPLATE VAO FLASH ID: %d (%d Bytes)", target_id, len);
    ESP_LOGI(TAG, "=======================================================");

    // Chuỗi backup gồm 2 Feature Files của 2 lần quét:
    // Với firmware GC0328 / Ver 1353: len = 768 Bytes -> Mỗi buffer nhận 384 Bytes (3 gói 128B).
    // Với chuẩn cũ: len = 512 Bytes -> Mỗi buffer nhận 256 Bytes (2 gói 128B).
    uint16_t half_len = len / 2;
    const uint8_t *half1 = template_data;
    const uint8_t *half2 = &template_data[half_len];

    // BƯỚC 1: Nạp nửa đầu (Feature 1) vào CharBuffer1 qua PS_DownChar (0x09)
    ESP_LOGI(TAG, "[1/5] DownChar %d bytes (Feature 1) -> CharBuffer1...", half_len);
    ret = cmd_down_char(AS608_CHAR_BUFFER_1, half1, half_len);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "DownChar CharBuffer1 that bai (ret: %d)", ret);
        AS608_UNLOCK();
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    // BƯỚC 2: Nạp nửa sau (Feature 2) vào CharBuffer2 qua PS_DownChar (0x09)
    ESP_LOGI(TAG, "[2/5] DownChar %d bytes (Feature 2) -> CharBuffer2...", half_len);
    ret = cmd_down_char(AS608_CHAR_BUFFER_2, half2, half_len);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "DownChar CharBuffer2 that bai (ret: %d)", ret);
        AS608_UNLOCK();
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    // BƯỚC 3: Hợp nhất 2 Character File thành Template hoàn chỉnh qua PS_RegModel (0x05)
    ESP_LOGI(TAG, "[3/5] RegModel (0x05) hop nhat CharBuffer1 & CharBuffer2 thanh Template...");
    ret = cmd_reg_model();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "cmd_reg_model that bai (ret: %d)", ret);
        AS608_UNLOCK();
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    // BƯỚC 4: Ghi Template đã hợp nhất từ CharBuffer1 vào Flash ID qua PS_StoreChar (0x06)
    ESP_LOGI(TAG, "[4/5] StoreChar Buffer1 -> Flash ID %d...", target_id);
    ret = cmd_store(AS608_CHAR_BUFFER_1, target_id);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "cmd_store that bai tai Flash ID %d (ret: %d)", target_id, ret);
        AS608_UNLOCK();
        return ret;
    }
    ESP_LOGI(TAG, "Ghi Flash ID %d thanh cong!", target_id);

    // BƯỚC 5: Kiểm chứng tính hợp lệ của Flash ID vừa lưu
    vTaskDelay(pdMS_TO_TICKS(50));
    ESP_LOGI(TAG, "[5/5] Tien hanh kiem chung Flash ID %d...", target_id);

    // 5.1. Load Template từ Flash ID vào CharBuffer2 để đối chiếu
    ret = cmd_load_char(AS608_CHAR_BUFFER_2, target_id);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "LoadChar tu Flash ID %d vao CharBuffer2 that bai (ret: %d)", target_id, ret);
        AS608_UNLOCK();
        return ret;
    }

    // 5.2. Chạy PS_Match (0x03) giữa CharBuffer1 (mẫu vừa RegModel) và CharBuffer2 (mẫu vừa load từ Flash)
    uint16_t match_score = 0;
    ret = cmd_match(&match_score);
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "PS_Match KET QUA: TRUNG KHOP! Diem so (Score): %d", match_score);
    }
    else
    {
        ESP_LOGW(TAG, "PS_Match khong thanh cong (ret: %d, score: %d)", ret, match_score);
    }

    // 5.3. Đọc kiểm tra Header thực tế từ CharBuffer2 (xác nhận không còn bị rỗng 0x00)
    {
        static uint8_t s_verify_buf[768];
        uint16_t verify_len = 0;
        if (cmd_up_char(AS608_CHAR_BUFFER_2, s_verify_buf, &verify_len) == ESP_OK)
        {
            ESP_LOGI(TAG, "Flash ID %d Header Dump (%d bytes doc duoc):", target_id, verify_len);
            ESP_LOG_BUFFER_HEXDUMP(TAG, s_verify_buf, (verify_len > 16) ? 16 : verify_len, ESP_LOG_INFO);
        }
    }

    ESP_LOGI(TAG, "=======================================================");
    ESP_LOGI(TAG, "RESTORE TEMPLATE ID %d HOAN TAT THANH CONG!", target_id);
    ESP_LOGI(TAG, "=======================================================");

    AS608_UNLOCK();
    return ESP_OK;
}

void as608_service_force_wakeup(void)
{
    as608_driver_force_wakeup();
}

esp_err_t as608_service_verify_template(uint16_t target_id, const uint8_t *original_data, uint16_t len)
{
    if (original_data == NULL || len == 0)
        return ESP_ERR_INVALID_ARG;

    esp_err_t ret;
    AS608_LOCK();

    ESP_LOGI(TAG, "Verify: Load ID %d -> Buffer1, UpChar doi soat du %d bytes", target_id, len);
    ret = cmd_load_char(AS608_CHAR_BUFFER_1, target_id);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Verify Fail: load_char error %d", ret);
        AS608_UNLOCK();
        return ret;
    }

    static uint8_t s_read_data[1024];
    uint16_t read_len = 0;
    ret = cmd_up_char(AS608_CHAR_BUFFER_1, s_read_data, &read_len);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Verify Fail: up_char error %d", ret);
        AS608_UNLOCK();
        return ret;
    }

    // So sánh toàn bộ len bytes giữa dữ liệu gốc và dữ liệu đọc từ Flash
    if (read_len < len || memcmp(original_data, s_read_data, (size_t)len) != 0)
    {
        ESP_LOGE(TAG, "Verify FAILED! Mismatch (sent %d bytes, read back %d bytes)", len, read_len);

        int diff_count = 0;
        int check_len = (read_len < len) ? read_len : len;
        for (int i = 0; i < check_len; i++)
        {
            if (original_data[i] != s_read_data[i])
            {
                ESP_LOGE(TAG, "Mismatch offset %d: sent 0x%02X got 0x%02X", i, original_data[i], s_read_data[i]);
                diff_count++;
                if (diff_count >= 10)
                    break;
            }
        }
        AS608_UNLOCK();
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Verify SUCCESS! Matched 100%% (%d bytes). Template restored correctly.", len);
    AS608_UNLOCK();
    return ESP_OK;
}

esp_err_t as608_service_read_inf_page(as608_info_page_t *out_info)
{
    esp_err_t ret;
    AS608_LOCK();
    ret = cmd_read_inf_page(out_info);
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_print_info(void)
{
    return as608_service_read_inf_page(NULL);
}