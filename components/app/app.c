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
#include "esp_timer.h"
#include <sys/time.h>
#include "esp_netif.h"
#include "lwip/inet.h"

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

static volatile bool s_is_web_task_running = false;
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
        app_ui_send_event(UI_EVT_ENROLL_START, current_user.name, current_user.user_id, "Vui long quet the...");

        esp_err_t err_card = app_sensors_wait_for_card(uid, sizeof(uid));

        if (err_card != ESP_OK)
        {
            app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Loi the / Het gio!");
            return err_card;
        }

        User_Sheet_Object_t check_dup;
        memset(&check_dup, 0, sizeof(check_dup));
        strlcpy(check_dup.card_uid, uid, sizeof(check_dup.card_uid));
        check_dup.finger_uid = 0xFFFF;

        if (Sheet_Search(&check_dup) == ESP_OK)
        {
            ESP_LOGW(TAG, "The %s da duoc su dung boi ID khac!", uid);
            app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "The da duoc su dung!");
            return ESP_ERR_INVALID_STATE; // Báo lỗi trùng
        }
        strlcpy(current_user.card_uid, uid, sizeof(current_user.card_uid));
    }
    else if (strcmp(enroll_type, "finger") == 0)
    {
        // App_sensors tự lo việc điều khiển màn hình hướng dẫn quét ngón tay (1/2, 2/2)
        esp_err_t err_finger = app_sensors_wait_for_finger(&fid);

        if (err_finger != ESP_OK)
        {
            // 🚨 BẮT MÃ LỖI TRÙNG VÂN TAY TỪ SENSOR
            if (err_finger == ESP_ERR_INVALID_STATE)
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Van tay da ton tai!");
            }
            else if (err_finger == ESP_ERR_TIMEOUT)
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Het thoi gian!");
            }
            else
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Loi cam bien!");
            }
            return err_finger;
        }
        current_user.finger_uid = fid;
    }
    else
    {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err_sd = Sheet_Update(&current_user);

    if (err_sd != ESP_OK)
    {
        ESP_LOGE(TAG, "Save to SD failed -> Rolling back...");
        app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Loi the nho SD!");

        if (strcmp(enroll_type, "finger") == 0 && fid != 0xFFFF)
        {
            app_sensors_rollback_finger(fid);
        }
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "<<< REGISTER DONE SUCCESSFULLY!");
    app_ui_send_event(UI_EVT_ENROLL_SUCCESS, current_user.name, current_user.user_id, "Dang ky Thanh Cong!");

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
    ESP_LOGI("APP", "Attendance Brain Started (Core 1)");
    attendance_event_t evt;
    User_Sheet_Object_t user_info;

    while (1)
    {
        // Ngủ đông chờ cảm biến ném sự kiện vào Queue (Mất 0% CPU)
        if (xQueueReceive(q_attendance, &evt, portMAX_DELAY) == pdPASS)
        {
            // Bảo vệ: Bỏ qua nếu Web đang bật chế độ thêm người mới
            if (app_get_enroll_status(NULL, 0) == 1)
                continue;

            // BƯỚC 1: TRUY VẤN DATABASE (Tìm ID trong thẻ SD/Flash)
            esp_err_t ret = find_in_db(&evt, &user_info);

            // BƯỚC 2: XỬ LÝ KẾT QUẢ VÀ GỌI UI LẬP TỨC
            if (ret == ESP_OK)
            {
                // Truy cập hợp lệ: Quăng cục Data cho app_ui.c tự xử (Hiển thị Normal hay GIF là việc của UI)
                app_ui_send_event(UI_EVT_ACCESS_GRANTED, user_info.name, user_info.user_id, "Welcome!");
                // BƯỚC 3: ĐÓNG GÓI CHO KẾ TOÁN LƯU LOG
                log_msg_t log_entry;
                memset(&log_entry, 0, sizeof(log_msg_t));
                log_entry.is_cmd_sync_offline = false;
                log_entry.user_data = user_info;
                log_entry.scan_uptime_us = evt.scan_uptime_us; // Giữ chặt thời gian vật lý
                log_entry.is_time_synced = sync_service_is_time_valid();

                // Ném cho Core 0 lưu thẻ nhớ (Không chờ đợi)
                xQueueSend(q_logging, &log_entry, 0);
            }
            else if (ret == ESP_ERR_NOT_FOUND)
            {
                // Thẻ/Vân tay không có trong hệ thống
                app_ui_send_event(UI_EVT_ACCESS_DENIED, NULL, NULL, "Access Denied!");
            }
            else
            {
                vTaskDelay(pdMS_TO_TICKS(2000)); // Delay 2s cảnh báo nhân viên không quẹt nữa
            }
        }
    }
}

// Hàm tính giờ thực tế từ Uptime lúc quẹt thẻ
static time_t calc_real_time_from_uptime(uint64_t event_uptime_us)
{
    struct timeval tv_now;
    gettimeofday(&tv_now, NULL);
    uint64_t current_uptime_us = esp_timer_get_time();

    // Nếu quẹt thẻ trước khi máy khởi động (lỗi logic), trả về giờ hiện tại
    if (current_uptime_us < event_uptime_us)
        return tv_now.tv_sec;

    uint64_t diff_sec = (current_uptime_us - event_uptime_us) / 1000000ULL;
    return tv_now.tv_sec - diff_sec;
}

