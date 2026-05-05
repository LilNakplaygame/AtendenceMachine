#include "app.h"
#include <string.h>
#include <strings.h>
#include <time.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h" // Thêm thư viện Mutex
#include "esp_pm.h"
#include "cJSON.h"
#include "nvs_flash.h"
#include "esp_task_wdt.h"

// Các file cấu hình và giao tiếp nội bộ
#include "app_defs.h"
#include "app_ui.h"      // Giao tiếp Màn hình & Loa
#include "app_sensors.h" // Giao tiếp RFID & Vân tay
#include "app_button.h"
#include "wifi_manager.h"
#include "app_mdns.h"
#include "http_client_.h"
#include "littlefs_loggers.h"
#include "sync_service.h"
#include "web_portal.h"
#include "time_sync.h"
#include "web_debug.h"
#include <stdio.h>
#include "W25Q.h"

static const char *TAG = "APP_MANAGER";

typedef enum
{
    STATE_IDLE,
    STATE_PROCESSING,
    STATE_SUCCESS,
    STATE_DENIED,
    STATE_SYSTEM_ERROR
} attendance_state_t;

// ========================================================
// 1. QUẢN LÝ BIẾN TOÀN CỤC & BỘ NHỚ DÙNG CHUNG (CONTEXT)
// ========================================================

QueueHandle_t q_attendance = NULL;
QueueHandle_t q_logging = NULL;

static TaskHandle_t s_web_task_handle = NULL;

// Struct bảo vệ dữ liệu giữa Web Task và hệ thống (thay thế extern)
typedef struct
{
    int status; // 0: Idle, 1: Processing, 2: Success, 3: Failed
    char user_id[16];
    char enroll_type[16];
    char message[64];
} enroll_context_t;

static enroll_context_t s_enroll_ctx = {.status = 0};
static SemaphoreHandle_t s_enroll_mutex = NULL;

// Khai báo trước các hàm nội bộ
static void task_attendance(void *arg);
static void task_logging(void *arg);
static void open_web_task(void *pvParameters);
static void cb_btn_long(void);

// ========================================================
// 2. API CHO WEB SERVER (GET / SET TRẠNG THÁI ENROLL)
// ========================================================

