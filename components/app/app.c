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
#include "mbedtls/base64.h"
#include "as608_service.h"
#include "nfc_service.h"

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
#include "http_server.h"
#include <stdio.h>
#include "web_auth.h"
#include "TFT.h"
#include "Battery.h"

#define BATT_LOW_THRESHOLD_MV     3800
#define BATT_RECOVER_THRESHOLD_MV 3825
#define BATT_SAMPLES_COUNT        8
#define BATT_DEBOUNCE_CONFIRM     3
#define BATT_CHARGE_DELTA_MV      25 // Độ tăng áp tối thiểu (+25mV) để nhận diện cắm sạc

static const char *TAG = "APP_MANAGER";

static volatile int s_restore_progress = 0;
static volatile int s_restore_status = 0;

static int s_current_battery_mv = 4000;
static volatile bool s_is_charging = false;

int app_get_battery_mv(void)
{
    return s_current_battery_mv;
}

bool app_is_charging(void)
{
    return s_is_charging;
}

char g_mac_str[13] = {0};

static app_state_t s_current_state = SYS_STATE_BOOTING;
static SemaphoreHandle_t s_state_mutex = NULL;

RTC_NOINIT_ATTR static int s_button_reset_count; // Đếm số lần chọc tăm (Nút EN)
RTC_NOINIT_ATTR static int s_panic_reset_count;  // Đếm số lần máy bị Crash (Lỗi Code)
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

