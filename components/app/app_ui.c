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
#include "qrcode.h"
#include "wifi_manager.h"
#include "spiffs_mgr.h"
#include "bsp_data_spi_bus.h"
#include "esp_pm.h"
#include "app_defs.h"
#include "driver/gpio.h"

static const char *TAG = "UI_MODULE";

static esp_pm_lock_handle_t s_lcd_pm_lock = NULL;

extern char g_mac_str[13];
extern volatile bool audio_force_stop;

#define MSG_TIMEOUT_MS 3000
#define SLEEP_TIMEOUT_MS 30000
#define CLOCK_UPDATE_MS 10000

#define COLOR_BG_MAIN TFT_WHITE
#define COLOR_TOP_BAR 0x014B
#define COLOR_BOT_BAR 0x2965
#define COLOR_BG_ENROLL 0x18E3
#define COLOR_BG_WEB 0x032A
#define COLOR_NAVY 0x000F
#define COLOR_TEXT_CLOCK TFT_BLACK

static volatile bool s_is_screen_on = true;
static bool s_wifi_connected = false;

static QueueHandle_t QueuetoTFT = NULL;
static QueueHandle_t QueuetoSpeaker = NULL;
static TaskHandle_t TFT_task_handle = NULL;
static TaskHandle_t audio_task_handle = NULL;

extern int app_get_battery_mv(void);

static void ui_enter_sleep_mode(void)
{
    if (s_is_screen_on)
    {
        TFT_ShutDown();
        if (s_lcd_pm_lock)
        {
            // Nhả lock xung nhịp để CPU tự động hạ về 40MHz khi màn hình tắt (tiết kiệm điện)
            esp_pm_lock_release(s_lcd_pm_lock);
        }
        s_is_screen_on = false;
        ESP_LOGI(TAG, "Màn hình đã tắt (Screen OFF) - Hạ xung CPU về 40MHz");
    }
}

static void ui_exit_sleep_mode(void)
{
    if (!s_is_screen_on)
    {
        TFT_Unsleep();
        if (s_lcd_pm_lock)
        {
            esp_pm_lock_acquire(s_lcd_pm_lock);
        }
        s_is_screen_on = true;
    }
}

static void send_audio_safe(const char *path)
{
    if (!QueuetoSpeaker || !path)
        return;
    char buffer[64] = {0};
    strlcpy(buffer, path, sizeof(buffer));
    xQueueSend(QueuetoSpeaker, buffer, 0);
}

// ---- ĐÃ XÓA BỎ TFT_Interrupter_Task Ở ĐÂY VÌ GÂY LỖI NGẮT ÂM THANH ----

bool app_ui_is_screen_on(void)
{
    return s_is_screen_on;
}

bool app_ui_is_audio_playing(void)
{
    if (audio_is_playing())
    {
        return true;
    }
    if (QueuetoSpeaker != NULL && uxQueueMessagesWaiting(QueuetoSpeaker) > 0)
    {
        return true;
    }
    return false;
}

