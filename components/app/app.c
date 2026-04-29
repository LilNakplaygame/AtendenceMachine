#include "app.h"
#include <string.h>
#include <strings.h>
#include <time.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "cJSON.h"
#include "esp_pm.h"

#include "app_defs.h"
#include "nfc_service.h"
#include "as608_service.h"
#include "app_button.h"
#include "wifi_manager.h"
#include "app_mdns.h"
#include "http_client_.h"
#include "littlefs_loggers.h"
#include "sync_service.h"
#include "web_portal.h"
#include "time_sync.h"
#include "nvs_flash.h"
#include "Sheet.h"
#include "bsp_data_spi_bus.h"
#include "audio.h"
#include "TFT.h"
#include "web_debug.h"
#include <stdio.h>

static const char *TAG = "APP";
#define TASK_STACK_SIZE 4096
#define FP_ENROLL_TIMEOUT_MS 10000
#define CARD_ENROLL_TIMEOUT_MS 15000
#define BIT_ENROLL_FINGER_MODE (1 << 0)
#define BIT_ENROLL_CARD_MODE (1 << 1)
#define MAX_CSV_SIZE (5 * 1024 * 1024)

#define DISPLAY_TIMEOUT_MS 5000

bool interrupt = false;

char async_user_id[16] = {0};
char async_enroll_type[16] = {0};

typedef enum
{
    STATE_IDLE,
    STATE_PROCESSING,
    STATE_SUCCESS,
    STATE_DENIED,
    STATE_SYSTEM_ERROR
} attendance_state_t;

typedef struct
{
    IMAGE status;
    int gif_id;
    char message[32];
    char user_id[16];
    char user_name[32];
    char msg[32];
} tft_cmd_t;

typedef struct
{
    char audio_path[64];
} speaker_cmd_t;

EventGroupHandle_t s_evt_group;
QueueHandle_t s_rfid_enroll_queue = NULL;
QueueHandle_t s_fp_enroll_queue = NULL;
QueueHandle_t q_attendance = NULL;
QueueHandle_t q_logging = NULL;

static esp_err_t wait_for_card_scan(char *out_uid, size_t max_len);
static esp_err_t wait_for_finger_scan(uint16_t *out_id);
static void _rollback(uint16_t fid);

static void open_web_task(void *pvParameters);
static void task_rfid(void *arg);
static void task_finger(void *arg);
static void task_attendance(void *arg);
static void cb_btn_long(void);

TaskHandle_t TFT_task_handle = NULL;
TaskHandle_t audio_task_handle = NULL;
TaskHandle_t send_task_handle = NULL;

QueueHandle_t QueuetoTFT;
QueueHandle_t QueuetoSpeaker;

extern int current_enroll_status;
extern char async_message[64];

void app_update_screen(int status, const char *user_name, const char *user_id, const char *msg);

bool has_new_request()
{
    return (uxQueueMessagesWaiting(QueuetoTFT) > 0);
}

void init()
{
    data_spi_bus_init();

    TFT_Init();
    W25Q_init();
    SDcard_Init();
    Speaker_Init();
    // Sheet_ClearAll();
}

// void TFT_task(void *pvParameters)
// {
//     display_t *recv_display;
//     char *audio_path = NULL;
//     while (1)
//     {
//         xQueueReceive(QueuetoTFT, (void *)&recv_display, portMAX_DELAY);
//         ESP_LOGW(TAG, "START TFT");
//         interrupt = false;
//         TFT_Unsleep();
//         if (recv_display->image_name == SCREENOFF)
//         {
//             TFT_ShutDown();
//             continue;
//         }
//         if (recv_display->image_name == SHOWINFO)
//         {
//             TFT_ShowStudentInfor(&(recv_display->student), recv_display->content);
//             free(recv_display);
//             vTaskDelay(pdMS_TO_TICKS(5000));
//             TFT_ShutDown();
//             continue;
//         }
//         TFT_ShowImageFromSD(recv_display->image_name);
//         audio_path = image_path_array[recv_display->image_name].audio_path;
//         // xQueueSend(QueuetoSpeaker, &audio_path, 0);

//         TickType_t start_tick = xTaskGetTickCount();
//         while (xTaskGetTickCount() - start_tick < pdMS_TO_TICKS(2000))
//         {
//             if (has_new_request())
//             {
//                 interrupt = true;
//                 break;
//             }
//             vTaskDelay(pdMS_TO_TICKS(50));
//         }
//         if (interrupt)
//             continue;

//         if (recv_display->gif_name != -1)
//         {
//             audio_path = GIF_infor_array[recv_display->gif_name].audio_path;
//             // xQueueSend(QueuetoSpeaker, &audio_path, 0);
//             for (int i = 0; i < 4; i++)
//             {
//                 if (interrupt)
//                     break;
//                 TFT_ShowGIFfromEEPROM(recv_display->gif_name);
//             }
//         }
//         TFT_ShutDown();
//         free(recv_display);
//         vTaskDelay(pdMS_TO_TICKS(100));
//     }
// }

#define DISPLAY_TIMEOUT_MS 5000 // Thời gian sáng màn hình sau khi quẹt (5 giây)