// typedef struct
// {
//     char uid[16];
//     int64_t timestamp_ms;
// } firebase_log_ctx_t;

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

    int low_batt_counter = 0;
    int recover_counter = 0;
    int prev_battery_mv = 0;
    int low_batt_base_mv = 0;

    while (1)
    {
        // 1. Lấy mẫu trung bình chống sụt áp ảo do Wi-Fi/Audio
        int sum_mv = 0;
        int valid_samples = 0;
        for (int i = 0; i < BATT_SAMPLES_COUNT; i++)
        {
            int sample = adc_voltage_read_mv(&battery_adc);
            if (sample > 0)
            {
                sum_mv += (sample * 2);
                valid_samples++;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }

        if (valid_samples > 0)
        {
            s_current_battery_mv = sum_mv / valid_samples;
        }

        int delta_mv = 0;
        if (prev_battery_mv > 0)
        {
            delta_mv = s_current_battery_mv - prev_battery_mv;
        }

        // ===== THEO DÕI RAM & TRẠNG THÁI PIN =====
        uint32_t free_ram = esp_get_free_heap_size();
        uint32_t min_free_ram = esp_get_minimum_free_heap_size();
        ESP_LOGI(TAG, "Battery: %dmV (Delta: %+dmV, Charging: %s) | Free RAM: %lu bytes", 
                 s_current_battery_mv, delta_mv, s_is_charging ? "YES" : "NO", free_ram);
        // =============================================

        // Bộ đếm 60s xóa số lần reset cứu hộ (thay thế task riêng để tiết kiệm RAM và tránh vTaskDelete crash)
        static int s_recovery_timer_sec = 0;
        if (s_recovery_timer_sec < 60)
        {
            s_recovery_timer_sec += 10;
            if (s_recovery_timer_sec >= 60)
            {
                if (s_button_reset_count > 0 || s_panic_reset_count > 0)
                {
                    ESP_LOGI("RECOVERY", "Hệ thống sống sót qua 60s. Xóa bộ đếm cứu hộ về 0.");
                    s_button_reset_count = 0;
                    s_panic_reset_count = 0;
                }
            }
        }

        app_state_t state = app_get_state();

        // 2. Xử lý Logic Pin Yếu & Nhận diện cắm sạc qua độ dốc điện áp (Delta V / Delta t)
        if (s_current_battery_mv > 0 && s_current_battery_mv < BATT_LOW_THRESHOLD_MV)
        {
            if (state != SYS_STATE_LOW_BATTERY)
            {
                recover_counter = 0;
                low_batt_counter++;
                if (low_batt_counter >= BATT_DEBOUNCE_CONFIRM)
                {
                    low_batt_counter = BATT_DEBOUNCE_CONFIRM;
                    ESP_LOGE(TAG, "!!! WARNING: PIN YEU THUC SU (%d mV) !!! DONG BANG HE THONG", s_current_battery_mv);
                    
                    s_is_charging = false;
                    low_batt_base_mv = s_current_battery_mv; // Lưu mốc điện áp sàn khi bắt đầu pin yếu
                    app_set_state(SYS_STATE_LOW_BATTERY);
                    wifi_manager_stop();
                    app_ui_send_event(UI_EVT_LOW_BATTERY_WARNING, NULL, NULL, "PLEASE RECHARGE");
                }
            }
            else
            {
                // Đang trong chế độ Pin Yếu: kiểm tra xem có cắm sạc không
                if (low_batt_base_mv <= 0 || s_current_battery_mv < low_batt_base_mv)
                {
                    low_batt_base_mv = s_current_battery_mv; // Bám sát mức đáy nếu điện áp tiếp tục giảm
                }

                int rise_mv = s_current_battery_mv - low_batt_base_mv;
                // Nếu điện áp tăng >= BATT_CHARGE_DELTA_MV (+25mV) hoặc vượt ngưỡng hồi phục
                if (rise_mv >= BATT_CHARGE_DELTA_MV || s_current_battery_mv >= BATT_RECOVER_THRESHOLD_MV)
                {
                    recover_counter++;
                    ESP_LOGI(TAG, "Phat hien dong sac lam tang ap: rise=%+dmV (%d/%d)", 
                             rise_mv, recover_counter, BATT_DEBOUNCE_CONFIRM);

                    if (recover_counter >= BATT_DEBOUNCE_CONFIRM)
                    {
                        ESP_LOGI(TAG, "PIN HOI PHUC HOAC DA CAM SAC (%d mV, rise: %+d mV). KHOI DONG LAI HE THONG!", 
                                 s_current_battery_mv, rise_mv);
                        s_is_charging = true;
                        low_batt_base_mv = 0;
                        low_batt_counter = 0;
                        recover_counter = 0;

                        wifi_manager_start();
                        app_set_state(SYS_STATE_IDLE);
                        app_ui_send_event(UI_EVT_IDLE, NULL, NULL, "POWER RESTORED");
                    }
                }
                else
                {
                    recover_counter = 0;
                }
            }
        }
        else if (s_current_battery_mv >= BATT_RECOVER_THRESHOLD_MV)
        {
            low_batt_counter = 0;
            if (state == SYS_STATE_LOW_BATTERY)
            {
                recover_counter++;
                if (recover_counter >= BATT_DEBOUNCE_CONFIRM)
                {
                    ESP_LOGI(TAG, "PIN DA HOI PHUC (%d mV). KHOI DONG LAI HE THONG!", s_current_battery_mv);
                    s_is_charging = true;
                    low_batt_base_mv = 0;
                    recover_counter = 0;

                    wifi_manager_start();
                    app_set_state(SYS_STATE_IDLE);
                    app_ui_send_event(UI_EVT_IDLE, NULL, NULL, "POWER RESTORED");
                }
            }
            else
            {
                recover_counter = 0;
                // Nếu đang chạy bình thường mà điện áp tụt đột ngột -> vừa rút sạc
                if (delta_mv <= -30)
                {
                    s_is_charging = false;
                }
                else if (delta_mv >= BATT_CHARGE_DELTA_MV)
                {
                    s_is_charging = true;
                }
            }
        }
        else
        {
            // Nằm trong vùng trễ Hysteresis (Deadband 3800 - 3824mV)
            low_batt_counter = 0;
            if (state == SYS_STATE_LOW_BATTERY && low_batt_base_mv > 0)
            {
                int rise_mv = s_current_battery_mv - low_batt_base_mv;
                if (rise_mv >= BATT_CHARGE_DELTA_MV)
                {
                    recover_counter++;
                    if (recover_counter >= BATT_DEBOUNCE_CONFIRM)
                    {
                        ESP_LOGI(TAG, "SAC DANG VAO TRONG VUNG HYSTERESIS (%d mV, rise: %+d mV)", s_current_battery_mv, rise_mv);
                        s_is_charging = true;
                        low_batt_base_mv = 0;
                        recover_counter = 0;

                        wifi_manager_start();
                        app_set_state(SYS_STATE_IDLE);
                        app_ui_send_event(UI_EVT_IDLE, NULL, NULL, "POWER RESTORED");
                    }
                }
                else
                {
                    recover_counter = 0;
                }
            }
            else
            {
                recover_counter = 0;
            }
        }

        prev_battery_mv = s_current_battery_mv;

        // 3. Chu kỳ thích ứng: Đang pin yếu thì kiểm tra mỗi 2 giây để nhạy với sạc; bình thường thì 10 giây
        if (state == SYS_STATE_LOW_BATTERY)
        {
            vTaskDelay(pdMS_TO_TICKS(2000));
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(10000));
        }
    }
}

int app_get_boot_count() { return s_panic_reset_count; }
const char *app_get_last_crash_reason() { return get_reset_reason_str(s_last_reset_reason); }
const char *app_get_last_step() { return s_last_step; }

