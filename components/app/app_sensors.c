#include "app_sensors.h"
#include <string.h>
#include "esp_log.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_timer.h"

// Include driver phần cứng của bạn
#include "nfc_service.h"
#include "as608_service.h"
#include "app_ui.h" // Để gọi hàm đổi màn hình trong lúc quét vân tay 2 lần

static const char *TAG = "SENSORS";

#define FP_ENROLL_TIMEOUT_MS 10000
#define CARD_ENROLL_TIMEOUT_MS 15000

// Cờ sự kiện nội bộ
#define BIT_ENROLL_FINGER_MODE (1 << 0)
#define BIT_ENROLL_CARD_MODE (1 << 1)

#define ERR_FP_FULL 0xFFFF
#define ERR_FP_DUPLICATE 0xFFFE
#define ERR_FP_TIMEOUT 0xFFFD
#define ERR_FP_PROCESS_FAIL 0xFFFC

// ==========================================
// CÁC BIẾN NỘI BỘ (Chỉ sống trong file này)
// ==========================================
static EventGroupHandle_t s_evt_group = NULL;
static QueueHandle_t s_rfid_enroll_queue = NULL;
static QueueHandle_t s_fp_enroll_queue = NULL;
static QueueHandle_t s_main_attendance_queue = NULL;

// ==========================================
// CÁC TASK XỬ LÝ (Copy từ app.c sang và tinh chỉnh)
// ==========================================