void TFT_task(void *pvParameters)
{
    tft_cmd_t current_cmd;
    bool is_screen_on = false;

    while (1)
    {
        // Khi màn hình tắt: Đợi vô hạn (portMAX_DELAY)
        // Khi màn hình bật: Đợi 5000ms. Hết 5s không ai quẹt thì tắt màn.
        TickType_t wait_time = is_screen_on ? pdMS_TO_TICKS(DISPLAY_TIMEOUT_MS) : portMAX_DELAY;

        // Chờ nhận lệnh từ Queue
        if (xQueueReceive(QueuetoTFT, &current_cmd, wait_time) == pdPASS)
        {
            // --- CÓ SỰ KIỆN QUẸT THẺ / VÂN TAY MỚI ---
            ESP_LOGI(TAG, "Nhan lenh TFT moi: User=%s, Status=%d", current_cmd.user_name, current_cmd.status);

            // Bật màn hình nếu đang tắt
            if (!is_screen_on && current_cmd.status != SCREENOFF)
            {
                TFT_Unsleep();
                is_screen_on = true;
            }

            // Xử lý theo trạng thái
            if (current_cmd.status == SCREENOFF)
            {
                TFT_ShutDown();
                is_screen_on = false;
                continue;
            }

            if (current_cmd.status == SHOWINFO)
            {
                // 1. Hiển thị thông tin user
                TFT_ShowUserInfo(current_cmd.user_id, current_cmd.user_name, current_cmd.message);

                // 2. <--- CẬP NHẬT ĐỒNG HỒ TẠI ĐÂY --->
                // Ngay sau khi vẽ xong nền và tên nhân viên, ta vẽ thêm cái đồng hồ ở góc phải.
                TFT_UpdateClockDisplay();

                // Kích hoạt âm thanh...
            }
            else
            {
                // Xử lý hiển thị ảnh tĩnh (Thành công / Thất bại)
                TFT_ShowImageFromSD(current_cmd.status);

                // LƯU Ý: Nếu ảnh hiển thị của bạn có chỗ trống ở góc trên bên phải,
                // bạn có thể gọi thêm TFT_UpdateClockDisplay() ở đây để ảnh nào cũng có đồng hồ.

                // Xử lý GIF...
                if (current_cmd.gif_id != -1)
                {
                    if (xQueueReceive(QueuetoTFT, &current_cmd, pdMS_TO_TICKS(2000)) == pdPASS)
                    {
                        xQueueSendToFront(QueuetoTFT, &current_cmd, 0);
                        continue;
                    }

                    for (int i = 0; i < 4; i++)
                    {
                        if (uxQueueMessagesWaiting(QueuetoTFT) > 0)
                        {
                            ESP_LOGW(TAG, "Ngat GIF do co request moi");
                            break;
                        }
                        TFT_ShowGIFfromEEPROM(current_cmd.gif_id);
                    }
                }
            }
        }
        else
        {
            // --- XẢY RA TIMEOUT (Hết 5s không có ai quẹt tiếp) ---
            if (is_screen_on)
            {
                ESP_LOGI(TAG, "Het gio (Timeout), chuyen ve che do ngu");
                TFT_ShutDown();
                is_screen_on = false;
            }
        }
    }
}

