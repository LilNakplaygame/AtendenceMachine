/**
 * @file as608_service.c
 * @brief Implementation of AS608 Service Workflows (Optimized & Logged)
 */

#include "as608_service.h"
#include "esp_log.h"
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
    ESP_LOGI(TAG, "Load template ID %d from Flash to Buffer 1...", finger_id);
    ret = cmd_load_char(AS608_CHAR_BUFFER_1, finger_id);
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Upload template ID %d from Buffer 1 to UART...", finger_id);
        ret = cmd_up_char(AS608_CHAR_BUFFER_1, template_data, len);
    }
    else
    {
        ESP_LOGE(TAG, "cmd_load_char ID %d fail: %d", finger_id, ret);
    }
    AS608_UNLOCK();
    return ret;
}

esp_err_t as608_service_store_template(uint8_t buffer_id, const uint8_t *template_data, uint16_t len, uint16_t *out_saved_id)
{
    if (template_data == NULL || len == 0 || out_saved_id == NULL)
        return ESP_ERR_INVALID_ARG;

    esp_err_t ret;
    AS608_LOCK();

    // 1. Tìm trước ID trống trong thư viện Flash
    uint16_t new_id = 0;
    ret = as608_get_next_free_id(&new_id);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "as608_get_next_free_id fail (bo nho day hoac loi): %d", ret);
        AS608_UNLOCK();
        return ret;
    }

    if (len == 768)
    {
        // Nửa 1 (384 bytes đầu): Nạp vào CharBuffer1
        ESP_LOGI(TAG, "Restore 768B: Nap 384B dau vao CharBuffer1...");
        ret = cmd_down_char(AS608_CHAR_BUFFER_1, template_data, 384);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "cmd_down_char CharBuffer1 fail: %d", ret);
            AS608_UNLOCK();
            return ret;
        }

        vTaskDelay(pdMS_TO_TICKS(50));

        // Nửa 2 (384 bytes sau): Nạp vào CharBuffer2
        ESP_LOGI(TAG, "Restore 768B: Nap 384B sau vao CharBuffer2...");
        ret = cmd_down_char(AS608_CHAR_BUFFER_2, template_data + 384, 384);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "cmd_down_char CharBuffer2 fail: %d", ret);
            AS608_UNLOCK();
            return ret;
        }

        vTaskDelay(pdMS_TO_TICKS(50));
        
        // QUAN TRỌNG: KHÔNG ĐƯỢC GỌI RegModel!
        // Template tải xuống đã được hợp nhất từ trước.
        // Chỉ cần gọi Store(Buffer1), cảm biến sẽ tự động gộp Buffer1 và Buffer2 lưu vào Flash.
        buffer_id = AS608_CHAR_BUFFER_1;
    }
    else if (len == 512)
    {
        ESP_LOGI(TAG, "Restore 512B: Nap 256B vao CharBuffer1...");
        ret = cmd_down_char(AS608_CHAR_BUFFER_1, template_data, 256);
        if (ret == ESP_OK)
        {
            vTaskDelay(pdMS_TO_TICKS(50));
            ESP_LOGI(TAG, "Restore 512B: Nap 256B vao CharBuffer2...");
            ret = cmd_down_char(AS608_CHAR_BUFFER_2, template_data + 256, 256);
        }
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "cmd_down_char 512B fail: %d", ret);
            AS608_UNLOCK();
            return ret;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
        buffer_id = AS608_CHAR_BUFFER_1;
    }
    else
    {
        ESP_LOGI(TAG, "Đang nạp %d bytes vân tay vào Buffer %d...", len, buffer_id);
        ret = cmd_down_char(buffer_id, template_data, len);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "cmd_down_char fail: %d", ret);
            AS608_UNLOCK();
            return ret;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    // Nghỉ đủ lâu để AS608 chốt dữ liệu vào RAM
    vTaskDelay(pdMS_TO_TICKS(100));
    // 3. Ngay lập tức ghi Buffer vào Page Flash đã tìm
    ret = cmd_store(buffer_id, new_id);
    if (ret == ESP_OK)
    {
        *out_saved_id = new_id;
        ESP_LOGI(TAG, "Stored template successfully at ID: %d (%d bytes)", new_id, len);
    }
    else
    {
        ESP_LOGE(TAG, "cmd_store fail at ID: %d (ret: %d)", new_id, ret);
    }

    AS608_UNLOCK();
    return ret;
}

void as608_service_force_wakeup(void)
{
    as608_driver_force_wakeup();
}