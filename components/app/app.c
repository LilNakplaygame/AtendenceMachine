#include "app.h"
#include <string.h>
#include <strings.h>
#include <time.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_pm.h"
#include "cJSON.h"
#include "nvs_flash.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include <sys/time.h>
#include "esp_netif.h"
#include "lwip/inet.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"

#include "app_defs.h"
#include "app_ui.h"
#include "app_sensors.h"
#include "app_button.h"
#include "wifi_manager.h"
#include "app_mdns.h"
#include "http_client.h"
#include "littlefs_loggers.h"
#include "sync_service.h"
#include "web_portal.h"
#include "time_sync.h"
#include "web_debug.h"
#include <stdio.h>
#include "web_auth.h"
#include "W25Q.h"
#include "Battery.h"

#define BATT_LOW_THRESHOLD_MV 3300
#define BATT_RECOVER_THRESHOLD_MV 3500

static const char *TAG = "APP_MANAGER";

static int s_current_battery_mv = 4000;

int app_get_battery_mv(void)
{
    return s_current_battery_mv;
}

char g_mac_str[13] = {0};

static app_state_t s_current_state = SYS_STATE_BOOTING;
static SemaphoreHandle_t s_state_mutex = NULL;

RTC_NOINIT_ATTR static int s_boot_count;
RTC_NOINIT_ATTR static uint32_t s_rtc_magic;
RTC_NOINIT_ATTR static char s_last_step[64];

#define RTC_MAGIC_VALID 0x5AA5C33C

static esp_reset_reason_t s_last_reset_reason = ESP_RST_UNKNOWN;

QueueHandle_t q_attendance = NULL;
QueueHandle_t q_logging = NULL;

typedef struct
{
    int status;
    char user_id[16];
    char enroll_type[16];
    char message[64];
} enroll_context_t;

typedef struct
{
    char uid[16];
    int64_t timestamp_ms;
} firebase_log_ctx_t;

extern bool app_ui_is_screen_on(void);

static enroll_context_t s_enroll_ctx = {.status = 0};
static SemaphoreHandle_t s_enroll_mutex = NULL;

static void task_attendance(void *arg);
static void task_logging(void *arg);
static void open_web_task(void *pvParameters);
static void cb_btn_long(void);

esp_err_t app_init(void);

const char *get_reset_reason_str(esp_reset_reason_t reason)
{
    switch (reason)
    {
    case ESP_RST_POWERON:
        return "Power On (Cam dien)";
    case ESP_RST_EXT:
        return "External Pin (Nut Reset)";
    case ESP_RST_SW:
        return "Software Reset";
    case ESP_RST_PANIC:
        return "Panic (Crash Code/Loi RAM)";
    case ESP_RST_INT_WDT:
        return "Interrupt Watchdog";
    case ESP_RST_TASK_WDT:
        return "Task Watchdog";
    case ESP_RST_BROWNOUT:
        return "Brownout (Sut ap nguon)";
    default:
        return "Unknown";
    }
}

static void battery_monitor_task(void *arg)
{
    adc_voltage_dev_t battery_adc;
    adc_voltage_init(&battery_adc, ADC_UNIT_1, ADC_CHANNEL_1, ADC_ATTEN_DB_12);

    while (1)
    {
        int raw_mv = adc_voltage_read_mv(&battery_adc);

        if (raw_mv > 0)
        {
            // LƯU Ý: NẾU BẠN CÓ DÙNG ĐIỆN TRỞ CHIA ÁP 2 LẦN Ở MẠCH CỨNG, BẠN PHẢI NHÂN 2 Ở ĐÂY:
            raw_mv = raw_mv * 2;
            s_current_battery_mv = raw_mv;
        }

        app_state_t state = app_get_state();

        // 1. NẾU PIN YẾU -> ĐÓNG BĂNG HỆ THỐNG
        if (s_current_battery_mv > 0 && s_current_battery_mv < BATT_LOW_THRESHOLD_MV)
        {
            if (state != SYS_STATE_LOW_BATTERY)
            {
                ESP_LOGE(TAG, "!!! WARNING: PIN YEU (%d mV) !!! DONG BANG HE THONG", s_current_battery_mv);
                s_current_state = SYS_STATE_LOW_BATTERY; // Ép vào trạng thái Pin Yếu
                app_ui_send_event(UI_EVT_LOW_BATTERY_WARNING, NULL, NULL, "PLEASE RECHARGE");
            }
        }
        // 2. NẾU ĐANG PIN YẾU MÀ CẮM SẠC ĐẦY LÊN LẠI -> PHỤC HỒI HỆ THỐNG
        else if (s_current_battery_mv >= BATT_RECOVER_THRESHOLD_MV)
        {
            if (state == SYS_STATE_LOW_BATTERY)
            {
                ESP_LOGI(TAG, "PIN DA HOI PHUC (%d mV). KHOI DONG LAI HE THONG!", s_current_battery_mv);
                app_set_state(SYS_STATE_IDLE); // Mở khóa hệ thống
                app_ui_send_event(UI_EVT_IDLE, NULL, NULL, "POWER RESTORED");
            }
        }

        vTaskDelay(pdMS_TO_TICKS(10000)); // Cứ 10 giây đo pin 1 lần
    }
}