void audio_task(void *pvParameters)
{
    char *audio_path;
    while (1)
    {
        if (xQueueReceive(QueuetoSpeaker, &audio_path, portMAX_DELAY))
        {
            ESP_LOGE(TAG, "audio_start");
            Speaker_Speak(audio_path);
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void task_manager()
{
    init();
    TFT_FillScreen(TFT_RED);
    SDcard_list("/sdcard");
    vTaskDelay(pdMS_TO_TICKS(2000));
    QueuetoSpeaker = xQueueCreate(3, sizeof(char *));
    QueuetoTFT = xQueueCreate(3, sizeof(tft_cmd_t *));
    xTaskCreate(TFT_task, "TFT_task", 4096, NULL, 20, &TFT_task_handle);
    xTaskCreate(audio_task, "audio_task", 4096, NULL, 20, &audio_task_handle);
}

esp_err_t app_init(void)
{
    ESP_LOGI(TAG, "Starting Application...");

#if CONFIG_PM_ENABLE
    esp_pm_config_t pm_config = {
        .max_freq_mhz = 240,
        .min_freq_mhz = 80,
        .light_sleep_enable = true};
    ESP_ERROR_CHECK(esp_pm_configure(&pm_config));
    ESP_LOGI(TAG, "Auto Light Sleep ENABLED!");
#endif

    esp_err_t ret = nvs_flash_init();

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    uint8_t debug_mode = 0;

    nvs_handle_t my_handle;
    esp_err_t err = nvs_open("storage", NVS_READONLY, &my_handle);
    if (err == ESP_OK)
    {
        esp_err_t get_err = nvs_get_u8(my_handle, "web_mode", &debug_mode);
        if (get_err == ESP_ERR_NVS_NOT_FOUND)
        {
            ESP_LOGW("SYS", "Chưa có data NVS, áp dụng mặc định web_mode = 0");
        }
        nvs_close(my_handle);
    }

    if (debug_mode == 1)
    {
        xTaskCreate(open_web_task, "open_web_task", 8192, NULL, 5, NULL);
    }

    app_button_config_t button_config = {
        .gpio_num = BUTTON_GPIO_NUM,
        .active_level = BUTTON_ACTIVE_LEVEL,
        .debounce_ms = BUTTON_DEBOUNCE_MS,
        .long_press_ms = BUTTON_LONG_PRESS_MS};
    app_button_init(&button_config);
    app_button_set_long_press_cb(cb_btn_long);

    as608_config_t fp_config = {
        .uart_port = UART_NUM_2,
        .tx_pin = AS608_TX_GPIO_NUM,
        .rx_pin = AS608_RX_GPIO_NUM,
        .irq_pin = AS608_IRQ_GPIO_NUM,
        .baud_rate = AS608_BAUDRATE};
    as608_service_init(&fp_config);
    nfc_driver_config_t nfc_config = {
        .sda_io_num = 7,
        .scl_io_num = 15,
        .rst_io_num = 5,
        .irq_io_num = 6,
        .i2c_port_num = I2C_NUM_0};
    nfc_service_init(&nfc_config);

    wifi_manager_init();

    app_mdns_init("Attendance-Device", "attendance-device");

    _http_client_init();

    sync_service_init();
    sync_service_start();
    web_portal_init();

    esp_log_set_vprintf(web_vprintf);

    s_evt_group = xEventGroupCreate();
    s_rfid_enroll_queue = xQueueCreate(1, 32 * sizeof(char));
    s_fp_enroll_queue = xQueueCreate(1, sizeof(uint16_t));
    q_attendance = xQueueCreate(10, sizeof(attendance_event_t));
    q_logging = xQueueCreate(10, sizeof(log_msg_t));
    task_manager();
    xTaskCreatePinnedToCore(task_rfid, "app_rfid", TASK_STACK_SIZE, NULL, 15, NULL, 1);
    xTaskCreatePinnedToCore(task_finger, "app_finger", TASK_STACK_SIZE, NULL, 5, NULL, 1);
    xTaskCreatePinnedToCore(task_attendance, "app_attendance", 4096, NULL, 15, NULL, 0);
    return ESP_OK;
}

static int64_t convert_string_to_timestamp(const char *date_str)
{
    struct tm tm = {0};
    int year, month, day;

    if (sscanf(date_str, "%d-%d-%d", &year, &month, &day) == 3)
    {
        tm.tm_year = year - 1900;
        tm.tm_mon = month - 1;
        tm.tm_mday = day;
        tm.tm_isdst = -1;
        return (int64_t)mktime(&tm);
    }
    return 0;
}

esp_err_t app_user_enroll(const char *user_id, const char *enroll_type)
{
    // 1. Kiểm tra đầu vào hợp lệ
    if (!user_id || strlen(user_id) == 0 || !enroll_type)
        return ESP_ERR_INVALID_ARG;

    ESP_LOGI(TAG, ">>> REGISTER START: ID %s, Type: %s", user_id, enroll_type);

    // 2. Tìm User trong thẻ SD
    User_Sheet_Object_t current_user;
    memset(&current_user, 0, sizeof(User_Sheet_Object_t));
    current_user.finger_uid = 0xFFFF;
    strlcpy(current_user.user_id, user_id, sizeof(current_user.user_id));

    if (Sheet_Search(&current_user) != ESP_OK)
    {
        ESP_LOGE(TAG, "User ID %s not found in SD card!", user_id);
        return ESP_ERR_NOT_FOUND;
    }

    char uid[16] = {0};
    uint16_t fid = 0xFFFF;

    if (strcmp(enroll_type, "card") == 0)
    {
        // THÊM Ở ĐÂY: Hướng dẫn quét thẻ
        app_update_screen(REGISTER, current_user.name, current_user.user_id, "Vui long quet the...");

        xEventGroupSetBits(s_evt_group, BIT_ENROLL_CARD_MODE);
        esp_err_t err_card = wait_for_card_scan(uid, sizeof(uid));
        xEventGroupClearBits(s_evt_group, BIT_ENROLL_CARD_MODE);

        if (err_card != ESP_OK)
        {
            // THÊM Ở ĐÂY: Báo lỗi quét thẻ
            app_update_screen(DENY, current_user.name, current_user.user_id, "Loi the / Het gio!");
            return err_card;
        }
        strlcpy(current_user.card_uid, uid, sizeof(current_user.card_uid));
    }
    else if (strcmp(enroll_type, "finger") == 0)
    {
        xEventGroupSetBits(s_evt_group, BIT_ENROLL_FINGER_MODE);
        esp_err_t err_finger = wait_for_finger_scan(&fid);
        xEventGroupClearBits(s_evt_group, BIT_ENROLL_FINGER_MODE);

        if (err_finger != ESP_OK)
        {
            // Khúc này bạn làm quá chuẩn rồi!
            if (err_finger == ESP_ERR_TIMEOUT)
            {
                app_update_screen(DENY, current_user.name, current_user.user_id, "Het thoi gian!");
            }
            else
            {
                app_update_screen(DENY, current_user.name, current_user.user_id, "Loi quet van tay!");
            }
            return err_finger;
        }
        current_user.finger_uid = fid;
    }
    else
        return ESP_ERR_INVALID_ARG;

    // 4. Lưu thay đổi xuống thẻ nhớ SD
    ESP_LOGI(TAG, "Saving update to SD Card...");

    // THÊM Ở ĐÂY: Báo đang xử lý lưu file
    app_update_screen(REGISTER, current_user.name, current_user.user_id, "Dang luu du lieu...");

    esp_err_t err_sd = Sheet_Update(&current_user);

    if (err_sd != ESP_OK)
    {
        ESP_LOGE(TAG, "Save to SD failed -> Rolling back...");

        // THÊM Ở ĐÂY: Báo lỗi thẻ SD
        app_update_screen(DENY, current_user.name, current_user.user_id, "Loi the nho SD!");

        if (strcmp(enroll_type, "finger") == 0 && fid != 0xFFFF)
        {
            _rollback(fid);
        }
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "<<< REGISTER DONE SUCCESSFULLY (Saved to SD)!");

    app_update_screen(ACCESS, current_user.name, current_user.user_id, "Dang ky Thanh Cong!");

    return ESP_OK;
}

static void enroll_async_worker_task(void *arg)
{
    // Gọi thẳng hàm enroll với 2 tham số, bỏ luôn biến result_data
    esp_err_t err = app_user_enroll(async_user_id, async_enroll_type);

    if (err == ESP_OK)
    {
        current_enroll_status = 2; // Success

        // Thông báo về Web đơn giản và súc tích hơn
        if (strcmp(async_enroll_type, "finger") == 0)
        {
            snprintf(async_message, sizeof(async_message), "Đăng ký vân tay thành công!");
        }
        else
        {
            snprintf(async_message, sizeof(async_message), "Đăng ký thẻ thành công!");
        }
    }
    else
    {
        current_enroll_status = 3; // Failed
        snprintf(async_message, sizeof(async_message), "Thất bại hoặc quá thời gian!");
    }

    // Tự sát Task sau khi báo cáo xong
    vTaskDelete(NULL);
}

void app_trigger_enroll_async(const char *id, const char *type)
{
    current_enroll_status = 1;
    strncpy(async_user_id, id, sizeof(async_user_id) - 1);
    strncpy(async_enroll_type, type, sizeof(async_enroll_type) - 1);

    xTaskCreate(enroll_async_worker_task, "enroll_worker", 4096, NULL, 5, NULL);
}

void app_update_screen(int status, const char *user_name, const char *user_id, const char *msg)
{
    tft_cmd_t cmd;
    memset(&cmd, 0, sizeof(tft_cmd_t));

    cmd.status = status; // Ví dụ: ACCESS, DENY, REGISTER
    cmd.gif_id = -1;     // Mặc định không chạy GIF đặc biệt

    // 3. Sao chép chuỗi an toàn (Chỉ chép khi con trỏ không bị NULL)
    if (user_name != NULL)
    {
        strlcpy(cmd.user_name, user_name, sizeof(cmd.user_name));
    }

    if (user_id != NULL)
    {
        strlcpy(cmd.user_id, user_id, sizeof(cmd.user_id));
    }

    if (msg != NULL)
    {
        strlcpy(cmd.msg, msg, sizeof(cmd.msg));
    }

    // 4. Gửi vào Queue TFT
    // Tham số cuối là 0 (Không chờ - Non-blocking).
    // Nếu màn hình đang quá tải, thà rớt khung hình (drop) còn hơn làm treo máy.
    if (xQueueSend(QueuetoTFT, &cmd, 0) != pdPASS)
    {
        ESP_LOGW("TFT_UI", "Màn hình đang quá tải, không thể gửi lệnh mới!");
    }
}

esp_err_t app_user_delete(const char *user_id_to_delete)
{
    // 1. Kiểm tra đầu vào
    if (user_id_to_delete == NULL || strlen(user_id_to_delete) == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    User_Sheet_Object_t target_user;
    memset(&target_user, 0, sizeof(User_Sheet_Object_t));

    strlcpy(target_user.user_id, user_id_to_delete, sizeof(target_user.user_id));
    target_user.finger_uid = 0xFFFF;                               // Không tìm theo finger
    memset(target_user.card_uid, 0, sizeof(target_user.card_uid)); // Không tìm theo card

    ESP_LOGI(TAG, "Searching for user %s before deleting...", user_id_to_delete);

    // 3. Thực hiện Search để lấy thông tin đầy đủ (đặc biệt là finger_uid)
    esp_err_t err = Sheet_Search(&target_user);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "User %s not found in database. Cancel delete.", user_id_to_delete);
        return ESP_ERR_NOT_FOUND;
    }

    // 4. Nếu tìm thấy, tiến hành xóa Vân tay trên cảm biến (Hardware) TRƯỚC
    if (target_user.finger_uid != 0xFFFF)
    {
        ESP_LOGI(TAG, "Deleting fingerprint ID: %d", target_user.finger_uid);

        esp_err_t err_fp = as608_service_delete_id(target_user.finger_uid, 1);

        if (err_fp == ESP_OK)
        {
            ESP_LOGI(TAG, "Hardware: Fingerprint deleted successfully.");
        }
        else
        {
            // Nếu lỗi AS608, ta vẫn log cảnh báo nhưng vẫn cho phép xóa trên SD
            ESP_LOGW(TAG, "Hardware: Failed to delete fingerprint (Error: %s)", esp_err_to_name(err_fp));
        }
    }

    // 5. Cuối cùng, xóa thông tin trên thẻ SD (Software/Database)
    // Lưu ý: Sheet_Delete cũng cần dùng user_id để tìm dòng cần xóa
    esp_err_t err_sd = Sheet_Delete(&target_user);
    if (err_sd == ESP_OK)
    {
        ESP_LOGI(TAG, "Database: User %s deleted from SD card.", user_id_to_delete);
        return ESP_OK;
    }
    else
    {
        ESP_LOGE(TAG, "Database: Failed to delete user from SD card.");
        return ESP_FAIL;
    }
}

esp_err_t app_user_edit(User_Sheet_Object_t *updated_user)
{
    // 1. Tạo một struct để lưu dữ liệu đang có HIỆN TẠI trong máy
    User_Sheet_Object_t current_user;
    memset(&current_user, 0, sizeof(User_Sheet_Object_t));

    // Gán ID để tìm kiếm, ép cờ vân tay/thẻ về trạng thái bỏ qua tìm kiếm
    strlcpy(current_user.user_id, updated_user->user_id, sizeof(current_user.user_id));
    current_user.finger_uid = 0xFFFF;
    memset(current_user.card_uid, 0, sizeof(current_user.card_uid));

    // 2. Tìm thông tin cũ trong thẻ nhớ
    if (Sheet_Search(&current_user) != ESP_OK)
    {
        ESP_LOGE(TAG, "Edit failed: User %s not found in Database", updated_user->user_id);
        return ESP_ERR_NOT_FOUND;
    }

    // 3. KHÓA PHẦN CỨNG (CRITICAL STEP):
    // Dù Web có gửi gì xuống, ta chép đè lại đúng ID vân tay và mã thẻ CŨ vào struct MỚI.
    // Đảm bảo không bao giờ bị mất hoặc lệch thẻ/vân tay.
    updated_user->finger_uid = current_user.finger_uid;
    memcpy(updated_user->card_uid, current_user.card_uid, sizeof(updated_user->card_uid));

    // 4. Ghi đè thông tin mới (Tên, Phòng ban, Ngày sinh, Giới tính) xuống thẻ nhớ
    esp_err_t err = Sheet_Update(updated_user);
    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "User %s updated. Finger/Card IDs preserved securely.", updated_user->user_id);
    }
    else
    {
        ESP_LOGE(TAG, "Failed to write updated info for User %s", updated_user->user_id);
    }

    return err;
}