static void task_rfid(void *arg)
{
    ESP_LOGI(TAG, "RFID Task Started (PN532 Optimized with Cooldown)");
    nfc_tag_info_t tag;
    char uid_str[21];
    char last_uid_str[21] = {0};

    TickType_t last_activity_time = xTaskGetTickCount();
    TickType_t last_scan_time = 0; // THÊM: Biến đếm thời gian Cooldown

    const TickType_t IDLE_TIMEOUT_TICKS = pdMS_TO_TICKS(30000);
    const TickType_t COOLDOWN_TICKS = pdMS_TO_TICKS(3000); // ⏳ 3 giây chờ cho cùng 1 thẻ

    bool is_sleeping = false;

    nfc_service_wake();

    while (1)
    {
        if (is_sleeping)
            nfc_service_wake();

        esp_err_t ret = nfc_service_check_card(&tag, 1000);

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

            // BƯỚC 1: KIỂM TRA COOLDOWN NẾU QUẸT LẠI THẺ CŨ
            if (strcmp(uid_str, last_uid_str) == 0)
            {
                // Nếu chưa qua 3 giây -> Do tay rung hoặc quẹt nhồi -> Bỏ qua
                if ((xTaskGetTickCount() - last_scan_time) < COOLDOWN_TICKS)
                {
                    vTaskDelay(pdMS_TO_TICKS(100));
                    continue;
                }
            }

            // BƯỚC 2: CẬP NHẬT TRÍ NHỚ BẰNG THẺ MỚI (hoặc thẻ cũ nhưng đã qua 3s)
            strcpy(last_uid_str, uid_str);
            last_scan_time = xTaskGetTickCount();

            ESP_LOGI(TAG, "Card Detected: %s", uid_str);

            EventBits_t bits = xEventGroupGetBits(s_evt_group);

            if (bits & BIT_ENROLL_CARD_MODE)
            {
                xQueueOverwrite(s_rfid_enroll_queue, uid_str);
            }
            else
            {
                attendance_event_t new_event;
                memset(&new_event, 0, sizeof(attendance_event_t)); // Luôn clear struct cho an toàn
                new_event.type = RFID;
                strncpy(new_event.card_uid, uid_str, sizeof(new_event.card_uid));
                new_event.scan_uptime_us = current_uptime_us;
                if (s_main_attendance_queue != NULL)
                {
                    xQueueSend(s_main_attendance_queue, &new_event, 0);
                }
            }

            // BƯỚC 3: Đợi 1 giây để nhường Bus SPI cho thẻ SD/Màn hình xử lý Log
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        else
        {
            if (ret == ESP_ERR_NOT_FOUND)
            {
                // BƯỚC 4: CHỈ QUÊN THẺ CŨ KHI ĐÃ QUA 3 GIÂY
                // Tránh tình trạng rút thẻ ra cắm vào nhanh bị tính là 2 lần điểm danh
                if ((xTaskGetTickCount() - last_scan_time) > COOLDOWN_TICKS)
                {
                    last_uid_str[0] = '\0';
                }
            }

            if ((xTaskGetTickCount() - last_activity_time) > IDLE_TIMEOUT_TICKS)
            {
                nfc_service_sleep();
                is_sleeping = true;
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
            else
            {
                vTaskDelay(pdMS_TO_TICKS(50));
            }
        }
    }
}

static void task_finger(void *arg)
{
    ESP_LOGI(TAG, "Fingerprint Task Started (Optimized & Flat Logic)");
    as608_service_resume();

    while (1)
    {
        EventBits_t bits = xEventGroupGetBits(s_evt_group);

        // ----------------------------------------------------
        // CHẾ ĐỘ 1: ĐĂNG KÝ VÂN TAY MỚI (ENROLL MODE)
        // ----------------------------------------------------
        if (bits & BIT_ENROLL_FINGER_MODE)
        {
            uint16_t target_id = 0;
            uint16_t result_msg = ERR_FP_PROCESS_FAIL;

            // BƯỚC 1: Kiểm tra bộ nhớ
            if (as608_get_next_free_id(&target_id) != ESP_OK)
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, NULL, NULL, "Memory Full!");
                result_msg = ERR_FP_FULL;
                goto enroll_cleanup; // Bị lỗi -> Nhảy thẳng xuống cuối để dọn dẹp
            }

            // BƯỚC 2: Quét tay lần 1
            app_ui_send_event(UI_EVT_ENROLL_STEP_1, NULL, NULL, "Place finger (1/2)");
            if (as608_service_scan(AS608_CHAR_BUFFER_1, 10000) != ESP_OK)
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, NULL, NULL, "Timeout!");
                result_msg = ERR_FP_TIMEOUT;
                goto enroll_cleanup;
            }

            // BƯỚC 3: KIỂM TRA TRÙNG LẶP (BẢO MẬT)
            as608_finger_data_t dup_check;
            if (as608_service_search(&dup_check, AS608_CHAR_BUFFER_1, 0) == ESP_OK)
            {
                ESP_LOGW(TAG, "Duplicate fingerprint found at ID: %d", dup_check.id);
                app_ui_send_event(UI_EVT_ENROLL_FAIL, NULL, NULL, "Finger Exists!");
                result_msg = ERR_FP_DUPLICATE;
                goto enroll_cleanup;
            }

            // BƯỚC 4: Đợi người dùng nhấc tay ra (Bắt buộc cho module quang học)
            app_ui_send_event(UI_EVT_ENROLL_STEP_REMOVE, NULL, NULL, "Remove finger...");
            as608_service_resume();          // Đặt lại cờ cảm biến
            vTaskDelay(pdMS_TO_TICKS(1500)); // Delay chuẩn 1.5s để kịp phản ứng

            // BƯỚC 5: Quét tay lần 2
            app_ui_send_event(UI_EVT_ENROLL_STEP_2, NULL, NULL, "Place again (2/2)");
            if (as608_service_scan(AS608_CHAR_BUFFER_2, 10000) != ESP_OK)
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, NULL, NULL, "Timeout!");
                result_msg = ERR_FP_TIMEOUT;
                goto enroll_cleanup;
            }

            // BƯỚC 6: Tạo mẫu và Lưu
            app_ui_send_event(UI_EVT_ENROLL_SUCCESS, NULL, NULL, "Processing...");
            if (as608_service_enroll(&target_id) == ESP_OK)
            {
                result_msg = target_id; // THÀNH CÔNG!
                ESP_LOGI(TAG, "Enroll success, ID: %d", target_id);
            }
            else
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, NULL, NULL, "Enroll Failed!");
                result_msg = ERR_FP_PROCESS_FAIL;
            }

        // --- NHÃN CLEANUP: Mọi con đường đều dẫn về đây ---
        enroll_cleanup:
            // Trả kết quả (ID mới hoặc Mã lỗi) về cho hàm gọi
            xQueueOverwrite(s_fp_enroll_queue, &result_msg);

            as608_service_resume();
            vTaskDelay(pdMS_TO_TICKS(1000));
        }

        // ----------------------------------------------------
        // CHẾ ĐỘ 2: ĐIỂM DANH HÀNG NGÀY (NORMAL MODE)
        // ----------------------------------------------------
        else
        {
            // Chỉ quét cực nhanh (200ms) để không giữ CPU
            if (as608_service_scan(AS608_CHAR_BUFFER_1, 200) == ESP_OK)
            {
                attendance_event_t evt;
                memset(&evt, 0, sizeof(attendance_event_t));
                evt.type = FINGER;
                evt.scan_uptime_us = esp_timer_get_time(); // Chốt mốc thời gian vật lý

                as608_finger_data_t result;
                if (as608_service_search(&result, AS608_CHAR_BUFFER_1, 0) == ESP_OK)
                {
                    // Có trong CSDL của AS608
                    evt.finger_id = result.id;
                }
                else
                {
                    // Quẹt vân tay lạ, không có trong máy
                    evt.finger_id = 0xFFFF;
                }

                // Gửi event lên cho Não bộ xử lý (Core 1)
                if (s_main_attendance_queue != NULL)
                {
                    xQueueSend(s_main_attendance_queue, &evt, 0);
                }

                as608_service_resume();
                vTaskDelay(pdMS_TO_TICKS(1000)); // Nghỉ 1s chống điểm danh nhồi (Spamming)
            }
            else
            {
                as608_service_resume();
            }
        }

        // Nhường CPU cho các task khác (Tốc độ quét 20Hz)
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