int app_get_boot_count() { return s_boot_count; }
const char *app_get_last_crash_reason() { return get_reset_reason_str(s_last_reset_reason); }
const char *app_get_last_step() { return s_last_step; }

void app_set_crash_breadcrumb(const char *step_name)
{
    strlcpy(s_last_step, step_name, sizeof(s_last_step));
}

static void clear_boot_count_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(15000));
    if (s_boot_count > 0)
    {
        ESP_LOGI("SAFE_MODE", "He thong on dinh 15s. Reset boot_count ve 0.");
        s_boot_count = 0;
    }
    vTaskDelete(NULL);
}

app_state_t app_get_state(void)
{
    if (s_state_mutex == NULL)
        return SYS_STATE_BOOTING; // Giáp bảo vệ
    app_state_t state;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    state = s_current_state;
    xSemaphoreGive(s_state_mutex);
    return state;
}

bool app_set_state(app_state_t new_state)
{
    if (s_state_mutex == NULL)
        return false; // Giáp bảo vệ
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);

    if (s_current_state == SYS_STATE_SAFE_MODE)
    {
        xSemaphoreGive(s_state_mutex);
        return false;
    }

    if (s_current_state == SYS_STATE_LOW_BATTERY && new_state != SYS_STATE_IDLE)
    {
        ESP_LOGW(TAG, "DANG PIN YEU, TU CHOI CHUYEN TRANG THAI!");
        xSemaphoreGive(s_state_mutex);
        return false;
    }

    if (s_current_state == SYS_STATE_ENROLLING && new_state == SYS_STATE_WEB_ADMIN)
    {
        xSemaphoreGive(s_state_mutex);
        return false;
    }

    ESP_LOGI("STATE_MACHINE", "Chuyen trang thai: %d -> %d", s_current_state, new_state);
    s_current_state = new_state;
    xSemaphoreGive(s_state_mutex);
    return true;
}