static void timestamp_to_date_str(int64_t timestamp, char *out_str, size_t size)
{
    if (timestamp == 0)
    {
        if (size > 0)
            out_str[0] = '\0';
        return;
    }
    time_t raw_time = (time_t)timestamp;
    struct tm *timeinfo = localtime(&raw_time);
    if (timeinfo)
        strftime(out_str, size, "%Y-%m-%d", timeinfo);
    else if (size > 0)
        out_str[0] = '\0';
}

static esp_err_t wait_for_card_scan(char *out_uid, size_t max_len)
{
    ESP_LOGI(TAG, "Step: Waiting for Card (Queue Mode, Timeout %dms)...", CARD_ENROLL_TIMEOUT_MS);

    // Xóa rác trong hộp thư trước khi đợi
    xQueueReset(s_rfid_enroll_queue);

    char rx_uid[32] = {0};

    // Đợi Task RFID gửi thẻ sang
    if (xQueueReceive(s_rfid_enroll_queue, rx_uid, pdMS_TO_TICKS(CARD_ENROLL_TIMEOUT_MS)) == pdTRUE)
    {
        if (strcmp(rx_uid, "ERROR") == 0) // Quy ước nếu module thẻ lỗi
        {
            ESP_LOGE(TAG, "RFID Sensor Failed during enrollment");
            return ESP_FAIL;
        }
        ESP_LOGI(TAG, "Received UID from Queue: %s", rx_uid);
        strlcpy(out_uid, rx_uid, max_len); // Dùng strlcpy cho an toàn
        return ESP_OK;
    }

    ESP_LOGW(TAG, "Enroll Timeout: No card received.");
    return ESP_ERR_TIMEOUT;
}

