#include "app_sensors.h"
#include <string.h>
#include "esp_log.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "driver/gpio.h"

#include "nfc_service.h"
#include "as608_service.h"
#include "app_ui.h"
#include "app.h"
#include "SDcard.h"

static const char *TAG = "SENSORS";

#define FP_ENROLL_TIMEOUT_MS 10000
#define CARD_ENROLL_TIMEOUT_MS 15000

#define ERR_FP_FULL 0xFFFF
#define ERR_FP_DUPLICATE 0xFFFE
#define ERR_FP_TIMEOUT 0xFFFD
#define ERR_FP_PROCESS_FAIL 0xFFFC

// ==========================================
// CÁC BIẾN NỘI BỘ
// ==========================================
// Thay thế EventGroup bằng 2 cờ đơn giản, nhẹ nhàng hơn
static volatile bool s_wait_card_enroll = false;
static volatile bool s_wait_finger_enroll = false;

static QueueHandle_t s_rfid_enroll_queue = NULL;
static QueueHandle_t s_fp_enroll_queue = NULL;
static QueueHandle_t s_main_attendance_queue = NULL;

// Buffer tĩnh lưu template vân tay theo MISRA C (tránh malloc trong runtime loop)
static uint8_t s_fp_char_files[1024];

static void task_rfid(void *arg)
{
    ESP_LOGI(TAG, "RFID Task Started (PN532 Optimized with Cooldown)");
    nfc_tag_info_t tag;

    // FIX BUG RAM: Đưa tất cả về chuẩn 21 bytes
    char uid_str[21] = {0};
    char last_uid_str[21] = {0};

    TickType_t last_activity_time = xTaskGetTickCount();
    TickType_t last_scan_time = 0;

    const TickType_t IDLE_TIMEOUT_TICKS = pdMS_TO_TICKS(30000);
    const TickType_t COOLDOWN_TICKS = pdMS_TO_TICKS(3000);

    bool is_sleeping = false;

    nfc_service_wake();

    while (1)
    {

        app_state_t state = app_get_state();

        if (state == SYS_STATE_LOW_BATTERY)
        {
            if (!is_sleeping)
            {
                nfc_service_sleep(); // Tắt nguồn / sleep card RFID
                is_sleeping = true;
            }
            vTaskDelay(pdMS_TO_TICKS(2000)); // Ngủ 2 giây rồi hỏi thăm lại
            continue;                        // Bỏ qua đoạn code quẹt thẻ phía dưới
        }

        if (is_sleeping)
        {
            nfc_service_wake();
            is_sleeping = false;
            last_activity_time = xTaskGetTickCount(); // Reset lại thời gian rảnh
        }

        esp_err_t ret = nfc_service_check_card(&tag, portMAX_DELAY);

        if (ret == ESP_OK)
        {
            uint64_t current_uptime_us = esp_timer_get_time();
            last_activity_time = xTaskGetTickCount();
            is_sleeping = false;

            char *ptr = uid_str;
            for (int i = 0; i < tag.uid_len; i++)
            {
                ptr += sprintf(ptr, "%02X", tag.uid[i]);
            }

            if (strcmp(uid_str, last_uid_str) == 0)
            {
                if ((xTaskGetTickCount() - last_scan_time) < COOLDOWN_TICKS)
                {
                    vTaskDelay(pdMS_TO_TICKS(100));
                    continue;
                }
            }

            strcpy(last_uid_str, uid_str);
            last_scan_time = xTaskGetTickCount();

            ESP_LOGI(TAG, "Card Detected: %s", uid_str);

            // ====================================================
            // HỎI STATE MACHINE TRƯỚC KHI HÀNH ĐỘNG
            // ====================================================
            app_state_t state = app_get_state();

            if (s_wait_card_enroll && state == SYS_STATE_ENROLLING)
            {
                // Ngắt loa hướng dẫn ngay khi nhận được thẻ
                app_ui_stop_audio();
                // Đang ở chế độ thêm thẻ mới
                xQueueOverwrite(s_rfid_enroll_queue, uid_str);
            }
            else if (state == SYS_STATE_IDLE || state == SYS_STATE_WEB_ADMIN)
            {
                // NGẮT LOA LẬP TỨC: Nếu loa đang phát câu của người trước, ngắt ngay không chờ đợi!
                app_ui_stop_audio();

                // Đang rảnh rỗi hoặc mở Web -> Cho phép điểm danh ngay lập tức
                attendance_event_t new_event;
                memset(&new_event, 0, sizeof(attendance_event_t));
                new_event.type = RFID;
                strncpy(new_event.card_uid, uid_str, sizeof(new_event.card_uid));
                new_event.scan_uptime_us = current_uptime_us;
                if (s_main_attendance_queue != NULL)
                {
                    xQueueSend(s_main_attendance_queue, &new_event, 0);
                }
            }
            else
            {
                // Đang mở Web hoặc Safe Mode -> Bỏ qua thẻ, không kêu tít tít
                ESP_LOGW(TAG, "He thong dang ban (State: %d), bo qua the RFID!", state);
            }

            vTaskDelay(pdMS_TO_TICKS(200));
        }
        else
        {
            if (ret == ESP_ERR_NOT_FOUND)
            {
                if ((xTaskGetTickCount() - last_scan_time) > COOLDOWN_TICKS)
                {
                    last_uid_str[0] = '\0';
                }
            }
            else
            {
                // Hardware error, delay to prevent WDT starvation
                vTaskDelay(pdMS_TO_TICKS(500));
            }

            if ((xTaskGetTickCount() - last_activity_time) > IDLE_TIMEOUT_TICKS)
            {
                nfc_service_sleep();
                is_sleeping = true;
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
        }
    }
}

static void task_finger(void *arg)
{
    ESP_LOGI(TAG, "Fingerprint Task Started (Optimized & Flat Logic)");
    as608_service_resume();

    bool is_sleeping = false;

    while (1)
    {
        app_state_t state = app_get_state();

        if (state == SYS_STATE_LOW_BATTERY)
        {
            if (!is_sleeping)
            {
                as608_service_sleep(); // Gửi mã 0x33 ép AS608 ngủ
                is_sleeping = true;
            }
            vTaskDelay(pdMS_TO_TICKS(2000)); // Nhường CPU 2 giây
            continue;                        // Bỏ qua quét vân tay
        }

        if (is_sleeping)
        {
            as608_service_wake();
            is_sleeping = false;
            as608_service_resume();
        }

        if (s_wait_finger_enroll && state == SYS_STATE_ENROLLING)
        {
            uint16_t target_id = 0;
            uint16_t result_msg = ERR_FP_PROCESS_FAIL;
            uint16_t cf_len = 0;

            if (as608_get_next_free_id(&target_id) != ESP_OK)
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, NULL, NULL, "Memory Full!");
                result_msg = ERR_FP_FULL;
                goto enroll_cleanup;
            }

            app_ui_send_event(UI_EVT_ENROLL_STEP_1, NULL, NULL, "Place finger (1/2)");
            // Chờ loa phát xong câu hướng dẫn 1 mới mở cảm biến cho quét
            app_ui_wait_for_audio_finish(3000);

            if (as608_service_scan(AS608_CHAR_BUFFER_1, 10000) != ESP_OK)
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, NULL, NULL, "Timeout!");
                result_msg = ERR_FP_TIMEOUT;
                goto enroll_cleanup;
            }

            as608_finger_data_t dup_check;
            if (as608_service_search(&dup_check, AS608_CHAR_BUFFER_1, 0) == ESP_OK)
            {
                ESP_LOGW(TAG, "Duplicate fingerprint found at ID: %d", dup_check.id);
                app_ui_send_event(UI_EVT_ENROLL_FAIL, NULL, NULL, "Finger Exists!");
                result_msg = ERR_FP_DUPLICATE;
                goto enroll_cleanup;
            }

            app_ui_send_event(UI_EVT_ENROLL_STEP_REMOVE, NULL, NULL, "Remove finger...");
            // Chờ loa phát xong câu nhắc nhấc tay
            app_ui_wait_for_audio_finish(3000);
            as608_service_resume();

            app_ui_send_event(UI_EVT_ENROLL_STEP_2, NULL, NULL, "Place again (2/2)");
            // Chờ loa phát xong câu hướng dẫn 2 mới mở cảm biến cho quét lại
            app_ui_wait_for_audio_finish(3000);

            if (as608_service_scan(AS608_CHAR_BUFFER_2, 10000) != ESP_OK)
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, NULL, NULL, "Timeout!");
                result_msg = ERR_FP_TIMEOUT;
                goto enroll_cleanup;
            }

            app_ui_send_event(UI_EVT_ENROLL_PROCESSING, NULL, NULL, "Processing...");
            if (as608_service_enroll(&target_id) == ESP_OK)
            {
                // EXTRACT MERGED TEMPLATE (From Buffer 1)
                if (as608_service_get_char_buffer(AS608_CHAR_BUFFER_1, s_fp_char_files, &cf_len) != ESP_OK || cf_len == 0)
                {
                    ESP_LOGE(TAG, "Extract Merged Template Fail!");
                }
                else
                {
                    // Lưu template xuống SD card có Mutex bảo vệ
                    char fp_path[64];
                    snprintf(fp_path, sizeof(fp_path), "/sdcard/sheets/fp/%d.bin", target_id);
                    SDCard_Lock();
                    FILE *f = fopen(fp_path, "wb");
                    if (f) {
                        fwrite(s_fp_char_files, 1, cf_len, f);
                        fclose(f);
                        ESP_LOGI(TAG, "Saved merged template to %s (size: %u)", fp_path, cf_len);
                    } else {
                        ESP_LOGE(TAG, "Fail to save %s", fp_path);
                    }
                    SDcard_Unlock();
                }

                // Không gửi UI_EVT_ENROLL_SUCCESS ở đây vì app.c sẽ gửi sau khi Sheet_Update hoàn tất
                result_msg = target_id;
                ESP_LOGI(TAG, "Enroll success, ID: %d", target_id);
            }
            else
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, NULL, NULL, "Enroll Failed!");
                result_msg = ERR_FP_PROCESS_FAIL;
            }

        enroll_cleanup:
            xQueueOverwrite(s_fp_enroll_queue, &result_msg);
            as608_service_resume();
            vTaskDelay(pdMS_TO_TICKS(1000));
        }

        else if (state == SYS_STATE_IDLE || state == SYS_STATE_WEB_ADMIN)
        {
            // BỎ HOÀN TOÀN cờ chặn app_ui_is_audio_playing() để cảm biến vân tay luôn sẵn sàng quét tức thì!

            static uint16_t s_last_finger_id = 0xFFFF;
            static TickType_t s_last_finger_time = 0;
            const TickType_t FINGER_COOLDOWN_TICKS = pdMS_TO_TICKS(3000);

            // Tự động reset bộ đệm Cooldown sau 3 giây
            if (s_last_finger_id != 0xFFFF && (xTaskGetTickCount() - s_last_finger_time) > FINGER_COOLDOWN_TICKS)
            {
                s_last_finger_id = 0xFFFF;
            }

            if (as608_service_scan(AS608_CHAR_BUFFER_1, 500) == ESP_OK)
            {
                // NGẮT LOA LẬP TỨC: Có ngón tay chạm cảm biến -> Ngắt câu thoại cũ ngay tích tắc!
                app_ui_stop_audio();

                attendance_event_t evt;
                memset(&evt, 0, sizeof(attendance_event_t));
                evt.type = FINGER;
                evt.scan_uptime_us = esp_timer_get_time();

                as608_finger_data_t result;
                if (as608_service_search(&result, AS608_CHAR_BUFFER_1, 0) == ESP_OK)
                {
                    // Chống quẹt kép (Double Trigger) cho cùng một ngón tay trong 3 giây
                    if (result.id == s_last_finger_id && (xTaskGetTickCount() - s_last_finger_time) < FINGER_COOLDOWN_TICKS)
                    {
                        ESP_LOGW(TAG, "Finger ID %d dang trong thoi gian Cooldown (3s), bo qua!", result.id);
                        as608_service_resume();
                        vTaskDelay(pdMS_TO_TICKS(300));
                        continue;
                    }

                    s_last_finger_id = result.id;
                    s_last_finger_time = xTaskGetTickCount();
                    evt.finger_id = result.id;
                }
                else
                {
                    // Lọc nhiễu ngón tay đang nhấc ra dở (Jitter filter):
                    // Nếu vừa mới nhận diện thành công trong vòng 1.5s mà ngay sau đó quét ra không thấy (0xFFFF),
                    // thì bỏ qua không gửi sự kiện FAIL để không phát âm thanh thất bại đè lên thành công!
                    if ((xTaskGetTickCount() - s_last_finger_time) < pdMS_TO_TICKS(1500))
                    {
                        ESP_LOGW(TAG, "Bo qua fail do ngon tay dang nhac ra do (Jitter)");
                        as608_service_resume();
                        vTaskDelay(pdMS_TO_TICKS(200));
                        continue;
                    }

                    evt.finger_id = 0xFFFF;
                }

                if (s_main_attendance_queue != NULL)
                {
                    xQueueSend(s_main_attendance_queue, &evt, 0);
                }

                as608_service_resume();
                // Giảm delay sau khi quét thành công để hệ thống phản hồi cực nhanh
                vTaskDelay(pdMS_TO_TICKS(200));
            }
            else
            {
                as608_service_resume();
                vTaskDelay(pdMS_TO_TICKS(50));
            }
        }
        else
        {
            // Ngủ đông 0.5s để tiết kiệm CPU, không quét vân tay
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
    }
}