// Hàm cho Web đọc trạng thái an toàn
int app_get_enroll_status(char *out_msg, size_t max_len)
{
    int current_status = 0;
    if (xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
    {
        current_status = s_enroll_ctx.status;
        if (out_msg && strlen(s_enroll_ctx.message) > 0)
        {
            strlcpy(out_msg, s_enroll_ctx.message, max_len);
        }
        xSemaphoreGive(s_enroll_mutex);
    }
    return current_status;
}

// Hàm nội bộ để hệ thống ghi trạng thái
static void set_enroll_status(int status, const char *msg)
{
    if (xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
    {
        s_enroll_ctx.status = status;
        if (msg)
            strlcpy(s_enroll_ctx.message, msg, sizeof(s_enroll_ctx.message));
        xSemaphoreGive(s_enroll_mutex);
    }
}

// ========================================================
// 3. LOGIC ĐĂNG KÝ USER (ENROLLMENT)
// ========================================================

esp_err_t app_user_enroll(const char *user_id, const char *enroll_type)
{
    if (!user_id || strlen(user_id) == 0 || !enroll_type)
        return ESP_ERR_INVALID_ARG;

    ESP_LOGI(TAG, ">>> REGISTER START: ID %s, Type: %s", user_id, enroll_type);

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
        app_screen_show_normal(REGISTER, current_user.name, current_user.user_id, "Vui long quet the...");

        esp_err_t err_card = app_sensors_wait_for_card(uid, sizeof(uid));

        if (err_card != ESP_OK)
        {
            app_screen_show_normal(DENY, current_user.name, current_user.user_id, "Loi the / Het gio!");
            return err_card;
        }
        strlcpy(current_user.card_uid, uid, sizeof(current_user.card_uid));
    }
    else if (strcmp(enroll_type, "finger") == 0)
    {
        // App_sensors tự lo việc điều khiển màn hình hướng dẫn quét ngón tay (1/2, 2/2)
        esp_err_t err_finger = app_sensors_wait_for_finger(&fid);

        if (err_finger != ESP_OK)
        {
            if (err_finger == ESP_ERR_TIMEOUT)
            {
                app_screen_show_normal(DENY, current_user.name, current_user.user_id, "Het thoi gian!");
            }
            else
            {
                app_screen_show_normal(DENY, current_user.name, current_user.user_id, "Loi quet van tay!");
            }
            return err_finger;
        }
        current_user.finger_uid = fid;
    }
    else
    {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Saving update to SD Card...");
    app_screen_show_normal(REGISTER, current_user.name, current_user.user_id, "Dang luu du lieu...");

    esp_err_t err_sd = Sheet_Update(&current_user);

    if (err_sd != ESP_OK)
    {
        ESP_LOGE(TAG, "Save to SD failed -> Rolling back...");
        app_screen_show_normal(DENY, current_user.name, current_user.user_id, "Loi the nho SD!");

        if (strcmp(enroll_type, "finger") == 0 && fid != 0xFFFF)
        {
            app_sensors_rollback_finger(fid);
        }
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "<<< REGISTER DONE SUCCESSFULLY!");
    app_screen_show_normal(ACCESS, current_user.name, current_user.user_id, "Dang ky Thanh Cong!");

    return ESP_OK;
}

static void enroll_async_worker_task(void *arg)
{
    // Lấy thông tin từ Context ra để chạy
    char id[16], type[16];
    if (xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
    {
        strlcpy(id, s_enroll_ctx.user_id, sizeof(id));
        strlcpy(type, s_enroll_ctx.enroll_type, sizeof(type));
        xSemaphoreGive(s_enroll_mutex);
    }

    esp_err_t err = app_user_enroll(id, type);

    if (err == ESP_OK)
    {
        if (strcmp(type, "finger") == 0)
        {
            set_enroll_status(2, "Đăng ký vân tay thành công!");
        }
        else
        {
            set_enroll_status(2, "Đăng ký thẻ thành công!");
        }
    }
    else
    {
        set_enroll_status(3, "Thất bại hoặc quá thời gian!");
    }

    vTaskDelete(NULL);
}

void app_trigger_enroll_async(const char *id, const char *type)
{
    if (xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
    {
        s_enroll_ctx.status = 1; // Processing
        strlcpy(s_enroll_ctx.user_id, id, sizeof(s_enroll_ctx.user_id));
        strlcpy(s_enroll_ctx.enroll_type, type, sizeof(s_enroll_ctx.enroll_type));
        strlcpy(s_enroll_ctx.message, "Đang khởi động cảm biến...", sizeof(s_enroll_ctx.message));
        xSemaphoreGive(s_enroll_mutex);
    }
    xTaskCreate(enroll_async_worker_task, "enroll_worker", 4096, NULL, 5, NULL);
}

// ========================================================
// 4. QUẢN LÝ DỮ LIỆU USER (EDIT / DELETE / TÌM KIẾM)
// ========================================================

esp_err_t app_user_delete(const char *user_id_to_delete)
{
    if (user_id_to_delete == NULL || strlen(user_id_to_delete) == 0)
        return ESP_ERR_INVALID_ARG;

    User_Sheet_Object_t target_user;
    memset(&target_user, 0, sizeof(User_Sheet_Object_t));
    strlcpy(target_user.user_id, user_id_to_delete, sizeof(target_user.user_id));
    target_user.finger_uid = 0xFFFF;

    if (Sheet_Search(&target_user) != ESP_OK)
        return ESP_ERR_NOT_FOUND;

    if (target_user.finger_uid != 0xFFFF)
    {
        app_sensors_rollback_finger(target_user.finger_uid);
    }

    return Sheet_Delete(&target_user);
}

esp_err_t app_user_edit(User_Sheet_Object_t *updated_user)
{
    User_Sheet_Object_t current_user;
    memset(&current_user, 0, sizeof(User_Sheet_Object_t));
    strlcpy(current_user.user_id, updated_user->user_id, sizeof(current_user.user_id));
    current_user.finger_uid = 0xFFFF;

    if (Sheet_Search(&current_user) != ESP_OK)
        return ESP_ERR_NOT_FOUND;

    updated_user->finger_uid = current_user.finger_uid;
    memcpy(updated_user->card_uid, current_user.card_uid, sizeof(updated_user->card_uid));

    return Sheet_Update(updated_user);
}

esp_err_t find_in_db(attendance_event_t *input_evt, User_Sheet_Object_t *out_user)
{
    memset(out_user, 0, sizeof(User_Sheet_Object_t));
    out_user->finger_uid = 0xFFFF;

    if (input_evt->type == RFID)
    {
        strncpy(out_user->card_uid, input_evt->card_uid, sizeof(out_user->card_uid) - 1);
    }
    else if (input_evt->type == FINGER)
    {
        out_user->finger_uid = input_evt->finger_id;
    }
    return Sheet_Search(out_user);
}

// ========================================================
// 5. CÁC TASKS CHÍNH CỦA HỆ THỐNG CHẤM CÔNG
// ========================================================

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
                // Chặn quẹt thẻ/vân tay rác nếu hệ thống đang đăng ký người mới
                int enr_status = app_get_enroll_status(NULL, 0);
                if (enr_status == 1)
                {
                    ESP_LOGW(TAG, "Hệ thống đang Enroll. Vứt bỏ lệnh chấm công này!");
                }
                else
                {
                    current_state = STATE_PROCESSING;
                }
            }
            break;

        case STATE_PROCESSING:
            ret = find_in_db(&evt, &user_info);
            if (ret == ESP_OK)
                current_state = STATE_SUCCESS;
            else if (ret == ESP_ERR_NOT_FOUND)
                current_state = STATE_DENIED;
            else
                current_state = STATE_SYSTEM_ERROR;
            break;

        case STATE_SUCCESS:
        {
            // app_screen_show_normal(ACCESS, user_info.name, user_info.user_id, "Welcome!");

            log_msg_t log_entry;
            log_entry.user_data = user_info;

            time_t now;
            struct tm timeinfo;
            time(&now);
            localtime_r(&now, &timeinfo);

            if (sync_service_is_time_valid())
            {
                // Đã đổi dấu phẩy thành dấu gạch cách " - "
                strftime(log_entry.time_str, sizeof(log_entry.time_str), "%d/%m/%Y %H:%M:%S - OK", &timeinfo);
            }
            else
            {
                // Rút gọn thành "WARN" để không bao giờ bị tràn chuỗi mất chữ nữa
                strftime(log_entry.time_str, sizeof(log_entry.time_str), "%d/%m/%Y %H:%M:%S - WARN", &timeinfo);
            }

            xQueueSend(q_logging, &log_entry, 0);
            current_state = STATE_IDLE;
            break;
        }

        case STATE_DENIED:
            app_screen_show_normal(DENY, NULL, NULL, "Access Denied!");
            current_state = STATE_IDLE;
            break;

        case STATE_SYSTEM_ERROR:
            ESP_LOGE(TAG, "Critical Error in Database/SD Card!");
            app_screen_show_normal(DENY, NULL, NULL, "System Error!");
            vTaskDelay(pdMS_TO_TICKS(2000));
            current_state = STATE_IDLE;
            break;
        }
    }
}

