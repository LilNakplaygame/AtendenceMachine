#include "app_ui.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "TFT.h"
#include "audio.h"
#include "sync_service.h"
#include <time.h>
#include "Battery.h"

static const char *TAG = "UI_MODULE";

// ==========================================
// THÔNG SỐ CẤU HÌNH UI (Chỉnh sửa tại đây)
// ==========================================
#define MSG_TIMEOUT_MS 3000    // Hết 3s báo kết quả thì về màn hình chính
#define SLEEP_TIMEOUT_MS 30000 // Hết 30s không ai xài thì tắt màn hình
#define CLOCK_UPDATE_MS 10000  // Update phút đồng hồ mỗi 10s

// BẢNG MÀU THIẾT KẾ (Mã màu chuẩn RGB565)
#define COLOR_BG_MAIN TFT_WHITE // Xanh Sky Blue (Nhẹ nhàng, thanh lịch)
#define COLOR_TOP_BAR 0x001F    // Trắng (Tạo điểm nhấn mạnh ở trên)
#define COLOR_BOT_BAR 0x5D1C    // Xanh Cornflower (Đậm hơn nền một chút để cân bằng)
#define COLOR_BG_ENROLL 0x2104  // Xám đen (Màn hình cài đặt)
#define COLOR_BG_WEB 0xCE79     // Xanh dương nhạt (Màn hình Web)
#define COLOR_NAVY 0x000F       // Màu Navy (Dùng cho text trên nền sáng)
#define COLOR_TEXT_CLOCK TFT_CYAN

static QueueHandle_t QueuetoTFT = NULL;
static QueueHandle_t QueuetoSpeaker = NULL;
static TaskHandle_t TFT_task_handle = NULL;
static TaskHandle_t audio_task_handle = NULL;

// ==========================================
// 1. API GỬI SỰ KIỆN TỪ MODULE KHÁC
// ==========================================
void app_ui_send_event(ui_event_t event, const char *user_name, const char *user_id, const char *msg)
{
    if (!QueuetoTFT)
        return;
    ui_cmd_t cmd;
    memset(&cmd, 0, sizeof(ui_cmd_t));
    cmd.event = event;
    if (user_name)
        strlcpy(cmd.user_name, user_name, sizeof(cmd.user_name));
    if (user_id)
        strlcpy(cmd.user_id, user_id, sizeof(cmd.user_id));
    if (msg)
        strlcpy(cmd.msg, msg, sizeof(cmd.msg));

    // Ném lệnh vào Queue, hệ điều hành sẽ lo phần còn lại
    xQueueSend(QueuetoTFT, &cmd, 0);
}

// ==========================================
// 2. TASK ÂM THANH (Chạy song song)
// ==========================================
static void audio_task(void *pvParameters)
{
    char audio_path[64];
    while (1)
    {
        if (xQueueReceive(QueuetoSpeaker, audio_path, portMAX_DELAY))
        {
            if (strlen(audio_path) > 0)
            {
                Speaker_Speak(audio_path);
            }
        }
    }
}

// ==========================================
// 3. THƯ VIỆN VẼ GIAO DIỆN (UI COMPONENTS)
// ==========================================

// Màn hình khởi động
static void ui_draw_booting(void)
{
    TFT_FillScreen(TFT_BLACK);
    TFT_PrintCentered(100, "SYSTEM BOOTING...", Font_16x26, TFT_WHITE, TFT_BLACK);
    TFT_PrintCentered(140, "Please wait", Font_11x18, TFT_DARKGREY, TFT_BLACK);
}

// Màn hình chờ (IDLE) - Phong cách Dark Mode sang trọng
static void ui_draw_idle_screen(void)
{
    TFT_FillScreen(COLOR_BG_MAIN);
    // Thanh tiêu đề UIT
    TFT_FillRectangle(0, 0, 320, 40, COLOR_TOP_BAR);
    TFT_PrintCentered(6, "UIT ATTENDANCE SYSTEM", Font_11x18, TFT_WHITE, COLOR_TOP_BAR);
    // Thanh hướng dẫn
    TFT_FillRectangle(0, 210, 320, 30, COLOR_BOT_BAR);
    TFT_PrintCentered(216, "PLEASE SCAN YOUR CARD/FINGERPRINT", Font_11x18, TFT_WHITE, COLOR_BOT_BAR);
}