esp_err_t app_sensors_wait_for_card(char *out_uid, size_t max_len)
{
    ESP_LOGI(TAG, "Waiting for Card (Timeout %dms)...", CARD_ENROLL_TIMEOUT_MS);
    xQueueReset(s_rfid_enroll_queue);

    s_wait_card_enroll = true;
    app_ui_send_event(UI_EVT_ENROLL_CARD, NULL, NULL, "Tap your card");
    char rx_uid[21] = {0};
    esp_err_t ret = ESP_ERR_TIMEOUT;

    if (xQueueReceive(s_rfid_enroll_queue, rx_uid, pdMS_TO_TICKS(CARD_ENROLL_TIMEOUT_MS)) == pdTRUE)
    {
        if (strcmp(rx_uid, "ERROR") == 0)
        {
            ret = ESP_FAIL;
        }
        else
        {
            strlcpy(out_uid, rx_uid, max_len);
            ret = ESP_OK;
        }
    }

    s_wait_card_enroll = false;
    return ret;
}

esp_err_t app_sensors_wait_for_finger(uint16_t *out_id)
{
    xQueueReset(s_fp_enroll_queue);

    s_wait_finger_enroll = true;

    uint16_t received_id = 0xFFFF;
    esp_err_t ret = ESP_ERR_TIMEOUT;

    if (xQueueReceive(s_fp_enroll_queue, &received_id, pdMS_TO_TICKS(FP_ENROLL_TIMEOUT_MS)) == pdTRUE)
    {
        if (received_id < 0xFF00)
        {
            *out_id = received_id;
            ret = ESP_OK;
        }
        else
        {
            ESP_LOGW(TAG, "Enroll Failed with error code: 0x%04X", received_id);
            ret = ESP_FAIL;
        }
    }

    s_wait_finger_enroll = false;
    return ret;
}