static esp_err_t wait_for_finger_scan(uint16_t *out_id)
{
    ESP_LOGI(TAG, "Step: Waiting for Finger (Timeout %dms)...", FP_ENROLL_TIMEOUT_MS);

    xQueueReset(s_fp_enroll_queue);

    uint16_t received_id = 0xFFFF;

    if (xQueueReceive(s_fp_enroll_queue, &received_id, pdMS_TO_TICKS(FP_ENROLL_TIMEOUT_MS)) == pdTRUE)
    {
        if (received_id == 0xFFFF) // Quy ước nếu module vân tay lỗi
        {
            ESP_LOGE(TAG, "Received Failure Signal from Task");
            return ESP_FAIL;
        }
        *out_id = received_id;
        return ESP_OK;
    }

    ESP_LOGW(TAG, "Wait Timeout: No finger detected.");
    return ESP_ERR_TIMEOUT;
}

static void _rollback(uint16_t fid)
{
    ESP_LOGW(TAG, "Rollback triggered: Attempting to delete fingerprint ID %d...", fid);

    esp_err_t err = as608_service_delete_id(fid, 1);

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Rollback SUCCESS: ID %d removed from sensor.", fid);
    }
    else
    {
        ESP_LOGE(TAG, "Rollback FAILED: Could not delete ID %d. Error: %s",
                 fid, esp_err_to_name(err));
    }
}