static void task_logging(void *arg)
{
    ESP_LOGI("LOG_TASK", "Task Logging (SD Card Manager) Started");
    log_msg_t log_entry;

    while (1)
    {
        if (xQueueReceive(q_logging, &log_entry, portMAX_DELAY) == pdPASS)
        {
            // --- THÊM ĐOẠN NÀY ĐỂ CHẶN LỆNH TỪ SNTP ---
            if (log_entry.is_cmd_sync_offline)
            {
                ESP_LOGI("LOG_TASK", "Nhan lenh dong bo tu SNTP! Bat dau xu ly ban ghi Offline...");

                // GỌI HÀM XỬ LÝ ĐỒNG BỘ OFFLINE Ở ĐÂY (NẾU CÓ)
                // Ví dụ: Sheet_SyncOfflineData();

                continue; // Xong việc thì quay vòng lặp, bỏ qua phần dưới
            }
            // ------------------------------------------

            // NẾU LÀ DATA QUẸT THẺ BÌNH THƯỜNG THÌ CHẠY XUỐNG ĐÂY
            if (log_entry.is_time_synced)
            {
                // ---- ĐÃ CÓ MẠNG / NTP ----
                time_t real_time = calc_real_time_from_uptime(log_entry.scan_uptime_us);
                struct tm timeinfo;
                localtime_r(&real_time, &timeinfo);

                // 1. Tạo tên file theo chuẩn DOS 8.3
                char file_path[32];
                snprintf(file_path, sizeof(file_path), "L_%02d%02d.csv",
                         (timeinfo.tm_year % 100), timeinfo.tm_mon + 1);

                // 2. Format lại chuỗi thời gian
                char final_time_str[32];
                strftime(final_time_str, sizeof(final_time_str), "%d/%m/%Y %H:%M:%S - OK", &timeinfo);

                // 3. Ghi vào file tháng
                if (Sheet_LogCSV_Dynamic(file_path, final_time_str, &log_entry.user_data) == ESP_OK)
                {
                    ESP_LOGI("LOG_TASK", "Ghi file %s thanh cong: %s", file_path, log_entry.user_data.user_id);
                }
            }
            else
            {
                // ---- MẤT MẠNG / CHƯA CÓ NTP ----
                ESP_LOGW("LOG_TASK", "Chua co thoi gian! Ghi vao HANG DOI OFFLINE.");
                Sheet_LogUnsynced(&log_entry);
            }
        }
    }
}

static void open_web_task(void *pvParameters)
{
    ESP_LOGI("WEB_TASK", ">>> Task bắt đầu chạy...");

    if (web_portal_is_open())
    {
        ESP_LOGI("WEB_TASK", "Đang gọi web_portal_close()...");
        web_portal_close();
        ESP_LOGI("WEB_TASK", "Đã đóng Portal, gửi event UI...");
        app_ui_send_event(UI_EVT_IDLE, NULL, NULL, NULL);
    }
    else
    {
        ESP_LOGI("WEB_TASK", "Đang gọi web_portal_open()...");
        web_portal_open();
        ESP_LOGI("WEB_TASK", "Portal mở xong, đang check IP...");

        char ip_str[32] = "192.168.4.1";

        esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (netif)
        {
            ESP_LOGI("WEB_TASK", "Đã lấy được Netif handle.");
            esp_netif_ip_info_t ip_info;
            if (esp_netif_get_ip_info(netif, &ip_info) == ESP_OK && ip_info.ip.addr != 0)
            {
                esp_ip4addr_ntoa(&ip_info.ip, ip_str, sizeof(ip_str));
                ESP_LOGI("WEB_TASK", "IP lấy được: %s", ip_str);
            }
        }
        else
        {
            ESP_LOGW("WEB_TASK", "Không lấy được Netif handle (Có thể STA chưa init)");
        }

        ESP_LOGI("WEB_TASK", "Gửi event UI_EVT_WEB_ON...");
        app_ui_send_event(UI_EVT_WEB_ON, NULL, NULL, ip_str);
    }

    ESP_LOGI("WEB_TASK", "<<< Task kết thúc, nhả cờ.");
    s_is_web_task_running = false;
    vTaskDelete(NULL);
}

static void cb_btn_long(void)
{
    static uint32_t last_press_time = 0;
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;

    if (s_is_web_task_running)
    {
        if (now - last_press_time > 10000)
        { // Nếu kẹt hơn 10s
            ESP_LOGE("BUTTON", "Task bị treo quá lâu! Ép nhả cờ để chạy lại.");
            s_is_web_task_running = false;
        }
        else
        {
            ESP_LOGW("BUTTON", "Web task is already running! Ignore button.");
            return;
        }
    }

    last_press_time = now;
    s_is_web_task_running = true;
    xTaskCreate(open_web_task, "open_web_task", 8192, NULL, 5, NULL);
}

static void cb_btn_short(void)
{
    app_ui_send_event(UI_EVT_IDLE, NULL, NULL, NULL);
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

// #define CONFIG_PM_ENABLE 1

esp_err_t app_init(void)
{
    ESP_LOGI(TAG, "Booting System...");

    // ========================================================
    // 1. CẤU HÌNH CƠ BẢN (Nguồn & NVS)
    // ========================================================
    // #if CONFIG_PM_ENABLE
    //     esp_pm_config_t pm_config = {
    //         .max_freq_mhz = 240,
    //         .min_freq_mhz = 80,
    //         .light_sleep_enable = false};
    //     ESP_ERROR_CHECK(esp_pm_configure(&pm_config));
    // #endif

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
    Sheet_Init_Folders();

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
    app_button_set_short_press_cb(cb_btn_short);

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