// Cập nhật Đồng hồ (Chỉ vẽ đè phần giữa)
static void ui_update_clock(void)
{
    char time_str[16], date_str[32];
    time_t now;
    time(&now);
    struct tm timeinfo;
    localtime_r(&now, &timeinfo);
    strftime(time_str, sizeof(time_str), "%H:%M", &timeinfo);
    strftime(date_str, sizeof(date_str), "%d/%m/%Y", &timeinfo);

    TFT_FillRectangle(0, 60, 320, 140, COLOR_BG_MAIN);
    TFT_PrintCentered(90, time_str, Font_16x26, COLOR_NAVY, COLOR_BG_MAIN);
    TFT_PrintCentered(140, date_str, Font_11x18, COLOR_NAVY, COLOR_BG_MAIN);

    if (!sync_service_is_time_valid())
    {
        TFT_PrintCentered(170, "(!)Time Unsynced", Font_11x18, TFT_RED, COLOR_BG_MAIN);
    }
}

static void ui_draw_popup(const char *id, const char *name, const char *msg, bool is_success)
{
    int32_t BG_COLOR = TFT_WHITE;
    int32_t MSG_COLOR = is_success ? TFT_GREEN : TFT_RED;

    TFT_FillScreen(BG_COLOR);
    TFT_PrintCentered(30, msg, Font_16x26, MSG_COLOR, BG_COLOR);

    // KIỂM TRA CON TRỎ NULL TRƯỚC KHI DÙNG STRLEN
    if (name && strlen(name) > 0)
        TFT_PrintCentered(80, name, Font_16x26, TFT_BLACK, BG_COLOR);

    // KIỂM TRA CON TRỎ NULL TRƯỚC KHI DÙNG STRLEN
    if (id && strlen(id) > 0)
    {
        TFT_WriteString(60, 150, "ID:", Font_11x18, TFT_DARKGREY, BG_COLOR);
        TFT_WriteString(100, 150, id, Font_11x18, TFT_BLACK, BG_COLOR);
    }
}

// Màn hình Cài đặt / Thêm nhân viên
static void ui_draw_enroll_layout(void)
{
    TFT_FillScreen(COLOR_BG_ENROLL);
    TFT_FillRectangle(0, 0, 320, 40, TFT_ORANGE);
    TFT_PrintCentered(10, "ENROLL", Font_11x18, TFT_BLACK, TFT_ORANGE);
}

// Hiệu ứng chuyển bước cài đặt siêu mượt
static void ui_update_enroll_step(const char *step_msg, uint16_t text_color)
{
    TFT_FillRectangle(0, 100, 320, 50, COLOR_BG_ENROLL); // Xoá đúng vùng chữ
    TFT_PrintCentered(110, step_msg, Font_16x26, text_color, COLOR_BG_ENROLL);
}

// Màn hình Quản trị Web Server
static void ui_draw_web_screen(const char *ip_addr)
{
    TFT_FillScreen(COLOR_BG_WEB);
    TFT_FillRectangle(0, 0, 320, 40, TFT_BLUE);
    TFT_PrintCentered(10, "WEB ADMIN MODE", Font_11x18, TFT_WHITE, TFT_BLUE);

    TFT_PrintCentered(80, "Access the browser:", Font_11x18, TFT_BLACK, COLOR_BG_WEB);
    TFT_PrintCentered(110, "attendance-device.local", Font_11x18, TFT_RED, COLOR_BG_WEB);

    TFT_PrintCentered(160, "Or the backup IP:", Font_11x18, TFT_BLACK, COLOR_BG_WEB);
    if (strlen(ip_addr) > 0)
    {
        TFT_PrintCentered(190, ip_addr, Font_16x26, TFT_BLUE, COLOR_BG_WEB);
    }
}