esp_err_t find_in_db(attendance_event_t *input_evt, User_Sheet_Object_t *out_user)
{
    // 1. Xóa sạch vùng nhớ trước khi dùng để tránh rác (garbage data)
    memset(out_user, 0, sizeof(User_Sheet_Object_t));

    // Đặt mặc định là không có vân tay (0xFFFF = 65535)
    out_user->finger_uid = 0xFFFF;

    // 2. Nạp dữ liệu tìm kiếm dựa vào loại sự kiện (Event Type)
    if (input_evt->type == RFID)
    {
        // An toàn chuỗi: dùng strncpy và chừa 1 byte cuối cho ký tự '\0'
        strncpy(out_user->card_uid, input_evt->card_uid, sizeof(out_user->card_uid) - 1);
    }
    else if (input_evt->type == FINGER)
    {
        out_user->finger_uid = input_evt->finger_id;
    }

    // 3. Đẩy xuống tầng SD Card để tìm kiếm
    return Sheet_Search(out_user);
}
static void task_attendance(void *arg)
{
    ESP_LOGI(TAG, "Attendance State Machine Task Started");

    attendance_state_t current_state = STATE_IDLE;
    attendance_event_t evt;
    User_Sheet_Object_t user_info;
    esp_err_t ret = ESP_OK;

    while (1)
    {
        switch (current_state)
        {
        case STATE_IDLE:
            if (xQueueReceive(q_attendance, &evt, portMAX_DELAY) == pdPASS)
            {
                // --- LỚP BẢO VỆ 2: NẾU ĐANG ENROLL THÌ VỨT BỎ DỮ LIỆU ---
                if (current_enroll_status == 1)
                {
                    ESP_LOGW(TAG, "Hệ thống đang Enroll. Vứt bỏ lệnh chấm công này!");
                    // Không đổi state, giữ nguyên IDLE để không làm nhiễu màn hình
                }
                else
                {
                    current_state = STATE_PROCESSING;
                }
            }
            break;

        case STATE_PROCESSING:
            if (evt.type == RFID)
            {
                ESP_LOGI(TAG, "Processing RFID Card: %s", evt.card_uid);
            }
            else
            {
                ESP_LOGI(TAG, "Processing Fingerprint ID: %d", evt.finger_id);
            }

            // Gọi hàm tìm kiếm, truyền địa chỉ của user_info vào
            ret = find_in_db(&evt, &user_info);

            if (ret == ESP_OK)
            {
                current_state = STATE_SUCCESS;
            }
            else if (ret == ESP_ERR_NOT_FOUND)
            {
                current_state = STATE_DENIED;
            }
            else
            {
                current_state = STATE_SYSTEM_ERROR;
            }
            break;

        // ==========================================
        // MÀN 3: THÀNH CÔNG
        // ==========================================
        case STATE_SUCCESS:
        {
            // 1. LỆNH MÀN HÌNH
            app_update_screen(ACCESS, user_info.name, user_info.user_id, "Welcome!");

            // 2. LỆNH CHO LOA (Đang comment)
            // ...

            // 3. LỆNH CHO HẬU CẦN (Ghi Log)
            log_msg_t log_entry;
            log_entry.user_data = user_info;

            // Lấy thời gian thực
            time_t now;
            struct tm timeinfo;
            time(&now);
            localtime_r(&now, &timeinfo);

            // TÍCH HỢP KIỂM TRA GIỜ TẠI ĐÂY
            if (sync_service_is_time_valid())
            {
                // Giờ Chuẩn: Nối thêm chữ ",OK" vào cuối chuỗi thời gian
                strftime(log_entry.time_str, sizeof(log_entry.time_str), "%d/%m/%Y %H:%M:%S,OK", &timeinfo);
            }
            else
            {
                // Giờ Sai (Mất mạng): Nối thêm chữ ",TIME_WARNING" vào cuối
                strftime(log_entry.time_str, sizeof(log_entry.time_str), "%d/%m/%Y %H:%M:%S,TIME_WARNING", &timeinfo);
            }

            // Đẩy vào Queue cho Task Logging xử lý việc ghi SD
            xQueueSend(q_logging, &log_entry, 0);

            current_state = STATE_IDLE;
            break;
        }

        // ==========================================
        // MÀN 4: TỪ CHỐI (SAI VÂN TAY / THẺ LẠ)
        // ==========================================
        case STATE_DENIED:
        {
            app_update_screen(DENY, NULL, NULL, "Access Denied!");
            // 2. Lệnh cho Loa
            speaker_cmd_t spk_cmd;
            strncpy(spk_cmd.audio_path, image_path_array[DENY].audio_path, sizeof(spk_cmd.audio_path));
            if (spk_cmd.audio_path[0] != '\0')
            {
                // xQueueSend(q_speaker, &spk_cmd, 0);
            }

            current_state = STATE_IDLE;
            break;
        }

        // ==========================================
        // MÀN 5: LỖI HỆ THỐNG
        // ==========================================
        case STATE_SYSTEM_ERROR:
        {
            ESP_LOGE(TAG, "Critical Error in Database/SD Card!");

            app_update_screen(DENY, NULL, NULL, "System Error!");

            speaker_cmd_t spk_cmd;
            strncpy(spk_cmd.audio_path, image_path_array[DENY].audio_path, sizeof(spk_cmd.audio_path));
            if (spk_cmd.audio_path[0] != '\0')
            {
                // xQueueSend(q_speaker, &spk_cmd, 0);
            }

            vTaskDelay(pdMS_TO_TICKS(2000));
            current_state = STATE_IDLE;
            break;
        }
        }
    }
}