esp_err_t app_sensors_wait_for_card(char *out_uid, size_t max_len)
{
    ESP_LOGI(TAG, "Waiting for Card (Timeout %dms)...", CARD_ENROLL_TIMEOUT_MS);
    xQueueReset(s_rfid_enroll_queue);

    // Bật cờ để task_rfid biết đang ở mode Enroll
    xEventGroupSetBits(s_evt_group, BIT_ENROLL_CARD_MODE);

    char rx_uid[32] = {0};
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

    // Xong việc thì tắt cờ đi, trả task_rfid về điểm danh bình thường
    xEventGroupClearBits(s_evt_group, BIT_ENROLL_CARD_MODE);
    return ret;
}

esp_err_t app_sensors_wait_for_finger(uint16_t *out_id)
{
    xQueueReset(s_fp_enroll_queue);
    xEventGroupSetBits(s_evt_group, BIT_ENROLL_FINGER_MODE);

    uint16_t received_id = 0xFFFF;
    esp_err_t ret = ESP_ERR_TIMEOUT;

    if (xQueueReceive(s_fp_enroll_queue, &received_id, pdMS_TO_TICKS(FP_ENROLL_TIMEOUT_MS)) == pdTRUE)
    {
        if (received_id != 0xFFFF)
        {
            *out_id = received_id;
            ret = ESP_OK;
        }
        else
        {
            ret = ESP_FAIL;
        }
    }

    xEventGroupClearBits(s_evt_group, BIT_ENROLL_FINGER_MODE);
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

    // Lưu lại cái hộp thư của sếp app.c đưa cho
    s_main_attendance_queue = main_attendance_queue;

    // ==========================================
    // 1. CẤU HÌNH VÀ KHỞI TẠO VÂN TAY (AS608)
    // ==========================================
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

    // ==========================================
    // 2. CẤU HÌNH VÀ KHỞI TẠO ĐẦU ĐỌC THẺ (NFC/PN532/RC522)
    // ==========================================
    // LƯU Ý: Ở code cũ bạn nối chân I2C cứng (7, 15).
    // Tôi đã đồng bộ lại bằng Macro trong app_defs.h của bạn cho chuẩn.
    // Nếu board thực tế của bạn dùng chân 15 cho SCL, hãy sửa lại trong app_defs.h!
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

    // ==========================================
    // 3. KHỞI TẠO CÁC QUEUE VÀ TASK
    // ==========================================
    s_evt_group = xEventGroupCreate();
    s_rfid_enroll_queue = xQueueCreate(1, 32 * sizeof(char));
    s_fp_enroll_queue = xQueueCreate(1, sizeof(uint16_t));

    // Bật 2 task chạy nền chuyên đi hóng thẻ và vân tay
    xTaskCreatePinnedToCore(task_rfid, "app_rfid", 4096, NULL, 15, NULL, 1);
    xTaskCreatePinnedToCore(task_finger, "app_finger", 4096, NULL, 5, NULL, 1);

    ESP_LOGI(TAG, "Sensors initialized and running!");
}