// ==========================================
// 4. BỘ NÃO ĐIỀU PHỐI (STATE MACHINE)
// ==========================================
static void TFT_task(void *pvParameters)
{
    ui_cmd_t cmd;
    ui_event_t current_state = UI_EVT_BOOTING;
    bool is_screen_on = true;
    uint32_t idle_time_counter = 0;

    // Mặc định ngủ mãi chờ sự kiện
    TickType_t wait_time = portMAX_DELAY;

    adc_voltage_dev_t battery_adc;

    // BƯỚC 1: KHỞI TẠO (Chỉ gọi DUẬT NHẤT 1 LẦN trước vòng lặp)
    // Ví dụ: Đo ở ADC_UNIT_1, Kênh 0 (GPIO36 trên ESP32 thường), Dải đo tối đa 12dB
    esp_err_t ret = adc_voltage_init(&battery_adc, ADC_UNIT_1, ADC_CHANNEL_1, ADC_ATTEN_DB_12);

    if (ret != ESP_OK)
    {
        printf("Khởi tạo bộ ADC thất bại!\n");
        return;
    }

    // Lúc vừa cấp điện -> Hiện Booting
    ui_draw_booting();

    while (1)
    {
        int battery_level = adc_voltage_read_mv(&battery_adc);
        if (xQueueReceive(QueuetoTFT, &cmd, wait_time) == pdPASS)
        {
            idle_time_counter = 0; // Đánh thức đồng hồ đếm lùi giấc ngủ

            // Nếu màn hình đang ngủ mà có sự kiện (trừ sự kiện bảo đi ngủ tiếp) -> Bật sáng
            if (!is_screen_on && cmd.event != UI_EVT_SLEEP)
            {
                TFT_Unsleep();
                is_screen_on = true;
            }

            current_state = cmd.event;

            switch (cmd.event)
            {
            // ---- ĐIỂM DANH ----
            case UI_EVT_ACCESS_GRANTED:
                ESP_LOGI(TAG, "Diem danh");
                xQueueSend(QueuetoSpeaker, "/sdcard/AC.wav", 0);
                ui_draw_popup(cmd.user_id, cmd.user_name, "SUCCESS", true);
                wait_time = pdMS_TO_TICKS(MSG_TIMEOUT_MS);
                break;

            case UI_EVT_ACCESS_DENIED:
                xQueueSend(QueuetoSpeaker, "/sdcard/DN.WAV", 0);
                ui_draw_popup(NULL, NULL, "ACCESS DENIED", false);
                // if (strlen(cmd.msg) > 0)
                //     TFT_PrintCentered(120, cmd.msg, Font_11x18, TFT_RED, TFT_WHITE);
                wait_time = pdMS_TO_TICKS(MSG_TIMEOUT_MS);
                break;

            // ---- QUẢN TRỊ WEB ----
            case UI_EVT_WEB_ON:
                // xQueueSend(QueuetoSpeaker, "/sdcard/bat_web.wav", 0);
                ui_draw_web_screen(cmd.msg); // cmd.msg đang chứa IP
                wait_time = portMAX_DELAY;   // Sáng vô hạn để nhìn IP
                break;

            case UI_EVT_WEB_OFF:
                // xQueueSend(QueuetoSpeaker, "/sdcard/tat_web.wav", 0);
                current_state = UI_EVT_IDLE;
                ui_draw_idle_screen();
                ui_update_clock();
                wait_time = pdMS_TO_TICKS(CLOCK_UPDATE_MS);
                break;

            // ---- ĐĂNG KÝ (ENROLL) ----
            case UI_EVT_ENROLL_START:
                xQueueSend(QueuetoSpeaker, "/sdcard/DK.WAV", 0);
                ui_draw_enroll_layout();
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_STEP_1:
            case UI_EVT_ENROLL_STEP_2:
            case UI_EVT_ENROLL_CARD:
                xQueueSend(QueuetoSpeaker, "/sdcard/CARD.WAV", 0);
                ui_update_enroll_step(cmd.msg, TFT_WHITE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_STEP_REMOVE:
                ui_update_enroll_step(cmd.msg, TFT_YELLOW);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_PROCESSING:
                xQueueSend(QueuetoSpeaker, "/sdcard/PROCESS.WAV", 0);
                ui_update_enroll_step("Processing...", TFT_ORANGE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_SUCCESS:
                xQueueSend(QueuetoSpeaker, "/sdcard/SUCCESS.WAV", 0);
                ui_update_enroll_step("SUCCESS", TFT_GREEN);
                wait_time = pdMS_TO_TICKS(MSG_TIMEOUT_MS); // Thành công rồi, cho xem 3s rồi đuổi về
                break;

            case UI_EVT_ENROLL_FAIL:
                xQueueSend(QueuetoSpeaker, "/sdcard/FAIL.WAV", 0);
                ui_update_enroll_step(cmd.msg, TFT_RED);
                wait_time = pdMS_TO_TICKS(MSG_TIMEOUT_MS); // Báo lỗi 3s rồi về
                break;

            // ---- HỆ THỐNG CƠ BẢN ----
            case UI_EVT_IDLE:
                ui_draw_idle_screen();
                ui_update_clock();
                wait_time = pdMS_TO_TICKS(CLOCK_UPDATE_MS); // Đếm 10s cập nhật đồng hồ
                break;

            case UI_EVT_SLEEP:
                TFT_ShutDown();
                is_screen_on = false;
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_BOOTING:
                ui_draw_booting();
                wait_time = portMAX_DELAY;
                break;

            default:
                break;
            }
            TFT_DrawBattery(battery_level / 1000.0f);
            TFT_DrawLogo(0);
        }
        else
        {
            // ==========================================
            // LOGIC TỰ ĐỘNG SAU KHI HẾT THỜI GIAN CHỜ
            // ==========================================
            if (current_state == UI_EVT_ACCESS_GRANTED || current_state == UI_EVT_ACCESS_DENIED ||
                current_state == UI_EVT_ENROLL_SUCCESS || current_state == UI_EVT_ENROLL_FAIL)
            {
                // Nếu vừa show xong mấy cái pop-up (hết 3s) -> Quay đầu về màn hình Đồng hồ
                current_state = UI_EVT_IDLE;
                ui_draw_idle_screen();
                ui_update_clock();
                TFT_DrawBattery(battery_level / 1000.0f);
                TFT_DrawLogo(0);
                wait_time = pdMS_TO_TICKS(CLOCK_UPDATE_MS);
            }
            else if (current_state == UI_EVT_IDLE)
            {
                // Nếu đang ở màn hình Đồng hồ -> Nhích phút lên
                ui_update_clock();
                TFT_DrawBattery(battery_level / 1000.0f);
                TFT_DrawLogo(0);
                idle_time_counter += CLOCK_UPDATE_MS;

                // Trực chờ 30s không ai xài thì cúp cầu dao màn hình
                if (idle_time_counter >= SLEEP_TIMEOUT_MS)
                {
                    current_state = UI_EVT_SLEEP;
                    TFT_ShutDown();
                    is_screen_on = false;
                    wait_time = portMAX_DELAY;
                }
                else
                {
                    wait_time = pdMS_TO_TICKS(CLOCK_UPDATE_MS);
                }
            }
        }
    }
}

// ==========================================
// 5. KHỞI TẠO MODULE UI
// ==========================================
void app_ui_init(void)
{
    ESP_LOGI(TAG, "Khoi tao phan cung UI (Man hinh, Loa)...");

    TFT_Init();
    Speaker_Init();

    // Hàng đợi cho màn hình (Cho dư xíu để chứa nhiều Event cùng lúc)
    QueuetoTFT = xQueueCreate(10, sizeof(ui_cmd_t));
    QueuetoSpeaker = xQueueCreate(5, 64 * sizeof(char));

    // Bật 2 Task lên để bắt đầu lắng nghe
    xTaskCreatePinnedToCore(TFT_task, "TFT_task", 4096, NULL, 12, &TFT_task_handle, 1);
    xTaskCreatePinnedToCore(audio_task, "audio_task", 4096, NULL, 11, &audio_task_handle, 1);

    app_ui_send_event(UI_EVT_IDLE, NULL, NULL, NULL);
}