void app_sensors_rollback_finger(uint16_t fid)
{
    as608_service_delete_id(fid, 1);
    ESP_LOGI(TAG, "Rollback: ID %d removed.", fid);
}

void app_sensors_init(QueueHandle_t main_attendance_queue)
{
    ESP_LOGI(TAG, "Initializing Hardware Sensors...");

    s_main_attendance_queue = main_attendance_queue;

    as608_config_t fp_config = {
        .uart_port = UART_NUM_2,
        .tx_pin = AS608_TX_GPIO_NUM,
        .rx_pin = AS608_RX_GPIO_NUM,
        .irq_pin = AS608_IRQ_GPIO_NUM,
        .baud_rate = AS608_BAUDRATE};
    if (as608_service_init(&fp_config) != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khoi tao cam bien van tay AS608!");
    }

    // if (as608_service_delete_all() != ESP_OK)
    // {
    //     ESP_LOGE(TAG, "KO xoa d9c van tay");
    // }

    nfc_driver_config_t nfc_config = {
        .sda_io_num = PN532_SDA_GPIO_NUM,
        .scl_io_num = PN532_SCL_GPIO_NUM,
        .rst_io_num = PN532_RST_GPIO_NUM,
        .irq_io_num = PN532_IRQ_GPIO_NUM,
        .i2c_port_num = I2C_NUM_0};
    if (nfc_service_init(&nfc_config) != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khoi tao doc the NFC!");
    }

    s_rfid_enroll_queue = xQueueCreate(1, 21 * sizeof(char));
    s_fp_enroll_queue = xQueueCreate(1, sizeof(uint16_t));

    xTaskCreatePinnedToCore(task_rfid, "app_rfid", 4096, NULL, 15, NULL, 1);
    xTaskCreatePinnedToCore(task_finger, "app_finger", 4096, NULL, 13, NULL, 1);

    ESP_LOGI(TAG, "Sensors initialized and running!");
}