static void task_logging(void *arg)
{
    ESP_LOGI("LOG_TASK", "Task Logging (Offline Mode) Started");
    log_msg_t log_entry;

    while (1)
    {
        if (xQueueReceive(q_logging, &log_entry, portMAX_DELAY) == pdPASS)
        {
            esp_err_t ret = Sheet_LogCSV(&log_entry);
            if (ret == ESP_OK)
            {
                ESP_LOGI("LOG_TASK", "-> Ghi the SD THANH CONG!");
            }
            else
            {
                ESP_LOGE("LOG_TASK", "-> LOI: Khong the ghi file CSV! Ma loi: %s", esp_err_to_name(ret));
            }
        }
    }
}

static void open_web_task(void *pvParameters)
{
    if (web_portal_is_open())
    {
        app_screen_show_normal(REGISTER, NULL, NULL, "Dang tat Web...");
        web_portal_close();
        app_screen_show_normal(ACCESS, NULL, NULL, "Da tat Web!");
    }
    else
    {
        app_screen_show_normal(REGISTER, NULL, NULL, "Dang mo Web AP...");
        web_portal_open();
        app_screen_show_normal(ACCESS, NULL, NULL, "Web OK! IP:192.168.4.1");
    }

    // RẤT QUAN TRỌNG: Trước khi tự sát, phải giải phóng cái Handle cho lần bấm nút tiếp theo
    s_web_task_handle = NULL;
    vTaskDelete(NULL);
}