void app_ui_wait_for_audio_finish(uint32_t max_wait_ms)
{
    TickType_t start = xTaskGetTickCount();
    TickType_t max_ticks = pdMS_TO_TICKS(max_wait_ms);
    while (app_ui_is_audio_playing())
    {
        if ((xTaskGetTickCount() - start) >= max_ticks)
        {
            ESP_LOGW(TAG, "Timeout cho loa phat xong (%lu ms)", max_wait_ms);
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void app_ui_stop_audio(void)
{
    TFT_StopGIF();
    Speaker_Stop();
    if (QueuetoSpeaker != NULL)
    {
        char dummy[64];
        while (xQueueReceive(QueuetoSpeaker, dummy, 0) == pdTRUE)
        {
            // Xả sạch mọi bản tin âm thanh cũ trong hàng đợi
        }
    }
}

void app_ui_send_event(ui_event_t event, const char *user_name, const char *user_id, const char *msg)
{
    if (!QueuetoTFT)
        return;

    // 🛡️ BỘ LỌC THÔNG MINH:
    // CHỈ dừng Âm thanh/GIF đang phát nếu có ai đó VỪA QUẸT THẺ / VÂN TAY hoặc có BÁO ĐỘNG.
    // Các sự kiện chạy ngầm (Wi-Fi, Cập nhật đồng hồ) tuyệt đối KHÔNG ĐƯỢC ngắt nhạc!
    if (event == UI_EVT_ACCESS_GRANTED ||
        event == UI_EVT_ACCESS_DENIED ||
        event == UI_EVT_ENROLL_START ||
        event == UI_EVT_ENROLL_STEP_1 ||
        event == UI_EVT_ENROLL_STEP_REMOVE ||
        event == UI_EVT_ENROLL_STEP_2 ||
        event == UI_EVT_ENROLL_CARD ||
        event == UI_EVT_ENROLL_PROCESSING ||
        event == UI_EVT_ENROLL_SUCCESS ||
        event == UI_EVT_ENROLL_FAIL ||
        event == UI_EVT_LOW_BATTERY_WARNING ||
        event == UI_EVT_WEB_ON)
    {
        TFT_StopGIF();
        Speaker_Stop();
        if (QueuetoSpeaker != NULL)
        {
            xQueueReset(QueuetoSpeaker);
        }
    }

    ui_cmd_t cmd;
    memset(&cmd, 0, sizeof(ui_cmd_t));
    cmd.event = event;
    if (user_name)
        strlcpy(cmd.user_name, user_name, sizeof(cmd.user_name));
    if (user_id)
        strlcpy(cmd.user_id, user_id, sizeof(cmd.user_id));
    if (msg)
        strlcpy(cmd.msg, msg, sizeof(cmd.msg));

    if (xQueueSend(QueuetoTFT, &cmd, pdMS_TO_TICKS(10)) != pdPASS)
    {
        ESP_LOGE(TAG, "TFT Queue bi day! Bo qua su kien: %d", event);
    }
}

static void audio_task(void *pvParameters)
{
    char audio_path[64];
    while (1)
    {
        if (xQueueReceive(QueuetoSpeaker, audio_path, portMAX_DELAY))
        {
            if (strlen(audio_path) > 0)
                Speaker_Speak(audio_path);
        }
    }
}

// static void ui_internal_draw_qrcode(uint16_t start_x, uint16_t start_y, const char *text, uint8_t scale)
// {
//     QRCode qrcode;
//     uint8_t version = 4;
//     uint16_t buffer_size = qrcode_getBufferSize(version);

//     uint8_t *qrcodeData = (uint8_t *)malloc(buffer_size);
//     if (!qrcodeData)
//         return;

//     if (qrcode_initText(&qrcode, qrcodeData, version, ECC_MEDIUM, text) != 0)
//     {
//         free(qrcodeData);
//         return;
//     }

//     uint16_t qr_total_px = qrcode.size * scale;
//     TFT_FillRectangle(start_x - 6, start_y - 6, qr_total_px + 12, qr_total_px + 12, TFT_WHITE);

//     for (uint8_t y = 0; y < qrcode.size; y++)
//     {
//         for (uint8_t x = 0; x < qrcode.size; x++)
//         {
//             uint32_t color = qrcode_getModule(&qrcode, x, y) ? TFT_BLACK : TFT_WHITE;
//             TFT_FillRectangle(start_x + (x * scale), start_y + (y * scale), scale, scale, color);
//         }
//     }
//     free(qrcodeData);
// }

static void ui_draw_overlays(ui_event_t current_state, int battery_mv, bool wifi_state)
{
    // 1. CHẶN KHÔNG CHO VẼ ICON LÊN CÁC MÀN HÌNH POPUP CHUYỂN TIẾP
    if (current_state == UI_EVT_BOOTING ||
        current_state == UI_EVT_WIFI_CONNECTING ||
        current_state == UI_EVT_WIFI_CONNECTED ||
        current_state == UI_EVT_WIFI_FAILED ||
        current_state == UI_EVT_LOW_BATTERY_WARNING ||
        current_state == UI_EVT_ACCESS_GRANTED ||
        current_state == UI_EVT_ACCESS_DENIED)
    {
        return; // Thoát ngay lập tức, trả lại sự sạch sẽ cho màn hình
    }

    // 2. CHỈ VẼ KHI Ở MÀN HÌNH CHÍNH (Đồng thời chọn màu nền cho khớp)
    uint16_t bot_bg_color = TFT_WHITE;

    switch (current_state)
    {
    case UI_EVT_IDLE:
        bot_bg_color = COLOR_BOT_BAR;
        break;
    case UI_EVT_ENROLL_START:
    case UI_EVT_ENROLL_STEP_1:
    case UI_EVT_ENROLL_STEP_2:
    case UI_EVT_ENROLL_STEP_REMOVE:
    case UI_EVT_ENROLL_CARD:
    case UI_EVT_ENROLL_PROCESSING:
    case UI_EVT_ENROLL_SUCCESS:
    case UI_EVT_ENROLL_FAIL:
        bot_bg_color = COLOR_BG_ENROLL;
        break;
    case UI_EVT_WEB_ON:
        bot_bg_color = COLOR_BG_WEB;
        break;
    default:
        bot_bg_color = TFT_WHITE;
        break;
    }

    // Vẽ 3 thành phần đè lên
    TFT_DrawBattery(battery_mv / 1000.0f, bot_bg_color);
    TFT_DrawWiFi(wifi_state, bot_bg_color);
    TFT_DrawLogo(0);
}

static void ui_draw_booting(void)
{
    TFT_FillScreen(TFT_BLACK);
    TFT_PrintCentered(100, "SYSTEM BOOTING...", Font_16x26, TFT_WHITE, TFT_BLACK);
    TFT_PrintCentered(140, "Please wait", Font_11x18, TFT_DARKGREY, TFT_BLACK);
}

static void ui_draw_idle_screen(void)
{
    TFT_FillScreen(COLOR_BG_MAIN);
    TFT_FillRectangle(0, 0, 320, 40, COLOR_TOP_BAR);
    TFT_PrintCentered(10, "ATTENDANCE SYSTEM", Font_11x18, TFT_WHITE, COLOR_TOP_BAR);
    TFT_FillRectangle(0, 210, 320, 30, COLOR_BOT_BAR);
    TFT_PrintCentered(216, "Scan Card / Finger", Font_11x18, TFT_WHITE, COLOR_BOT_BAR);
}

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

    if (timeinfo.tm_year < 124)
    {
        TFT_PrintCentered(170, "(!)Time Unsynced", Font_11x18, TFT_RED, COLOR_BG_MAIN);
    }
}

static void ui_draw_popup(const char *id, const char *name, const char *msg, bool is_success)
{
    int32_t BG_COLOR = TFT_WHITE;
    int32_t MSG_COLOR = is_success ? TFT_GREEN : TFT_RED;

    TFT_FillScreen(BG_COLOR);
    TFT_PrintCentered(40, msg, Font_16x26, MSG_COLOR, BG_COLOR);

    if (name && strlen(name) > 0)
        TFT_PrintCentered(90, name, Font_16x26, TFT_BLACK, BG_COLOR);

    if (id && strlen(id) > 0)
    {
        TFT_WriteString(60, 150, "ID:", Font_11x18, TFT_DARKGREY, BG_COLOR);
        TFT_WriteString(100, 150, id, Font_11x18, TFT_BLACK, BG_COLOR);
    }
}

static void ui_draw_enroll_layout(const char *msg)
{
    TFT_FillScreen(COLOR_BG_ENROLL);
    TFT_FillRectangle(0, 0, 320, 40, TFT_ORANGE);
    TFT_PrintCentered(10, "ENROLL", Font_11x18, TFT_BLACK, TFT_ORANGE);
    
    if (msg && strlen(msg) > 0) {
        TFT_PrintCentered(110, msg, Font_11x18, TFT_WHITE, COLOR_BG_ENROLL);
    }
}

static void ui_update_enroll_step(const char *step_msg, uint16_t text_color)
{
    TFT_FillRectangle(0, 100, 320, 50, COLOR_BG_ENROLL);
    TFT_PrintCentered(110, step_msg, Font_16x26, text_color, COLOR_BG_ENROLL);
}

static void ui_draw_master_card_prompt(void)
{
    TFT_FillScreen(COLOR_BG_ENROLL);
    TFT_FillRectangle(0, 0, 320, 40, TFT_RED);
    TFT_PrintCentered(10, "SYSTEM RECOVERY", Font_11x18, TFT_WHITE, TFT_RED);
    TFT_PrintCentered(100, "Scan Master Card", Font_16x26, TFT_YELLOW, COLOR_BG_ENROLL);
    TFT_PrintCentered(140, "to reset Web Password", Font_11x18, TFT_WHITE, COLOR_BG_ENROLL);
}

static void ui_draw_master_card_error(const char *error_msg)
{
    TFT_FillScreen(COLOR_BG_ENROLL);
    TFT_FillRectangle(0, 0, 320, 40, TFT_RED);
    TFT_PrintCentered(10, "SYSTEM RECOVERY", Font_11x18, TFT_WHITE, TFT_RED);
    TFT_PrintCentered(100, "RECOVERY FAILED!", Font_16x26, TFT_RED, COLOR_BG_ENROLL);
    if (error_msg)
    {
        TFT_PrintCentered(140, error_msg, Font_11x18, TFT_WHITE, COLOR_BG_ENROLL);
    }
}

static void ui_draw_reset_success(void)
{
    TFT_FillScreen(TFT_WHITE);
    TFT_FillRectangle(0, 0, 320, 40, TFT_GREEN);
    TFT_PrintCentered(10, "RECOVERY SUCCESS", Font_11x18, TFT_WHITE, TFT_GREEN);
    TFT_PrintCentered(80, "Web Password Reset!", Font_16x26, TFT_BLACK, TFT_WHITE);
    TFT_PrintCentered(140, "New Pass: 24042006", Font_16x26, TFT_BLUE, TFT_WHITE);
    TFT_PrintCentered(190, "Please login and change it.", Font_11x18, TFT_DARKGREY, TFT_WHITE);
}

static void ui_draw_web_screen(const char *ip_addr)
{
    // Tô nền Xanh Đen (Dark Blue) sang trọng
    TFT_FillScreen(COLOR_BG_WEB);

    // Thanh Tiêu đề
    TFT_FillRectangle(0, 0, 320, 35, TFT_BLUE);
    TFT_PrintCentered(8, "WEB ADMIN MODE", Font_11x18, TFT_WHITE, TFT_BLUE);

    if (ip_addr && strlen(ip_addr) > 0 && strcmp(ip_addr, "0.0.0.0") != 0)
    {
        // Hiển thị IP To, rõ ràng màu Xanh Lơ (Cyan)
        TFT_PrintCentered(70, "Access Portal via IP:", Font_11x18, TFT_LIGHTGREY, COLOR_BG_WEB);
        TFT_PrintCentered(105, ip_addr, Font_16x26, TFT_CYAN, COLOR_BG_WEB);
    }
    else
    {
        // Hiển thị IP của SoftAP
        TFT_PrintCentered(70, "Connect AP & Access:", Font_11x18, TFT_LIGHTGREY, COLOR_BG_WEB);
        TFT_PrintCentered(105, "192.168.4.1", Font_16x26, TFT_CYAN, COLOR_BG_WEB);
    }

    // Địa chỉ mDNS màu Cam cho nổi bật
    char mdns_text[64];
    snprintf(mdns_text, sizeof(mdns_text), "Or: attendance-%s.local", g_mac_str + 6);
    TFT_PrintCentered(160, mdns_text, Font_11x18, TFT_ORANGE, COLOR_BG_WEB);

    // Dòng nhắc nhở người dùng dưới cùng
    TFT_PrintCentered(215, "Press Button to Exit", Font_11x18, TFT_DARKGREY, COLOR_BG_WEB);
}

static void TFT_task(void *pvParameters)
{
    ui_cmd_t cmd;
    ui_event_t current_state = UI_EVT_BOOTING;
    uint32_t idle_time_counter = 0;
    TickType_t wait_time = portMAX_DELAY;

    static bool is_first_boot = true;

    ui_draw_booting();

    while (1)
    {
        int battery_level = app_get_battery_mv();
        if (xQueueReceive(QueuetoTFT, &cmd, wait_time) == pdPASS)
        {
        process_event:
            idle_time_counter = 0;

            if (!s_is_screen_on && cmd.event != UI_EVT_SLEEP && cmd.event != UI_EVT_WIFI_STATE_CHANGED)
            {
                ui_exit_sleep_mode();
            }

            ui_event_t previous_state = current_state;
            current_state = cmd.event;

            switch (cmd.event)
            {

            case UI_EVT_WIFI_STATE_CHANGED:
                s_wifi_connected = (cmd.msg[0] == '1');
                current_state = previous_state;
                ui_draw_overlays(current_state, battery_level, s_wifi_connected);
                break;

            case UI_EVT_ACCESS_GRANTED:
            {
                if (strcmp(cmd.user_id, "RESET") == 0)
                {
                    send_audio_safe("/sdcard/audio/chk_success.wav");
                    ui_draw_reset_success();
                    wait_time = pdMS_TO_TICKS(5000);
                    break;
                }

                // XÓA cái dòng phát âm thanh chung ở đây để tránh đè lên nhạc sinh nhật
                // Nếu KHÔNG có sự kiện lễ hội thì mới gọi chk_success.wav
                if (strncmp(cmd.msg, "HOLI:", 5) == 0)
                {
                    int gif_idx = atoi(cmd.msg + 5);
                    // BẬT ÂM THANH NGAY LẬP TỨC TRƯỚC TIÊN: Loa cất tiếng nói trước khi vẽ giao diện
                    send_audio_safe(GIF_infor_array[gif_idx].audio_path);
                    ui_draw_popup(cmd.user_id, cmd.user_name, "SUCCESS", true);

                    if (xQueueReceive(QueuetoTFT, &cmd, pdMS_TO_TICKS(1500)) == pdPASS)
                    {
                        goto process_event;
                    }

                    TFT_FillScreen(TFT_WHITE);
                    const char *gif_path = "";
                    if (gif_idx == 0)
                        gif_path = "/spiffs/HPBD.gif";
                    else if (gif_idx == 1)
                        gif_path = "/spiffs/2011.gif";
                    else if (gif_idx == 2)
                        gif_path = "/spiffs/2010.gif";
                    else if (gif_idx == 3)
                        gif_path = "/spiffs/83.gif";

                    // Phát GIF, nếu đang phát mà có người quẹt thẻ thì break ngay
                    TFT_ShowGIFFromSPIFFS(gif_path, 3);

                    if (uxQueueMessagesWaiting(QueuetoTFT) > 0)
                    {
                        xQueueReceive(QueuetoTFT, &cmd, 0);
                        goto process_event;
                    }
                    wait_time = pdMS_TO_TICKS(1000);
                }
                else
                {
                    send_audio_safe("/sdcard/audio/chk_success.wav");
                    ui_draw_popup(cmd.user_id, cmd.user_name, "SUCCESS", true);
                    wait_time = pdMS_TO_TICKS(MSG_TIMEOUT_MS);
                }
                break;
            }
            case UI_EVT_ACCESS_DENIED:
                if (strlen(cmd.msg) > 0 && strstr(cmd.msg, "DUPLICATE") != NULL)
                {
                    send_audio_safe("/sdcard/audio/chk_duplicate.wav");
                }
                else
                {
                    send_audio_safe("/sdcard/audio/CHK_FAIL.WAV");
                }

                if (strcmp(cmd.user_name, "SYSTEM") == 0)
                {
                    ui_draw_master_card_error(cmd.msg);
                }
                else
                {
                    ui_draw_popup(NULL, NULL, "ACCESS DENIED", false);
                }
                wait_time = pdMS_TO_TICKS(MSG_TIMEOUT_MS);
                break;

            case UI_EVT_WEB_ON:
                ui_draw_web_screen(cmd.msg);

                wait_time = pdMS_TO_TICKS(30000);
                break;

            case UI_EVT_WEB_OFF:
                current_state = UI_EVT_IDLE;
                ui_draw_idle_screen();
                ui_update_clock();
                wait_time = pdMS_TO_TICKS(CLOCK_UPDATE_MS);
                break;

            case UI_EVT_ENROLL_START:
                ui_draw_enroll_layout(cmd.msg);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_STEP_1:
                send_audio_safe("/sdcard/audio/enr_finger_put.wav");
                ui_update_enroll_step(cmd.msg, TFT_WHITE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_STEP_REMOVE:
                send_audio_safe("/sdcard/audio/enr_finger_take.wav");
                ui_update_enroll_step(cmd.msg, TFT_YELLOW);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_STEP_2:
                send_audio_safe("/sdcard/audio/enr_finger_again.wav");
                ui_update_enroll_step(cmd.msg, TFT_WHITE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_CARD:
                send_audio_safe("/sdcard/audio/enr_card_swipe.wav");
                ui_update_enroll_step(cmd.msg, TFT_WHITE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_PROCESSING:
                // Chi cap nhat TFT, khong phat audio de giai phong bus the nho cho ghi template va update sheet
                ui_update_enroll_step("Processing...", TFT_ORANGE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_SUCCESS:
                send_audio_safe("/sdcard/audio/enr_success.wav");
                ui_update_enroll_step("SUCCESS", TFT_GREEN);
                wait_time = pdMS_TO_TICKS(MSG_TIMEOUT_MS);
                break;

            case UI_EVT_ENROLL_FAIL:
                if (strlen(cmd.msg) > 0 && strstr(cmd.msg, "TIMEOUT") != NULL)
                {
                    send_audio_safe("/sdcard/audio/enr_timeout.wav");
                }
                else if (strlen(cmd.msg) > 0 && (strstr(cmd.msg, "EXIT") != NULL || strstr(cmd.msg, "CANCEL") != NULL))
                {
                    send_audio_safe("/sdcard/audio/ENR_EXIT.WAV");
                }
                else
                {
                    send_audio_safe("/sdcard/audio/ENR_FAIL.WAV");
                }

                if (strcmp(cmd.user_name, "SYSTEM") == 0)
                {
                    ui_draw_master_card_error(cmd.msg);
                }
                else
                {
                    ui_update_enroll_step(cmd.msg, TFT_RED);
                }
                wait_time = pdMS_TO_TICKS(MSG_TIMEOUT_MS);
                break;

            case UI_EVT_IDLE:
                if (is_first_boot)
                {
                    send_audio_safe("/sdcard/audio/sys_ready.wav");
                    is_first_boot = false;
                }

                if (strlen(cmd.msg) > 0)
                {
                    TFT_FillRectangle(0, 210, 320, 30, TFT_ORANGE);
                    TFT_PrintCentered(216, cmd.msg, Font_11x18, TFT_BLACK, TFT_ORANGE);
                    wait_time = pdMS_TO_TICKS(5000);
                }
                else
                {
                    ui_draw_idle_screen();
                    ui_update_clock();
                    wait_time = pdMS_TO_TICKS(CLOCK_UPDATE_MS);
                }
                break;

            case UI_EVT_BOOTING:
                s_wifi_connected = false;
                ui_draw_booting();
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_WIFI_CONNECTING:
                ESP_LOGI(TAG, "TFT: Connecting to Wi-Fi...");
                TFT_FillScreen(TFT_WHITE);
                TFT_PrintCentered(60, "CONNECTING...", Font_16x26, TFT_ORANGE, TFT_WHITE);
                TFT_PrintCentered(120, "Please wait...", Font_11x18, TFT_BLACK, TFT_WHITE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_WIFI_CONNECTED:
                s_wifi_connected = true;
                ESP_LOGI(TAG, "TFT: Wi-Fi Connected Successfully!");
                send_audio_safe("/sdcard/audio/net_wifi_success.wav");

                TFT_FillScreen(TFT_WHITE);
                TFT_FillRectangle(0, 0, 320, 35, TFT_GREEN);
                TFT_PrintCentered(8, "NETWORK CONNECTED", Font_11x18, TFT_WHITE, TFT_GREEN);
                TFT_PrintCentered(120, "System Ready", Font_16x26, TFT_BLACK, TFT_WHITE);

                wait_time = pdMS_TO_TICKS(3000); // Hiện 3 giây rồi tự động nhảy về IDLE
                break;

            case UI_EVT_WIFI_FAILED:
                s_wifi_connected = false;
                ESP_LOGE(TAG, "TFT: Wi-Fi Connection Failed!");
                send_audio_safe("/sdcard/audio/net_wifi_fail.wav");

                TFT_FillScreen(TFT_WHITE);
                TFT_FillRectangle(0, 0, 320, 35, TFT_RED);
                TFT_PrintCentered(8, "CONNECTION FAILED", Font_11x18, TFT_WHITE, TFT_RED);
                TFT_PrintCentered(120, "Offline Mode", Font_16x26, TFT_BLACK, TFT_WHITE);

                wait_time = pdMS_TO_TICKS(3000); // Hiện 3 giây rồi tự động nhảy về IDLE
                break;

            case UI_EVT_LOW_BATTERY_WARNING:
                TFT_FillScreen(TFT_RED);
                TFT_PrintCentered(100, "BATTERY LOW!", Font_16x26, TFT_WHITE, TFT_RED);
                if (strlen(cmd.msg) > 0)
                {
                    TFT_PrintCentered(140, cmd.msg, Font_11x18, TFT_YELLOW, TFT_RED);
                }
                send_audio_safe("/sdcard/audio/sys_bat_low.wav");
                wait_time = pdMS_TO_TICKS(3000);
                break;

            case UI_EVT_SLEEP:
                ui_enter_sleep_mode();
                wait_time = portMAX_DELAY;
                break;

            default:
                break;
            }

            if (cmd.event != UI_EVT_WIFI_STATE_CHANGED)
            {
                ui_draw_overlays(current_state, battery_level, s_wifi_connected);
            }
        }
        else
        {
            if (current_state == UI_EVT_LOW_BATTERY_WARNING)
            {
                current_state = UI_EVT_SLEEP;
                ui_enter_sleep_mode();
                wait_time = portMAX_DELAY;
            }
            else if (current_state == UI_EVT_WEB_ON)
            {
                // Chỉ tắt màn hình cho đỡ tốn pin, giữ nguyên trạng thái WEB_ON ngầm
                current_state = UI_EVT_SLEEP;
                ui_enter_sleep_mode();
                wait_time = portMAX_DELAY;
            }
            else if (current_state == UI_EVT_ACCESS_GRANTED || current_state == UI_EVT_ACCESS_DENIED ||
                     current_state == UI_EVT_ENROLL_SUCCESS || current_state == UI_EVT_ENROLL_FAIL ||
                     current_state == UI_EVT_WIFI_CONNECTED)
            {
                current_state = UI_EVT_IDLE;

                if (is_first_boot)
                {
                    send_audio_safe("/sdcard/audio/sys_ready.wav");
                    is_first_boot = false;
                }

                ui_draw_idle_screen();
                ui_update_clock();
                ui_draw_overlays(current_state, battery_level, s_wifi_connected);
                wait_time = pdMS_TO_TICKS(CLOCK_UPDATE_MS);
            }
            else if (current_state == UI_EVT_IDLE)
            {
                ui_update_clock();
                ui_draw_overlays(current_state, battery_level, s_wifi_connected);
                idle_time_counter += CLOCK_UPDATE_MS;

                if (idle_time_counter >= SLEEP_TIMEOUT_MS)
                {
                    current_state = UI_EVT_SLEEP;
                    ui_enter_sleep_mode();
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

void app_ui_init(void)
{
    ESP_LOGI(TAG, "Khoi tao phan cung UI (Man hinh, Loa)...");

    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "lcd_cpu_lock", &s_lcd_pm_lock);
    if (s_lcd_pm_lock) {
        esp_pm_lock_acquire(s_lcd_pm_lock);
    }

    if (SPIFFS_Manager_Mount() != ESP_OK)
    {
        ESP_LOGE("MAIN", "Lỗi nạp phân vùng SPIFFS Flash!");
    }

    TFT_Init();

    Speaker_Init();

    QueuetoTFT = xQueueCreate(10, sizeof(ui_cmd_t));
    QueuetoSpeaker = xQueueCreate(5, 64 * sizeof(char));

    xTaskCreatePinnedToCore(audio_task, "audio_task", 8192, NULL, 13, &audio_task_handle, 1);
    xTaskCreatePinnedToCore(TFT_task, "TFT_task", 4096, NULL, 12, &TFT_task_handle, 1);
}