static void task_logging(void *arg)
{
    ESP_LOGI("LOG_TASK", "Task Logging (Offline Mode) Started");

    log_msg_t log_entry; // Biến cục bộ để hứng dữ liệu từ Queue

    while (1)
    {
        // 1. Nằm chờ nhận dữ liệu từ Sếp (task_attendance)
        if (xQueueReceive(q_logging, &log_entry, portMAX_DELAY) == pdPASS)
        {
            ESP_LOGI("LOG_TASK", "Tien hanh ghi CSV cho User: %s", log_entry.user_data.name);

            // 2. Gọi hàm ghi thẻ SD (Hàm này đã có Lock/Unlock Mutex bên trong)
            esp_err_t err = Sheet_LogCSV(&log_entry);

            // 3. Báo cáo kết quả
            if (err == ESP_OK)
            {
                ESP_LOGI("LOG_TASK", "-> Ghi the SD THANH CONG!");
            }
            else
            {
                // Lỗi này thường do rút thẻ nhớ đột ngột hoặc đầy bộ nhớ
                ESP_LOGE("LOG_TASK", "-> LOI: Khong the ghi file CSV!");
            }
        }
    }
}

static void task_rfid(void *arg)
{
    ESP_LOGI(TAG, "RFID Task Started (Optimized Mode)");

    nfc_tag_info_t tag;
    char uid_str[21];

    // Thêm biến lưu lại thẻ vừa quét để chống "spam"
    char last_uid_str[21] = {0};

    TickType_t last_activity_time = xTaskGetTickCount();
    const TickType_t IDLE_TIMEOUT_TICKS = pdMS_TO_TICKS(30000);
    bool is_sleeping = false;

    nfc_service_wake();

    while (1)
    {
        // Nếu đang ngủ, đánh thức module dậy để kiểm tra chớp nhoáng
        if (is_sleeping)
        {
            nfc_service_wake();
            // Có thể thêm delay 1-2ms ở đây nếu RC522 cần thời gian setup spi
        }

        esp_err_t ret = nfc_service_check_card(&tag, 1000);

        if (ret == ESP_OK)
        {
            // 1. CÓ THẺ: Cập nhật thời gian và trạng thái
            last_activity_time = xTaskGetTickCount();
            is_sleeping = false;

            // Parse UID
            char *ptr = uid_str;
            for (int i = 0; i < tag.uid_len; i++)
            {
                ptr += sprintf(ptr, "%02X", tag.uid[i]);
            }

            // 2. CƠ CHẾ CHỐNG SPAM (GIỮ LÌ THẺ)
            if (strcmp(uid_str, last_uid_str) == 0)
            {
                // Giống y chang thẻ vừa quẹt -> Bỏ qua, không gửi Queue
                vTaskDelay(pdMS_TO_TICKS(200));
                continue; // Vòng lại đầu loop luôn
            }

            // Nếu qua được cửa trên, tức là thẻ mới (hoặc đã rút ra cắm lại)
            strcpy(last_uid_str, uid_str);
            ESP_LOGI(TAG, "Card Detected: %s", uid_str);

            EventBits_t bits = xEventGroupGetBits(s_evt_group);

            if (bits & BIT_ENROLL_CARD_MODE)
            {
                ESP_LOGI(TAG, "Enroll Mode: Sending UID to Queue...");
                xQueueOverwrite(s_rfid_enroll_queue, uid_str);
            }
            else
            {
                ESP_LOGI(TAG, "Attendance Mode: Pushing to Queue...");
                attendance_event_t new_event;
                new_event.type = RFID;
                strncpy(new_event.card_uid, uid_str, sizeof(new_event.card_uid));
                xQueueSend(q_attendance, &new_event, 0);
            }

            vTaskDelay(pdMS_TO_TICKS(300));
        }
        else
        {

            if (ret == ESP_ERR_NOT_FOUND)
            {
                // RẤT QUAN TRỌNG: Người dùng đã rút thẻ ra, xóa bộ nhớ tạm đi
                last_uid_str[0] = '\0';
            }
            else if (ret != ESP_ERR_TIMEOUT)
            {
                // Nếu báo lỗi phần cứng lạ thì in ra log
                ESP_LOGE(TAG, "NFC Read Error: %s", esp_err_to_name(ret));
            }

            // 4. KIỂM TRA NGỦ ĐÔNG (IDLE TIMEOUT)
            if ((xTaskGetTickCount() - last_activity_time) > IDLE_TIMEOUT_TICKS)
            {
                nfc_service_sleep();
                is_sleeping = true;
                // Nhịp thở khi ngủ (Low-power polling): Ngủ 1 giây mới check thẻ 1 lần
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
            else
            {
                // Máy vẫn đang trong giờ cao điểm (thức), quét liên tục tốc độ cao
                vTaskDelay(pdMS_TO_TICKS(50));
            }
        }
    }
}

static void task_finger(void *arg)
{
    ESP_LOGI(TAG, "Fingerprint Attendance Task Started");

    as608_service_resume();
    uint16_t error_id = 0xFFFF;

    while (1)
    {
        EventBits_t bits = xEventGroupGetBits(s_evt_group);

        // =======================================================
        // NHÁNH 1: ENROLL
        // =======================================================
        if (bits & BIT_ENROLL_FINGER_MODE)
        {
            uint16_t target_id;
            if (as608_get_next_free_id(&target_id) != ESP_OK)
            {
                ESP_LOGE(TAG, "Full memory or Error");
                app_update_screen(DENY, NULL, NULL, "Memory Full!");
                xQueueOverwrite(s_fp_enroll_queue, &error_id);
            }
            else
            {
                esp_err_t err = ESP_OK;

                // --- LẦN 1 ---
                app_update_screen(REGISTER, NULL, NULL, "Place finger (1/2)");
                err = as608_service_scan(AS608_CHAR_BUFFER_1, 10000);

                if (err == ESP_OK)
                {
                    app_update_screen(REGISTER, NULL, NULL, "Remove finger...");

                    // SỬ DỤNG HÀM CỦA BẠN Ở ĐÂY: Nó sẽ đứng đợi đến khi tay rút ra
                    // và bật lại ngắt cho lần quét số 2. Cực kỳ thông minh!
                    as608_service_resume();

                    // --- LẦN 2 ---
                    app_update_screen(REGISTER, NULL, NULL, "Place again (2/2)");
                    err = as608_service_scan(AS608_CHAR_BUFFER_2, 10000);

                    if (err == ESP_OK)
                    {
                        app_update_screen(REGISTER, NULL, NULL, "Processing...");
                        if (as608_service_enroll(&target_id) == ESP_OK)
                        {
                            xQueueOverwrite(s_fp_enroll_queue, &target_id);
                        }
                        else
                        {
                            xQueueOverwrite(s_fp_enroll_queue, &error_id);
                        }
                    }
                }

                if (err != ESP_OK)
                {
                    ESP_LOGW(TAG, "Enroll Failed in Task (Error Code: %s)", esp_err_to_name(err));
                    xQueueOverwrite(s_fp_enroll_queue, &error_id);
                }
            }

            // Dọn dẹp ngắt sau khi Enroll xong để chuẩn bị cho chấm công
            as608_service_resume();
            vTaskDelay(pdMS_TO_TICKS(500));
        }
        else
        {
            esp_err_t ret = as608_service_scan(AS608_CHAR_BUFFER_1, 200);

            if (ret == ESP_OK)
            {
                as608_finger_data_t result;
                memset(&result, 0, sizeof(as608_finger_data_t));

                if (as608_service_search(&result, AS608_CHAR_BUFFER_1, 0) == ESP_OK)
                {
                    ESP_LOGI(TAG, ">> Finger Match! ID: %d", result.id);
                    attendance_event_t new_event;
                    new_event.type = FINGER;
                    new_event.finger_id = result.id;
                    xQueueSend(q_attendance, &new_event, 0);
                }
                else
                {
                    ESP_LOGW(TAG, "Finger detected but Not Matched");
                    attendance_event_t err_event;
                    err_event.type = FINGER;
                    err_event.finger_id = 0xFFFF;
                    xQueueSend(q_attendance, &err_event, 0);
                }

                // CỰC KỲ QUAN TRỌNG: Gọi resume ở đây để bắt người dùng rút tay ra
                // và nạp lại ngắt cho người tiếp theo!
                as608_service_resume();
            }
            // Nếu có lỗi lúc đặt tay (như nhiễu, quét lỗi) mà không phải timeout
            else if (ret != ESP_ERR_TIMEOUT)
            {
                as608_service_resume();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

static void open_web_task(void *pvParameters)
{
    if (web_portal_is_open())
    {
        app_update_screen(REGISTER, NULL, NULL, "Dang tat Web...");
        web_portal_close();
        app_update_screen(ACCESS, NULL, NULL, "Da tat Web!");
    }
    else
    {
        app_update_screen(REGISTER, NULL, NULL, "Dang mo Web AP...");
        web_portal_open();
        app_update_screen(ACCESS, NULL, NULL, "Web OK! IP:192.168.4.1");
    }
    vTaskDelete(NULL);
}

static void cb_btn_long(void)
{
    xTaskCreate(open_web_task, "open_web_task", 8192, NULL, 5, NULL);
}