int app_get_enroll_status(char *out_msg, size_t max_len)
{
    int current_status = 0;
    if (s_enroll_mutex && xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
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

static void set_enroll_status(int status, const char *msg)
{
    if (s_enroll_mutex && xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
    {
        s_enroll_ctx.status = status;
        if (msg)
            strlcpy(s_enroll_ctx.message, msg, sizeof(s_enroll_ctx.message));
        xSemaphoreGive(s_enroll_mutex);
    }
}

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

    if (strcmp(enroll_type, "card") == 0) // <--- Fix thành "rfid" thay vì "card" cho khớp với web
    {
        app_ui_send_event(UI_EVT_ENROLL_START, current_user.name, current_user.user_id, "Please scan card...");
        esp_err_t err_card = app_sensors_wait_for_card(uid, sizeof(uid));

        if (err_card != ESP_OK)
        {
            app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Card Error / Timeout!");
            return err_card;
        }

        User_Sheet_Object_t check_dup;
        memset(&check_dup, 0, sizeof(check_dup));
        strlcpy(check_dup.card_uid, uid, sizeof(check_dup.card_uid));
        check_dup.finger_uid = 0xFFFF;

        if (Sheet_Search(&check_dup) == ESP_OK)
        {
            ESP_LOGW(TAG, "The %s da duoc su dung boi ID khac!", uid);
            app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Card already in use!");
            return ESP_ERR_INVALID_STATE;
        }
        strlcpy(current_user.card_uid, uid, sizeof(current_user.card_uid));
    }
    else if (strcmp(enroll_type, "finger") == 0)
    {
        if (current_user.finger_uid != 0xFFFF)
        {
            ESP_LOGI(TAG, "ID %s da co van tay (%d), xoa cu de dang ky moi...", current_user.user_id, current_user.finger_uid);
            app_sensors_rollback_finger(current_user.finger_uid);
            current_user.finger_uid = 0xFFFF; // Reset tạm thời
        }

        app_ui_send_event(UI_EVT_ENROLL_START, current_user.name, current_user.user_id, "Please place finger...");
        esp_err_t err_finger = app_sensors_wait_for_finger(&fid);

        if (err_finger != ESP_OK)
        {
            if (err_finger == ESP_ERR_INVALID_STATE)
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Fingerprint exists!");
            }
            else if (err_finger == ESP_ERR_TIMEOUT)
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Timeout!");
            }
            else
            {
                app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Sensor Error!");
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
        app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "SD Card Error!");
        if (strcmp(enroll_type, "finger") == 0 && fid != 0xFFFF)
        {
            app_sensors_rollback_finger(fid);
        }
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "<<< REGISTER DONE SUCCESSFULLY!");
    app_ui_send_event(UI_EVT_ENROLL_SUCCESS, current_user.name, current_user.user_id, "Enrollment Success!");

    return ESP_OK;
}

static void enroll_master_task(void *arg)
{
    app_ui_send_event(UI_EVT_ENROLL_START, "SYSTEM", "MASTER", "Please scan card...");

    char uid[21] = {0};
    if (app_sensors_wait_for_card(uid, sizeof(uid)) == ESP_OK)
    {
        nvs_handle_t h;
        if (nvs_open("storage", NVS_READWRITE, &h) == ESP_OK)
        {
            nvs_set_str(h, "master_card", uid);
            nvs_commit(h);
            nvs_close(h);
            ESP_LOGI(TAG, "Master Card saved to NVS: %s", uid);
            app_ui_send_event(UI_EVT_ENROLL_SUCCESS, "SYSTEM", "MASTER", "Card Saved!");
        }
        else
        {
            app_ui_send_event(UI_EVT_ENROLL_FAIL, "SYSTEM", "MASTER", "NVS Error!");
        }
    }
    else
    {
        app_ui_send_event(UI_EVT_ENROLL_FAIL, "SYSTEM", "MASTER", "Timeout / Error!");
    }

    app_set_state(SYS_STATE_IDLE);
    vTaskDelete(NULL);
}

void app_trigger_enroll_master(void)
{
    if (app_set_state(SYS_STATE_ENROLLING))
    {
        xTaskCreate(enroll_master_task, "enroll_master", 4096, NULL, 5, NULL);
    }
}

static void enroll_async_worker_task(void *pvParameters)
{
    char id[16] = {0};
    char type[16] = {0};

    // 🛡️ Lấy an toàn ID và Loại đăng ký từ s_enroll_ctx ra bằng Mutex bảo vệ
    if (s_enroll_mutex && xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
    {
        strlcpy(id, s_enroll_ctx.user_id, sizeof(id));
        strlcpy(type, s_enroll_ctx.enroll_type, sizeof(type));
        xSemaphoreGive(s_enroll_mutex);
    }

    ESP_LOGI("ENROLL_WORKER", "🚀 Bắt đầu tiến trình quét cảm biến cho ID: %s (Loại: %s)", id, type);

    // Đổi trạng thái hiển thị trên màn hình TFT sang chế độ chuẩn bị quét
    set_enroll_status(1, "Vui lòng chuẩn bị quẹt...");

    // 🎯 GỌI HÀM THỰC THI CHÍNH (Đã có sẵn trong file của bồ)
    esp_err_t err = app_user_enroll(id, type);

    // 💾 Cập nhật kết quả trả về để giao diện Web / Firebase biết đường hiển thị
    if (s_enroll_mutex && xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
    {
        if (err == ESP_OK)
        {
            s_enroll_ctx.status = 2; // 👉 Trạng thái 2: Đăng ký THÀNH CÔNG!
            strlcpy(s_enroll_ctx.message, "Success! Đăng ký hoàn tất.", sizeof(s_enroll_ctx.message));
        }
        else
        {
            s_enroll_ctx.status = 3; // 👉 Trạng thái 3: Đăng ký THẤT BẠI / HẾT GIỜ!
            strlcpy(s_enroll_ctx.message, "Failed! Lỗi cảm biến hoặc hết giờ.", sizeof(s_enroll_ctx.message));
        }
        xSemaphoreGive(s_enroll_mutex);
    }

    // Giữ màn hình thông báo Kết quả khoảng 3 giây cho người dùng kịp nhìn
    vTaskDelay(pdMS_TO_TICKS(3000));

    // 🔄 Giải phóng máy, trả hệ thống về trạng thái IDLE để công nhân tiếp tục chấm công
    app_set_state(SYS_STATE_IDLE);
    app_reset_enroll_status(); // Clear status về 0

    ESP_LOGI("ENROLL_WORKER", "🛑 Hủy task worker đăng ký, giải phóng RAM.");
    vTaskDelete(NULL);
}

void app_trigger_enroll_async(const char *id, const char *type)
{
    if (!app_set_state(SYS_STATE_ENROLLING))
    {
        ESP_LOGE(TAG, "Tu choi Enroll: He thong dang ban!");
        return;
    }

    if (s_enroll_mutex == NULL)
    { // <--- Thêm khiên bảo vệ Mutex
        ESP_LOGE(TAG, "Mutex chua khoi tao! Tu choi enroll.");
        app_set_state(SYS_STATE_IDLE);
        return;
    }

    if (xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
    {
        s_enroll_ctx.status = 1;
        strlcpy(s_enroll_ctx.user_id, id, sizeof(s_enroll_ctx.user_id));
        strlcpy(s_enroll_ctx.enroll_type, type, sizeof(s_enroll_ctx.enroll_type));
        strlcpy(s_enroll_ctx.message, "Đang khởi động cảm biến...", sizeof(s_enroll_ctx.message));
        xSemaphoreGive(s_enroll_mutex);
    }
    xTaskCreate(enroll_async_worker_task, "enroll_worker", 8192, NULL, 5, NULL);
}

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

esp_err_t app_user_edit(User_Sheet_Object_t *updated_user, bool clear_finger, bool clear_card)
{
    User_Sheet_Object_t current_user;
    memset(&current_user, 0, sizeof(User_Sheet_Object_t));
    strlcpy(current_user.user_id, updated_user->user_id, sizeof(current_user.user_id));
    current_user.finger_uid = 0xFFFF;

    if (Sheet_Search(&current_user) != ESP_OK)
        return ESP_ERR_NOT_FOUND;

    // 1. Xử lý Vân tay
    if (clear_finger && current_user.finger_uid != 0xFFFF)
    {
        ESP_LOGI("APP", "Yeu cau xoa van tay ID: %d", current_user.finger_uid);
        app_sensors_rollback_finger(current_user.finger_uid); // Xóa khỏi chip AS608
        updated_user->finger_uid = 0xFFFF;                    // Cập nhật thẻ SD là chưa có vân tay
    }
    else
    {
        updated_user->finger_uid = current_user.finger_uid; // Giữ nguyên
    }

    // 2. Xử lý Thẻ RFID
    if (clear_card)
    {
        ESP_LOGI("APP", "Yeu cau xoa the RFID");
        memset(updated_user->card_uid, 0, sizeof(updated_user->card_uid)); // Xóa thẻ
    }
    else
    {
        memcpy(updated_user->card_uid, current_user.card_uid, sizeof(updated_user->card_uid)); // Giữ nguyên
    }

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

static void task_attendance(void *arg)
{
    ESP_LOGI("APP", "Attendance Brain Started (Core 1)");
    attendance_event_t evt;
    User_Sheet_Object_t user_info;

    while (1)
    {
        if (xQueueReceive(q_attendance, &evt, portMAX_DELAY) == pdPASS)
        {
            if (app_get_state() != SYS_STATE_IDLE)
            {
                ESP_LOGW("APP", "Dang ban (Web/Enroll), bo qua the/van tay nay!");
                continue;
            }
            esp_err_t ret = find_in_db(&evt, &user_info);

            if (ret == ESP_OK)
            {
                if (user_info.is_active == false)
                {
                    ESP_LOGW("APP", "Tu choi: Tai khoan %s dang bi KHOA!", user_info.user_id);
                    app_ui_send_event(UI_EVT_ACCESS_DENIED, user_info.name, user_info.user_id, "Tai khoan bi khoa!");
                }
                else
                {
                    // KIỂM TRA NGÀY ĐẶC BIỆT TRƯỚC
                    time_t now;
                    time(&now);
                    struct tm timeinfo;
                    localtime_r(&now, &timeinfo);

                    struct tm user_dob;
                    time_t dob_time = (time_t)user_info.birthday;
                    localtime_r(&dob_time, &user_dob);

                    int gif_index = -1; // Mặc định không có lễ

                    if (timeinfo.tm_mday == user_dob.tm_mday && (timeinfo.tm_mon + 1) == (user_dob.tm_mon + 1))
                    {
                        gif_index = 0; // Sinh nhật
                    }
                    else if (timeinfo.tm_mday == 20 && (timeinfo.tm_mon + 1) == 11)
                    {
                        gif_index = 1; // 20/11
                    }
                    else if (timeinfo.tm_mday == 20 && (timeinfo.tm_mon + 1) == 10 && !user_info.is_male)
                    {
                        gif_index = 2; // 20/10
                    }
                    else if (timeinfo.tm_mday == 8 && (timeinfo.tm_mon + 1) == 3 && !user_info.is_male)
                    {
                        gif_index = 3; // 8/3
                    }

                    // GỬI LỆNH LÊN MÀN HÌNH (Gửi thẳng gif_index qua cmd.msg)
                    char msg_buf[16];
                    if (gif_index != -1)
                    {
                        snprintf(msg_buf, sizeof(msg_buf), "HOLI:%d", gif_index);
                        app_ui_send_event(UI_EVT_ACCESS_GRANTED, user_info.name, user_info.user_id, msg_buf);
                    }
                    else
                    {
                        app_ui_send_event(UI_EVT_ACCESS_GRANTED, user_info.name, user_info.user_id, "Welcome!");
                    }

                    // GHI LOG OFFLINE/ONLINE... (Giữ nguyên phần log_entry của bạn ở đây)
                    log_msg_t log_entry;
                    memset(&log_entry, 0, sizeof(log_msg_t));
                    log_entry.is_cmd_sync_offline = false;
                    log_entry.user_data = user_info;
                    log_entry.scan_uptime_us = evt.scan_uptime_us;
                    log_entry.is_time_synced = sync_service_is_time_valid();
                    xQueueSend(q_logging, &log_entry, pdMS_TO_TICKS(200));
                }
            }
            else if (ret == ESP_ERR_NOT_FOUND || ret == ESP_FAIL)
            {
                app_ui_send_event(UI_EVT_ACCESS_DENIED, NULL, NULL, "Access Denied!");
            }
            else
            {
                vTaskDelay(pdMS_TO_TICKS(2000));
            }
        }
    }
}

static time_t calc_real_time_from_uptime(uint64_t event_uptime_us)
{
    struct timeval tv_now;
    gettimeofday(&tv_now, NULL);
    uint64_t current_uptime_us = esp_timer_get_time();

    if (current_uptime_us < event_uptime_us)
        return tv_now.tv_sec;

    uint64_t diff_sec = (current_uptime_us - event_uptime_us) / 1000000ULL;
    return tv_now.tv_sec - diff_sec;
}

static void process_offline_sync_task(void *arg)
{
    ESP_LOGI("OFFLINE_SYNC", "Bat dau xu ly du lieu Offline xuong the SD...");

    FILE *f = fopen("/sdcard/sheets/unsync.bin", "rb");
    if (!f)
    {
        vTaskDelete(NULL);
        return;
    }

    log_msg_t entry;
    int count = 0;

    while (fread(&entry, sizeof(log_msg_t), 1, f) == 1)
    {
        time_t real_time = calc_real_time_from_uptime(entry.scan_uptime_us);
        struct tm timeinfo;
        localtime_r(&real_time, &timeinfo);
        char file_path[32];
        snprintf(file_path, sizeof(file_path), "L_%02d%02d.csv", (timeinfo.tm_year % 100), timeinfo.tm_mon + 1);
        char final_time_str[32];
        strftime(final_time_str, sizeof(final_time_str), "%d/%m/%Y %H:%M:%S - OK", &timeinfo);

        // Chỉ lưu vào Thẻ SD (Đã bỏ Firebase)
        Sheet_LogCSV_Dynamic(file_path, final_time_str, &entry.user_data);
        count++;
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    fclose(f);
    Sheet_ClearUnsynced();
    ESP_LOGI("OFFLINE_SYNC", ">>> DA GHI THANH CONG %d BAN GHI OFFLINE VAO SD CARD! <<<", count);

    vTaskDelete(NULL);
}

static void task_logging(void *arg)
{
    ESP_LOGI("LOG_TASK", "Task Logging (Only SD Card) Started");
    log_msg_t log_entry;

    while (1)
    {
        if (xQueueReceive(q_logging, &log_entry, portMAX_DELAY) == pdPASS)
        {
            if (log_entry.is_cmd_sync_offline)
            {
                xTaskCreate(process_offline_sync_task, "offline_sync", 4096, NULL, 4, NULL);
                continue;
            }

            if (log_entry.is_time_synced)
            {
                time_t real_time = calc_real_time_from_uptime(log_entry.scan_uptime_us);
                struct tm timeinfo;
                localtime_r(&real_time, &timeinfo);

                char file_path[32];
                snprintf(file_path, sizeof(file_path), "L_%02d%02d.csv",
                         (timeinfo.tm_year % 100), timeinfo.tm_mon + 1);

                char final_time_str[32];
                strftime(final_time_str, sizeof(final_time_str), "%d/%m/%Y %H:%M:%S", &timeinfo);

                // Ghi vào thẻ SD
                Sheet_LogCSV_Dynamic(file_path, final_time_str, &log_entry.user_data);
                ESP_LOGI("LOG_TASK", "Da luu diem danh: %s", log_entry.user_data.name);
            }
            else
            {
                ESP_LOGW("LOG_TASK", "Chua co gio thuc! Ghi tam vao OFFLINE BIN.");
                Sheet_LogUnsynced(&log_entry);
            }
        }
    }
}
static void open_web_task(void *pvParameters)
{
    app_state_t state = app_get_state();

    if (state == SYS_STATE_IDLE)
    {
        ESP_LOGI("WEB_TASK", "Đang đóng Portal...");
        web_portal_close();
        app_ui_send_event(UI_EVT_IDLE, NULL, NULL, NULL);
    }
    else if (state == SYS_STATE_WEB_ADMIN)
    {
        ESP_LOGI("WEB_TASK", "Đang mở Portal...");
        web_portal_open();

        char ip_str[32] = "192.168.4.1";
        esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (netif)
        {
            esp_netif_ip_info_t ip_info;
            if (esp_netif_get_ip_info(netif, &ip_info) == ESP_OK && ip_info.ip.addr != 0)
            {
                esp_ip4addr_ntoa(&ip_info.ip, ip_str, sizeof(ip_str));
            }
        }
        app_ui_send_event(UI_EVT_WEB_ON, NULL, NULL, ip_str);
    }

    vTaskDelete(NULL);
}

static void cb_btn_long(void)
{
    app_state_t current = app_get_state();

    if (current == SYS_STATE_WEB_ADMIN)
    {
        if (app_set_state(SYS_STATE_IDLE))
        {
            xTaskCreate(open_web_task, "toggle_web", 8192, NULL, 5, NULL);
        }
    }
    else if (current == SYS_STATE_IDLE)
    {
        if (app_set_state(SYS_STATE_WEB_ADMIN))
        {
            xTaskCreate(open_web_task, "toggle_web", 8192, NULL, 5, NULL);
        }
    }
    else
    {
        ESP_LOGW("BUTTON", "He thong dang ban (State: %d), khong the mo Web!", current);
    }
}

static void cb_btn_short(void)
{
    app_state_t current = app_get_state();

    if (current == SYS_STATE_LOW_BATTERY)
    {
        ESP_LOGW("BUTTON", "Pin yeu, chi hien canh bao roi tat!");
        app_ui_send_event(UI_EVT_LOW_BATTERY_WARNING, NULL, NULL, "Please Recharge!");
        return; // Thoát ngay, không xử lý lệnh mở Web hay đếm click gì cả
    }
    static uint8_t s_click_count = 0;
    static uint32_t s_last_click_tick = 0;

    uint32_t current_tick = xTaskGetTickCount() * portTICK_PERIOD_MS;

    if (current_tick - s_last_click_tick > 2000)
    {
        s_click_count = 0;
    }

    s_click_count++;
    s_last_click_tick = current_tick;

    if (s_click_count >= 5)
    {
        ESP_LOGW("BUTTON", ">>> MASTER CARD REQUIRED TO RESET WEB PASSWORD <<<");

        // 1. Đọc thẻ Master từ NVS
        char saved_master[21] = {0};
        nvs_handle_t h;
        bool has_master = false;
        if (nvs_open("storage", NVS_READONLY, &h) == ESP_OK)
        {
            size_t len = sizeof(saved_master);
            if (nvs_get_str(h, "master_card", saved_master, &len) == ESP_OK)
            {
                has_master = true;
            }
            nvs_close(h);
        }

        if (!has_master)
        {
            ESP_LOGW("BUTTON", "Chua co the Master -> Cho phep Reset truc tiep!");
            web_auth_reset_password();
            app_ui_send_event(UI_EVT_ACCESS_GRANTED, "SYSTEM", "RESET", "Pass Reset OK!");
            s_click_count = 0;
            return;
        }

        if (!app_set_state(SYS_STATE_ENROLLING))
        {
            ESP_LOGE("BUTTON", "May dang ban, khong the Reset luc nay!");
            s_click_count = 0;
            return;
        }

        // 3. Chờ quẹt thẻ
        app_ui_send_event(UI_EVT_ENROLL_START, "SYSTEM", "ADMIN", "Scan Master Card!");
        char scanned_uid[21] = {0};

        if (app_sensors_wait_for_card(scanned_uid, sizeof(scanned_uid)) == ESP_OK)
        {
            // 4. So sánh thẻ
            if (strcmp(scanned_uid, saved_master) == 0)
            {
                web_auth_reset_password();
                app_ui_send_event(UI_EVT_ACCESS_GRANTED, "SYSTEM", "RESET", "Pass Reset OK!");
            }
            else
            {
                app_ui_send_event(UI_EVT_ACCESS_DENIED, "SYSTEM", "ERROR", "Wrong Card!");
            }
        }
        else
        {
            app_ui_send_event(UI_EVT_ENROLL_FAIL, "SYSTEM", "TIMEOUT", "Timeout!");
        }

        app_set_state(SYS_STATE_IDLE);
        s_click_count = 0;
        return;
    }

    if (s_click_count > 1)
    {
        return;
    }

    if (!app_ui_is_screen_on())
    {
        ESP_LOGI("BUTTON", "Man hinh dang tat -> Chi bat sang man hinh!");
        app_ui_send_event(UI_EVT_IDLE, NULL, NULL, NULL);
        return;
    }

    if (current == SYS_STATE_IDLE)
    {
        if (wifi_manager_is_connected() == false)
        {
            app_ui_send_event(UI_EVT_IDLE, NULL, NULL, "No Wi-Fi Connection!");
        }
        else
        {
            // TẠO CHUỖI mDNS ĐỂ HIỆN LÊN MÀN HÌNH
            char mdns_msg[64];
            snprintf(mdns_msg, sizeof(mdns_msg), "Web: attendance-%s.local", g_mac_str + 6);

            // Gửi lên UI hiển thị trong 5 giây
            app_ui_send_event(UI_EVT_IDLE, NULL, NULL, mdns_msg);
        }
    }
    else
    {
        ESP_LOGW("BUTTON", "Máy đang bận xử lý (State: %d), bỏ qua lệnh bấm!", current);
    }
}

void app_reset_enroll_status()
{
    if (s_enroll_mutex && xSemaphoreTake(s_enroll_mutex, portMAX_DELAY))
    {
        s_enroll_ctx.status = 0;
        s_enroll_ctx.message[0] = '\0';
        xSemaphoreGive(s_enroll_mutex);
    }
}

esp_err_t app_init(void)
{
    ESP_LOGI(TAG, "Booting System...");

    s_state_mutex = xSemaphoreCreateMutex();
    s_enroll_mutex = xSemaphoreCreateMutex();

    s_last_reset_reason = esp_reset_reason();
    if (s_last_reset_reason == ESP_RST_POWERON || s_rtc_magic != RTC_MAGIC_VALID)
    {
        s_boot_count = 0;
        s_rtc_magic = RTC_MAGIC_VALID;
        strlcpy(s_last_step, "Vua cam dien", sizeof(s_last_step));
    }
    else
    {
        s_boot_count++;
        ESP_LOGW("SAFE_MODE", "Phat hien Reset bat thuong! Boot count: %d", s_boot_count);
    }

    if (s_boot_count >= 4)
    {
        ESP_LOGE("SAFE_MODE", "!!! BOOTLOOP DETECTED !!! ENTERING SAFE MODE.");
        wifi_manager_init();
        app_mdns_init("Attendance-Device", "attendance-device");
        web_portal_init();
        web_portal_open();
        esp_log_set_vprintf(web_vprintf);
        while (1)
            vTaskDelay(pdMS_TO_TICKS(1000));
        return ESP_OK;
    }
    xTaskCreate(clear_boot_count_task, "clear_boot_task", 2048, NULL, 5, NULL);

    app_set_crash_breadcrumb("Dang khoi tao NVS");
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    app_set_crash_breadcrumb("Dang khoi tao Mang");
    wifi_manager_init();
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);

    uint8_t mac[6];
    esp_wifi_get_mac(WIFI_IF_STA, mac);
    snprintf(g_mac_str, sizeof(g_mac_str), "%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    ESP_LOGI(TAG, ">>> MÃ MAC ĐỊNH DANH MÁY CHẤM CÔNG: %s <<<", g_mac_str);

    app_set_crash_breadcrumb("Dang khoi tao Phan cung");
    data_spi_bus_init();
    W25Q_init();
    SDcard_Init();
    Sheet_Init_Folders();
    Sheet_ClearUnsynced();
    Sheet_DeleteAllUsers();

    q_attendance = xQueueCreate(10, sizeof(attendance_event_t));
    q_logging = xQueueCreate(10, sizeof(log_msg_t));
    app_ui_init();
    app_sensors_init(q_attendance);

    app_button_config_t btn_cfg = {
        .gpio_num = BUTTON_GPIO_NUM,
        .active_level = BUTTON_ACTIVE_LEVEL,
        .debounce_ms = BUTTON_DEBOUNCE_MS,
        .long_press_ms = BUTTON_LONG_PRESS_MS};
    app_button_init(&btn_cfg);
    app_button_set_long_press_cb(cb_btn_long);
    app_button_set_short_press_cb(cb_btn_short);

    app_set_crash_breadcrumb("Dang khoi tao Dich vu Mang");
    char mdns_hostname[32];
    snprintf(mdns_hostname, sizeof(mdns_hostname), "attendance-%s", g_mac_str + 6);
    app_mdns_init(mdns_hostname, mdns_hostname);
    http_client_init();
    http_client_update_url("https://hello-cd86c-default-rtdb.asia-southeast1.firebasedatabase.app");

    sync_service_init();
    sync_service_start();

    web_portal_init();
    esp_log_set_vprintf(web_vprintf);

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

    if (debug_mode == 1)
    {
        xTaskCreate(open_web_task, "open_web_task", 8192, NULL, 5, NULL);
    }

    app_set_crash_breadcrumb("Dang tao Task Attendance & Logging");
    xTaskCreatePinnedToCore(task_attendance, "app_attendance", 4096, NULL, 15, NULL, 0);
    xTaskCreatePinnedToCore(task_logging, "app_logging", 4096, NULL, 5, NULL, 1);
    xTaskCreatePinnedToCore(battery_monitor_task, "battery_monitor", 3072, NULL, 5, NULL, 1);

    ESP_LOGI(TAG, "Application Ready!");
    app_set_crash_breadcrumb("Khoi tao hoan tat. Dang chay Task...");
    app_set_state(SYS_STATE_IDLE);
    app_ui_send_event(UI_EVT_IDLE, NULL, NULL, NULL);

    return ESP_OK;
}