static void cb_btn_long(void)
{
    // Nếu Task web đang chạy rồi thì bỏ qua, không tạo thêm nữa
    if (s_web_task_handle != NULL)
    {
        ESP_LOGW(TAG, "Web task is already running! Ignore button.");
        return;
    }
    xTaskCreate(open_web_task, "open_web_task", 8192, NULL, 5, &s_web_task_handle);
}

void app_reset_enroll_status()
{
    if (xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
    {
        s_enroll_ctx.status = 0;
        s_enroll_ctx.message[0] = '\0';
        xSemaphoreGive(s_enroll_mutex);
    }
}

esp_err_t app_init(void)
{
    ESP_LOGI(TAG, "Booting System...");

    // ========================================================
    // 1. CẤU HÌNH CƠ BẢN (Nguồn & NVS)
    // ========================================================
#if CONFIG_PM_ENABLE
    esp_pm_config_t pm_config = {
        .max_freq_mhz = 240,
        .min_freq_mhz = 80,
        .light_sleep_enable = true};
    ESP_ERROR_CHECK(esp_pm_configure(&pm_config));
#endif

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // ========================================================
    // 2. KHỞI TẠO BUS & BỘ NHỚ DÙNG CHUNG (Thay thế hoàn toàn hàm init cũ)
    // ========================================================
    data_spi_bus_init();
    W25Q_init();
    SDcard_Init();

    // ========================================================
    // 3. KHỞI TẠO BIẾN GIAO TIẾP (Mutex & Queue)
    // ========================================================
    s_enroll_mutex = xSemaphoreCreateMutex();
    q_attendance = xQueueCreate(10, sizeof(attendance_event_t));
    q_logging = xQueueCreate(10, sizeof(log_msg_t));

    // ========================================================
    // 4. KHỞI TẠO MODULE GIAO DIỆN & CẢM BIẾN (Quan Trọng!)
    // ========================================================
    // Phải gọi app_ui_init() ở đây để QueueTFT và Màn hình sẵn sàng 100%
    app_ui_init();
    app_sensors_init(q_attendance);

    // ========================================================
    // 5. KHỞI TẠO MẠNG, NÚT NHẤN & DỊCH VỤ WEB
    // ========================================================
    app_button_config_t button_config = {
        .gpio_num = BUTTON_GPIO_NUM,
        .active_level = BUTTON_ACTIVE_LEVEL,
        .debounce_ms = BUTTON_DEBOUNCE_MS,
        .long_press_ms = BUTTON_LONG_PRESS_MS}; // Giữ 2 giây theo chuẩn UI/UX của bạn
    app_button_init(&button_config);
    app_button_set_long_press_cb(cb_btn_long);

    wifi_manager_init();
    app_mdns_init("Attendance-Device", "attendance-device");
    _http_client_init();
    sync_service_init();
    sync_service_start();
    web_portal_init();
    esp_log_set_vprintf(web_vprintf);

    // ========================================================
    // 6. KIỂM TRA TRẠNG THÁI NVS VÀ BẬT WEB (NẾU CẦN)
    // ========================================================
    uint8_t debug_mode = 0;
    nvs_handle_t my_handle;
    if (nvs_open("storage", NVS_READONLY, &my_handle) == ESP_OK)
    {
        if (nvs_get_u8(my_handle, "web_mode", &debug_mode) == ESP_ERR_NVS_NOT_FOUND)
        {
            ESP_LOGW("SYS", "Chưa có data NVS, áp dụng mặc định web_mode = 0");
        }
        nvs_close(my_handle);
    }

    // LÚC NÀY MÀN HÌNH ĐÃ SẴN SÀNG -> GỌI TASK WEB SẼ KHÔNG BAO GIỜ BỊ CRASH!
    if (debug_mode == 1)
    {
        xTaskCreate(open_web_task, "open_web_task", 8192, NULL, 5, NULL);
    }

    // ========================================================
    // 7. CHẠY CÁC TASK QUẢN LÝ NGHIỆP VỤ (CORE)
    // ========================================================
    xTaskCreatePinnedToCore(task_attendance, "app_attendance", 4096, NULL, 15, NULL, 0);
    xTaskCreatePinnedToCore(task_logging, "app_logging", 4096, NULL, 5, NULL, 1);

    ESP_LOGI(TAG, "Application Ready!");
    return ESP_OK;
}