void app_set_crash_breadcrumb(const char *step_name)
{
    strlcpy(s_last_step, step_name, sizeof(s_last_step));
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
        app_ui_send_event(UI_EVT_ENROLL_START, current_user.name, current_user.user_id, "");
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
    else if (strcmp(enroll_type, "finger1") == 0 || strcmp(enroll_type, "finger2") == 0)
    {
        bool is_finger_2 = (strcmp(enroll_type, "finger2") == 0);

        // Kiểm tra xóa vân tay cũ nếu nạp đè
        uint16_t old_fid = is_finger_2 ? current_user.finger_uid_2 : current_user.finger_uid;
        if (old_fid != 0xFFFF)
        {
            ESP_LOGI(TAG, "ID %s da co ngón %s (%d), xoa cu de dang ky moi...",
                     current_user.user_id, is_finger_2 ? "2" : "1", old_fid);
            app_sensors_rollback_finger(old_fid);
        }

        app_ui_send_event(UI_EVT_ENROLL_START, current_user.name, current_user.user_id, "");
        esp_err_t err_finger = app_sensors_wait_for_finger(&fid);

        if (err_finger != ESP_OK)
        {
            if (err_finger == ESP_ERR_INVALID_STATE)
                app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Fingerprint exists!");
            else if (err_finger == ESP_ERR_TIMEOUT)
                app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Timeout!");
            else
                app_ui_send_event(UI_EVT_ENROLL_FAIL, current_user.name, current_user.user_id, "Sensor Error!");
            return err_finger;
        }

        // Lưu vào struct
        if (is_finger_2)
        {
            current_user.finger_uid_2 = fid;
        }
        else
        {
            current_user.finger_uid = fid;
        }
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

    as608_service_force_wakeup();
    nfc_service_force_wakeup();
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

esp_err_t app_user_delete_all(void)
{
    Sheet_DeleteAllUsers();
    as608_service_delete_all();
    return ESP_OK;
}

esp_err_t app_user_edit(User_Sheet_Object_t *updated_user, bool clear_f1, bool clear_f2, bool clear_card)
{
    User_Sheet_Object_t current_user;
    memset(&current_user, 0, sizeof(User_Sheet_Object_t));
    strlcpy(current_user.user_id, updated_user->user_id, sizeof(current_user.user_id));
    current_user.finger_uid = 0xFFFF;

    if (Sheet_Search(&current_user) != ESP_OK)
        return ESP_ERR_NOT_FOUND;

    // 1. Xóa ngón 1
    if (clear_f1 && current_user.finger_uid != 0xFFFF)
    {
        app_sensors_rollback_finger(current_user.finger_uid);
        updated_user->finger_uid = 0xFFFF;
    }
    else
    {
        updated_user->finger_uid = current_user.finger_uid;
    }

    // 2. Xóa ngón 2
    if (clear_f2 && current_user.finger_uid_2 != 0xFFFF)
    {
        app_sensors_rollback_finger(current_user.finger_uid_2);
        updated_user->finger_uid_2 = 0xFFFF;
    }
    else
    {
        updated_user->finger_uid_2 = current_user.finger_uid_2;
    }

    // 3. Xử lý Thẻ RFID
    if (clear_card)
        memset(updated_user->card_uid, 0, sizeof(updated_user->card_uid));
    else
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

static void task_attendance(void *arg)
{
    ESP_LOGI("APP", "Attendance Brain Started (Core 1)");
    attendance_event_t evt;
    User_Sheet_Object_t user_info;

    while (1)
    {
        if (xQueueReceive(q_attendance, &evt, portMAX_DELAY) == pdPASS)
        {
            app_state_t cur_state = app_get_state();
            if (cur_state != SYS_STATE_IDLE && cur_state != SYS_STATE_WEB_ADMIN)
            {
                ESP_LOGW("APP", "Dang ban (Enroll), bo qua the/van tay nay!");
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

        char ip_str[32] = "192.168.4.1"; // Mặc định là IP của SoftAP nếu cúp mạng

        // Nếu có mạng công ty, lấy IP thực tế
        if (wifi_manager_is_connected())
        {
            esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
            if (netif)
            {
                esp_netif_ip_info_t ip_info;
                if (esp_netif_get_ip_info(netif, &ip_info) == ESP_OK && ip_info.ip.addr != 0)
                {
                    esp_ip4addr_ntoa(&ip_info.ip, ip_str, sizeof(ip_str));
                }
            }
        }

        // Gửi IP vừa lấy được sang cho Màn hình TFT vẽ
        app_ui_send_event(UI_EVT_WEB_ON, NULL, NULL, ip_str);
    }

    vTaskDelete(NULL);
}

void app_trigger_web_close(void)
{
    app_state_t current = app_get_state();

    if (current == SYS_STATE_WEB_ADMIN)
    {
        ESP_LOGW("APP", "Màn hình Web bị Timeout (Quá 2 phút) -> Tự động đóng Portal để bảo mật!");

        // Đổi trạng thái máy về IDLE
        if (app_set_state(SYS_STATE_IDLE))
        {
            // Kích hoạt Task đóng Web Server (Gọi lại chính hàm open_web_task ở trên)
            xTaskCreate(open_web_task, "close_web_timeout", 8192, NULL, 5, NULL);
        }
    }
}

static void cb_btn_long(void)
{
    app_state_t current = app_get_state();

    if (current == SYS_STATE_LOW_BATTERY)
    {
        app_ui_send_event(UI_EVT_LOW_BATTERY_WARNING, NULL, NULL, "Pin Yeu!");
        return;
    }

    // 1. ĐANG RẢNH RỖI -> NHẤN GIỮ ĐỂ BẬT WEB
    if (current == SYS_STATE_IDLE)
    {
        if (app_set_state(SYS_STATE_WEB_ADMIN))
        {
            if (wifi_manager_is_connected())
            {
                // CÓ WI-FI -> Mở Web qua Wi-Fi công ty
                ESP_LOGI("BUTTON", "Kich hoat Web Server tren Wi-Fi cong ty.");
                xTaskCreate(open_web_task, "open_web", 8192, NULL, 5, NULL);
            }
            else
            {
                // MẤT WI-FI -> Bung SoftAP và Mở Web
                ESP_LOGW("BUTTON", "Mat mang! Kich hoat SoftAP + Web Server.");
                wifi_manager_retain(); // Lệnh bật sóng Wi-Fi từ ESP32
                xTaskCreate(open_web_task, "open_softap", 8192, NULL, 5, NULL);
            }
        }
    }
    // 2. ĐANG BẬT WEB -> NHẤN GIỮ LẦN NỮA ĐỂ TẮT WEB (Tắt thủ công trước 5 phút)
    else if (current == SYS_STATE_WEB_ADMIN)
    {
        ESP_LOGI("BUTTON", "Dong Web Server/SoftAP thu cong.");
        app_trigger_web_close(); // Gọi hàm dọn dẹp Web
    }
}

static void cb_btn_short(void)
{
    app_state_t current = app_get_state();

    if (current == SYS_STATE_LOW_BATTERY)
    {
        app_ui_send_event(UI_EVT_LOW_BATTERY_WARNING, NULL, NULL, "Please Recharge!");
        return;
    }

    // NÚT NHẤN NHẢ GIỜ ĐÂY CHỈ LÀM ĐÚNG 1 VIỆC: Đánh thức màn hình khi nó bị tắt
    // Không hiện mDNS, không làm phiền việc quẹt thẻ.
    if (!app_ui_is_screen_on())
    {
        app_ui_send_event(UI_EVT_IDLE, NULL, NULL, NULL);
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
        s_button_reset_count = 0;
        s_panic_reset_count = 0;
        s_rtc_magic = RTC_MAGIC_VALID;
        strlcpy(s_last_step, "Vua cam dien", sizeof(s_last_step));
        ESP_LOGI("RECOVERY", "Nguồn điện tươi. Các bộ đếm đã được reset về 0.");
    }
    else if (s_last_reset_reason == ESP_RST_EXT)
    {
        s_button_reset_count++;
        s_panic_reset_count = 0; // Đang chọc tăm thì không tính là Lỗi Code
        ESP_LOGW("RECOVERY", "Phát hiện chọc nút RESET (EN). Lần thứ: %d", s_button_reset_count);
    }
    // 3. PHÁT HIỆN LỖI CODE (Panic, Watchdog)
    else if (s_last_reset_reason == ESP_RST_PANIC || s_last_reset_reason == ESP_RST_TASK_WDT)
    {
        s_panic_reset_count++;
        s_button_reset_count = 0; // Đang lỗi Code thì không tính là Chọc tăm
        ESP_LOGE("RECOVERY", "Phát hiện CRASH do Lỗi Code. Lần thứ: %d", s_panic_reset_count);
    }

    if (s_button_reset_count == 1)
    {
        ESP_LOGW("RECOVERY", "⚠️ BỊ CHỌC EN 3 LẦN -> XÓA MẬT KHẨU WEB VỀ MẶC ĐỊNH!");

        // Bắt buộc Init NVS trước khi xóa Password
        nvs_flash_init();
        web_auth_init();
        web_auth_reset_password(); // Chỉ xóa duy nhất Mật Khẩu Web

        TFT_Init();
        TFT_FillScreen(TFT_GREEN); // Màn hình XANH LÁ
        TFT_PrintCentered(100, "PASSWORD RESET!", Font_16x26, TFT_BLACK, TFT_GREEN);
        TFT_PrintCentered(140, "Password: Default", Font_11x18, TFT_WHITE, TFT_GREEN);

        vTaskDelay(pdMS_TO_TICKS(3000)); // Dừng 3 giây cho sếp nhìn

        // Đã khắc phục xong, xóa bộ đếm, tiếp tục khởi động bình thường
        s_button_reset_count = 0;
    }

    if (s_panic_reset_count >= 5)
    {
        ESP_LOGE("RECOVERY", "⚠️ CRASH LIÊN TỤC 5 LẦN -> VÀO CHẾ ĐỘ SAFE MODE (CHỜ NẠP OTA)!");

        TFT_Init();
        TFT_FillScreen(TFT_RED); // Màn hình ĐỎ
        TFT_PrintCentered(80, "SAFE MODE!", Font_16x26, TFT_WHITE, TFT_RED);
        TFT_PrintCentered(120, "Connecting WiFi...", Font_11x18, TFT_WHITE, TFT_RED);

        nvs_flash_init(); // Init NVS để bật Wi-Fi
        wifi_manager_init();

        // Chờ kết nối mạng xưởng trong 10 giây
        int wait_cnt = 0;
        while (!wifi_manager_is_connected() && wait_cnt < 10)
        {
            vTaskDelay(pdMS_TO_TICKS(1000));
            wait_cnt++;
        }

        if (wifi_manager_is_connected())
        {
            ESP_LOGI("RECOVERY", "Đã kết nối Wi-Fi Công ty. Nạp OTA từ xa.");
            TFT_PrintCentered(160, "Connected to Network!", Font_11x18, 0xFFE0, 0xF800);

            char ip_str[32] = "Unknown IP";
            esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
            if (netif)
            {
                esp_netif_ip_info_t ip_info;
                if (esp_netif_get_ip_info(netif, &ip_info) == ESP_OK)
                {
                    esp_ip4addr_ntoa(&ip_info.ip, ip_str, sizeof(ip_str));
                }
            }
            TFT_PrintCentered(200, ip_str, Font_11x18, 0xFFE0, 0xF800);
        }
        else
        {
            ESP_LOGW("RECOVERY", "Mất Wi-Fi -> Bật SoftAP (192.168.4.1)");
            TFT_PrintCentered(160, "No Wi-Fi -> Opened SoftAP", Font_11x18, 0xFFE0, 0xF800);
            TFT_PrintCentered(200, "IP: 192.168.4.1", Font_11x18, 0xFFE0, 0xF800);
            wifi_manager_retain(); // Kích hoạt sóng SoftAP
        }

        web_portal_init();                // Bật Timer Portal
        start_webserver();                // Ép bật Web Server để nhận OTA
        app_mdns_advertise_web(80);
        esp_log_set_vprintf(web_vprintf); // Chuyển log lên Web

        // Chặn luồng: Nằm im ở đây chờ nạp OTA, máy không chạy bất cứ task nào khác để tránh Crash lại.
        while (1)
        {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }

    app_set_crash_breadcrumb("Dang khoi tao NVS");
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // BƯỚC 1: KHỞI TẠO BUS SPI VÀ THẺ NHỚ TRƯỚC (Bắt buộc vì TFT và Audio cần dùng)
    app_set_crash_breadcrumb("Dang khoi tao Phan cung SPI/SD");
    data_spi_bus_init();
    SDcard_Init();
    Sheet_Init_Folders();

    // BƯỚC 2: KHỞI TẠO QUEUE VÀ GIAO DIỆN MÀN HÌNH (Lắng nghe sự kiện)
    app_set_crash_breadcrumb("Dang khoi tao Màn hình & Queue");
    q_attendance = xQueueCreate(10, sizeof(attendance_event_t));
    q_logging = xQueueCreate(10, sizeof(log_msg_t));
    app_ui_init(); // Khởi tạo TFT & Mở khóa Audio

    // BƯỚC 3: KHỞI TẠO CÁC CẢM BIẾN (Vân tay, RFID)
    app_sensors_init(q_attendance);

    // BƯỚC 4: KHỞI TẠO CÁC NÚT BẤM
    app_button_config_t btn_cfg = {
        .gpio_num = BUTTON_GPIO_NUM,
        .active_level = BUTTON_ACTIVE_LEVEL,
        .debounce_ms = BUTTON_DEBOUNCE_MS,
        .long_press_ms = BUTTON_LONG_PRESS_MS};
    app_button_init(&btn_cfg);
    app_button_set_long_press_cb(cb_btn_long);
    app_button_set_short_press_cb(cb_btn_short);

    // BƯỚC 5: KHỞI TẠO WI-FI (Phát tín hiệu kết nối - LUÔN GỌI SAU CÙNG)
    app_set_crash_breadcrumb("Dang khoi tao Mang Wi-Fi");

    esp_pm_config_t pm_config = {
        .max_freq_mhz = 240,
        .min_freq_mhz = 40,
        .light_sleep_enable = false
    };
    esp_pm_configure(&pm_config);

    wifi_manager_init();
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);

    uint8_t mac[6];
    esp_wifi_get_mac(WIFI_IF_STA, mac);
    snprintf(g_mac_str, sizeof(g_mac_str), "%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    ESP_LOGI(TAG, ">>> MÃ MAC ĐỊNH DANH MÁY CHẤM CÔNG: %s <<<", g_mac_str);

    char mdns_hostname[32];
    snprintf(mdns_hostname, sizeof(mdns_hostname), "attendance-%s", g_mac_str + 6);
    app_mdns_init(mdns_hostname, mdns_hostname);

    sync_service_init();
    sync_service_start();

    web_portal_init();
    esp_log_set_vprintf(web_vprintf);

    uint8_t debug_mode = 0;
    nvs_handle_t my_handle;
    if (nvs_open("storage", NVS_READWRITE, &my_handle) == ESP_OK)
    {
        nvs_get_u8(my_handle, "web_mode", &debug_mode);
        if (debug_mode == 1)
        {
            nvs_set_u8(my_handle, "web_mode", 0);
            nvs_commit(my_handle);
            ESP_LOGI(TAG, "Đã quét thấy cờ web_mode=1 -> Bật Web Server & Đặt lại cờ về 0.");
        }
        nvs_close(my_handle);
    }

    app_set_crash_breadcrumb("Dang tao Task Attendance & Logging");
    xTaskCreatePinnedToCore(task_attendance, "app_attendance", 4096, NULL, 15, NULL, 0);
    xTaskCreatePinnedToCore(task_logging, "app_logging", 4096, NULL, 5, NULL, 1);
    xTaskCreatePinnedToCore(battery_monitor_task, "battery_monitor", 3072, NULL, 5, NULL, 1);

    ESP_LOGI(TAG, "Application Ready!");
    app_set_crash_breadcrumb("Khoi tao hoan tat. Dang chay Task...");
    
    if (debug_mode == 1)
    {
        app_set_state(SYS_STATE_WEB_ADMIN);
        xTaskCreate(open_web_task, "open_web_task", 8192, NULL, 5, NULL);
    }
    else
    {
        app_set_state(SYS_STATE_IDLE);
        app_ui_send_event(UI_EVT_IDLE, NULL, NULL, NULL);
    }

    return ESP_OK;
}

void app_get_restore_status(int *status, int *progress)
{
    *status = s_restore_status;
    *progress = s_restore_progress;
}

esp_err_t app_backup_export_stream(httpd_req_t *req)
{
    // Đảm bảo hệ thống không bận
    if (app_get_state() == SYS_STATE_ENROLLING ||
        app_get_state() == SYS_STATE_RESTORING ||
        app_get_state() == SYS_STATE_BACKUP)
    {
        ESP_LOGW("BACKUP", "Tu choi Backup: He thong dang ban!");
        return ESP_FAIL;
    }

    // Chuyển sang trạng thái BACKUP để task_finger tạm dừng quét, tránh xung đột bus UART
    if (!app_set_state(SYS_STATE_BACKUP))
    {
        ESP_LOGE("BACKUP", "Khong the chuyen sang SYS_STATE_BACKUP!");
        return ESP_FAIL;
    }

    uint32_t current_idx = 0;
    uint16_t actual_count = 0;
    User_Sheet_Object_t users[5]; // Đọc từng chunk 5 người

    // GIẢI PHÁP STACK OVERFLOW: Đẩy các mảng bự lên Heap bằng malloc
    uint8_t *fp_data = (uint8_t *)malloc(1024); // Đủ chứa 2 char files
    unsigned char *base64_buf = (unsigned char *)malloc(1500);
    char *line_buf = (char *)malloc(3000); // Tăng lên 3KB cho chắc ăn

    // Kiểm tra xem malloc có thành công không
    if (!fp_data || !base64_buf || !line_buf)
    {
        ESP_LOGE("BACKUP", "Het RAM! Khong the cap phat Heap.");
        if (fp_data)
            free(fp_data);
        if (base64_buf)
            free(base64_buf);
        if (line_buf)
            free(line_buf);
        app_set_state(SYS_STATE_IDLE);
        return ESP_ERR_NO_MEM;
    }

    size_t olen;

    while (Sheet_List_GetChunk(current_idx, 5, users, &actual_count) == ESP_OK && actual_count > 0)
    {
        for (int i = 0; i < actual_count; i++)
        {
            cJSON *root = cJSON_CreateObject();
            cJSON_AddStringToObject(root, "id", users[i].user_id);
            cJSON_AddStringToObject(root, "name", users[i].name);
            cJSON_AddStringToObject(root, "dept", users[i].department);
            cJSON_AddNumberToObject(root, "dob", (double)users[i].birthday);
            cJSON_AddBoolToObject(root, "male", users[i].is_male);
            cJSON_AddBoolToObject(root, "active", users[i].is_active);
            cJSON_AddStringToObject(root, "card", users[i].card_uid);

            // ==========================================
            // XỬ LÝ NGÓN 1
            // ==========================================
            if (users[i].finger_uid != 0xFFFF)
            {
                memset(fp_data, 0, 1024);
                memset(base64_buf, 0, 1500);
                
                char fp_path[64];
                snprintf(fp_path, sizeof(fp_path), "/sdcard/sheets/fp/%d.bin", users[i].finger_uid);
                FILE *f = fopen(fp_path, "rb");
                if (f)
                {
                    size_t read_bytes = fread(fp_data, 1, 1024, f);
                    fclose(f);
                    
                    if (read_bytes > 0)
                    {
                        if (mbedtls_base64_encode(base64_buf, 1500, &olen, fp_data, read_bytes) == 0)
                        {
                            base64_buf[olen] = '\0';
                            cJSON_AddStringToObject(root, "f1", (char *)base64_buf);
                            ESP_LOGI("BACKUP", "Backup thanh cong ngon 1 cua ID: %s (FID: %d, %d bytes)",
                                     users[i].user_id, users[i].finger_uid, (int)read_bytes);
                        }
                        else
                        {
                            ESP_LOGE("BACKUP", "Loi Base64 Encode ngon 1 cua ID: %s", users[i].user_id);
                        }
                    }
                }
                else
                {
                    ESP_LOGE("BACKUP", "Khong tim thay file backup ngon 1 cua ID: %s (FID: %d)",
                             users[i].user_id, users[i].finger_uid);
                }
            }

            // ==========================================
            // XỬ LÝ NGÓN 2
            // ==========================================
            if (users[i].finger_uid_2 != 0xFFFF)
            {
                memset(fp_data, 0, 1024);
                memset(base64_buf, 0, 1500);
                
                char fp_path[64];
                snprintf(fp_path, sizeof(fp_path), "/sdcard/sheets/fp/%d.bin", users[i].finger_uid_2);
                FILE *f = fopen(fp_path, "rb");
                if (f)
                {
                    size_t read_bytes = fread(fp_data, 1, 1024, f);
                    fclose(f);
                    
                    if (read_bytes > 0)
                    {
                        if (mbedtls_base64_encode(base64_buf, 1500, &olen, fp_data, read_bytes) == 0)
                        {
                            base64_buf[olen] = '\0';
                            cJSON_AddStringToObject(root, "f2", (char *)base64_buf);
                            ESP_LOGI("BACKUP", "Backup thanh cong ngon 2 cua ID: %s (FID: %d, %d bytes)",
                                     users[i].user_id, users[i].finger_uid_2, (int)read_bytes);
                        }
                        else
                        {
                            ESP_LOGE("BACKUP", "Loi Base64 Encode ngon 2 cua ID: %s", users[i].user_id);
                        }
                    }
                }
                else
                {
                    ESP_LOGE("BACKUP", "Khong tim thay file backup ngon 2 cua ID: %s (FID: %d)",
                             users[i].user_id, users[i].finger_uid_2);
                }
            }

            char *json_str = cJSON_PrintUnformatted(root);
            snprintf(line_buf, 3000, "%s\n", json_str);

            httpd_resp_send_chunk(req, line_buf, strlen(line_buf));

            free(json_str);
            cJSON_Delete(root);
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        current_idx += actual_count;
    }

    httpd_resp_send_chunk(req, NULL, 0);

    // DỌN DẸP HEAP TRƯỚC KHI THOÁT
    free(fp_data);
    free(base64_buf);
    free(line_buf);

    // Trả lại trạng thái IDLE
    app_set_state(SYS_STATE_IDLE);

    return ESP_OK;
}

static void restore_worker_task(void *arg)
{
    ESP_LOGW(TAG, "BAT DAU RESTORE - KIEM TRA FILE BACKUP TRUOC KHI XOA TRANG...");

    FILE *f = fopen("/sdcard/restore.tmp", "r");
    if (!f)
    {
        s_restore_status = 3;
        app_set_state(SYS_STATE_IDLE);
        app_ui_send_event(UI_EVT_ENROLL_FAIL, "SYSTEM", "RESTORE", "SD Card Error");
        vTaskDelete(NULL);
        return;
    }

    // 2. Đếm dòng tính % và kiểm tra tính hợp lệ của file trước khi xóa trắng
    int total_lines = 0;
    char *line = malloc(4096);
    if (!line)
    {
        fclose(f);
        s_restore_status = 3;
        app_set_state(SYS_STATE_IDLE);
        vTaskDelete(NULL);
        return;
    }

    int loop_cnt = 0;
    while (fgets(line, 4096, f))
    {
        if (strlen(line) > 10)
            total_lines++;
            
        if (++loop_cnt % 50 == 0) 
            vTaskDelay(pdMS_TO_TICKS(10)); // Tránh Task Watchdog
    }

    if (total_lines == 0)
    {
        ESP_LOGE(TAG, "File Restore rong hoac loi format! Huy bo de tranh xoa trang he thong.");
        free(line);
        fclose(f);
        unlink("/sdcard/restore.tmp");
        s_restore_status = 3;
        app_set_state(SYS_STATE_IDLE);
        app_ui_send_event(UI_EVT_ENROLL_FAIL, "SYSTEM", "RESTORE", "Empty File!");
        vTaskDelete(NULL);
        return;
    }

    fseek(f, 0, SEEK_SET);

    // Khóa Màn hình TFT (Hiện chữ Đang Restore)
    app_ui_send_event(UI_EVT_ENROLL_PROCESSING, "SYSTEM", "RESTORE", "Restoring Data...");

    // 1. FACTORY RESET (Chỉ xóa khi file thực sự có dữ liệu hợp lệ)
    Sheet_DeleteAllUsers();
    as608_service_delete_all();

    int current_line = 0;
    // Dùng heap thay vì stack để tránh Stack Overflow
    uint8_t *fp_data = malloc(1024);
    if (!fp_data) {
        fclose(f);
        s_restore_status = 3;
        app_set_state(SYS_STATE_IDLE);
        vTaskDelete(NULL);
        return;
    }

    // 3. Tiến hành nạp
    while (fgets(line, 4096, f))
    {
        cJSON *root = cJSON_Parse(line);
        if (!root)
            continue;

        current_line++;
        s_restore_progress = (current_line * 100) / total_lines;

        User_Sheet_Object_t u;
        memset(&u, 0, sizeof(User_Sheet_Object_t));
        u.finger_uid = 0xFFFF;
        u.finger_uid_2 = 0xFFFF;

        cJSON *item;
        if ((item = cJSON_GetObjectItem(root, "id")))
            strlcpy(u.user_id, item->valuestring, sizeof(u.user_id));
        if ((item = cJSON_GetObjectItem(root, "name")))
            strlcpy(u.name, item->valuestring, sizeof(u.name));
        if ((item = cJSON_GetObjectItem(root, "dept")))
            strlcpy(u.department, item->valuestring, sizeof(u.department));
        if ((item = cJSON_GetObjectItem(root, "dob")))
            u.birthday = item->valuedouble;
        if ((item = cJSON_GetObjectItem(root, "male")))
            u.is_male = cJSON_IsTrue(item);
        if ((item = cJSON_GetObjectItem(root, "active")))
            u.is_active = cJSON_IsTrue(item);
        if ((item = cJSON_GetObjectItem(root, "card")))
            strlcpy(u.card_uid, item->valuestring, sizeof(u.card_uid));

        // Nạp vân tay 1
        if ((item = cJSON_GetObjectItem(root, "f1")) && cJSON_IsString(item) && strlen(item->valuestring) > 0)
        {
            size_t olen = 0; // PHẢI khởi tạo về 0 trước mỗi lần decode
            if (mbedtls_base64_decode(fp_data, 1024, &olen, (const unsigned char *)item->valuestring, strlen(item->valuestring)) == 0)
            {
                if (olen > 0 && olen % 2 == 0) // Valid length
                {
                    uint16_t saved_id = 0xFFFF;
                    if (as608_get_next_free_id(&saved_id) == ESP_OK)
                    {
                        uint16_t restore_len = (olen > 1024) ? 1024 : olen;
                        if (as608_service_restore_template(saved_id, fp_data, restore_len) == ESP_OK)
                        {
                            u.finger_uid = saved_id;
                            ESP_LOGI(TAG, "Restore thanh cong f1 cho ID %s -> FID: %d (len=%d)", u.user_id, saved_id, restore_len);

                            // Lưu lại char file xuống thẻ nhớ cho lần backup sau
                            char fp_path[64];
                            snprintf(fp_path, sizeof(fp_path), "/sdcard/sheets/fp/%d.bin", saved_id);
                            FILE *f_fp = fopen(fp_path, "wb");
                            if (f_fp)
                            {
                                fwrite(fp_data, 1, restore_len, f_fp);
                                fclose(f_fp);
                            }
                        }
                        else
                        {
                            ESP_LOGE(TAG, "Restore AS608 that bai ngon 1 cho ID %s", u.user_id);
                        }
                    }
                }
                else
                {
                    ESP_LOGW(TAG, "Du lieu f1 ID %s khong hop le (chi %d bytes)!", u.user_id, (int)olen);
                }
            }
        }

        // Nạp vân tay 2
        if ((item = cJSON_GetObjectItem(root, "f2")) && cJSON_IsString(item) && strlen(item->valuestring) > 0)
        {
            size_t olen = 0; // PHẢI khởi tạo về 0 trước mỗi lần decode
            if (mbedtls_base64_decode(fp_data, 1024, &olen, (const unsigned char *)item->valuestring, strlen(item->valuestring)) == 0)
            {
                if (olen > 0 && olen % 2 == 0)
                {
                    uint16_t saved_id = 0xFFFF;
                    if (as608_get_next_free_id(&saved_id) == ESP_OK)
                    {
                        uint16_t restore_len = (olen > 1024) ? 1024 : olen;
                        if (as608_service_restore_template(saved_id, fp_data, restore_len) == ESP_OK)
                        {
                            u.finger_uid_2 = saved_id;
                            ESP_LOGI(TAG, "Restore thanh cong f2 cho ID %s -> FID: %d (len=%d)", u.user_id, saved_id, restore_len);

                            // Lưu lại char file xuống thẻ nhớ cho lần backup sau
                            char fp_path[64];
                            snprintf(fp_path, sizeof(fp_path), "/sdcard/sheets/fp/%d.bin", saved_id);
                            FILE *f_fp = fopen(fp_path, "wb");
                            if (f_fp)
                            {
                                fwrite(fp_data, 1, restore_len, f_fp);
                                fclose(f_fp);
                            }
                        }
                        else
                        {
                            ESP_LOGE(TAG, "Restore AS608 that bai ngon 2 cho ID %s", u.user_id);
                        }
                    }
                }
                else
                {
                    ESP_LOGW(TAG, "Du lieu f2 ID %s khong hop le (chi %d bytes)!", u.user_id, (int)olen);
                }
            }
        }

        Sheet_Enroll(&u); // Lưu vào thẻ SD
        cJSON_Delete(root);
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    free(line);
    free(fp_data);
    fclose(f);
    unlink("/sdcard/restore.tmp"); // Dọn rác

    s_restore_status = 2; // HOÀN THÀNH
    ESP_LOGI(TAG, "RESTORE HOAN TAT!");

    // Mở khóa hệ thống
    app_set_state(SYS_STATE_IDLE);
    app_ui_send_event(UI_EVT_ENROLL_SUCCESS, "SYSTEM", "RESTORE", "Restore Success!");

    vTaskDelete(NULL);
}

esp_err_t app_trigger_restore(void)
{
    // Cố gắng đổi State Machine sang RESTORING để chặn điểm danh và quẹt thẻ
    if (!app_set_state(SYS_STATE_RESTORING))
    {
        ESP_LOGE(TAG, "Hệ thống đang bận, từ chối Restore!");
        return ESP_FAIL;
    }

    s_restore_status = 1; // Đang chạy
    s_restore_progress = 0;

    xTaskCreatePinnedToCore(restore_worker_task, "restore_worker", 8192, NULL, 5, NULL, 1);
    return ESP_OK;
}