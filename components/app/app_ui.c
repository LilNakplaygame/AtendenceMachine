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

static const char *TAG = "UI_MODULE";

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

static QueueHandle_t QueuetoTFT = NULL;
static QueueHandle_t QueuetoSpeaker = NULL;
static TaskHandle_t TFT_task_handle = NULL;
static TaskHandle_t audio_task_handle = NULL;

extern int app_get_battery_mv(void);

static void send_audio_safe(const char *path)
{
    if (!QueuetoSpeaker || !path)
        return;
    char buffer[64] = {0};
    strlcpy(buffer, path, sizeof(buffer));
    xQueueSend(QueuetoSpeaker, buffer, 0);
}

static void TFT_Interrupter_Task(void *pvParameters)
{
    while (1)
    {
        if (uxQueueMessagesWaiting(QueuetoTFT) > 0)
        {
            TFT_StopGIF();
            Speaker_Stop();
            vTaskDelay(pdMS_TO_TICKS(500));
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

bool app_ui_is_screen_on(void)
{
    return s_is_screen_on;
}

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

static void ui_internal_draw_qrcode(uint16_t start_x, uint16_t start_y, const char *text, uint8_t scale)
{
    QRCode qrcode;
    uint8_t version = 4;
    uint16_t buffer_size = qrcode_getBufferSize(version);

    uint8_t *qrcodeData = (uint8_t *)malloc(buffer_size);
    if (!qrcodeData)
        return;

    if (qrcode_initText(&qrcode, qrcodeData, version, ECC_MEDIUM, text) != 0)
    {
        free(qrcodeData);
        return;
    }

    uint16_t qr_total_px = qrcode.size * scale;
    TFT_FillRectangle(start_x - 6, start_y - 6, qr_total_px + 12, qr_total_px + 12, TFT_WHITE);

    for (uint8_t y = 0; y < qrcode.size; y++)
    {
        for (uint8_t x = 0; x < qrcode.size; x++)
        {
            uint32_t color = qrcode_getModule(&qrcode, x, y) ? TFT_BLACK : TFT_WHITE;
            TFT_FillRectangle(start_x + (x * scale), start_y + (y * scale), scale, scale, color);
        }
    }
    free(qrcodeData);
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
    TFT_PrintCentered(216, "Scan Card or Fingerprint", Font_11x18, TFT_WHITE, COLOR_BOT_BAR);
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

    if (name && strlen(name) > 0)
        TFT_PrintCentered(80, name, Font_16x26, TFT_BLACK, BG_COLOR);

    if (id && strlen(id) > 0)
    {
        TFT_WriteString(60, 150, "ID:", Font_11x18, TFT_DARKGREY, BG_COLOR);
        TFT_WriteString(100, 150, id, Font_11x18, TFT_BLACK, BG_COLOR);
    }
}

static void ui_draw_enroll_layout(void)
{
    TFT_FillScreen(COLOR_BG_ENROLL);
    TFT_FillRectangle(0, 0, 320, 40, TFT_ORANGE);
    TFT_PrintCentered(10, "ENROLL", Font_11x18, TFT_BLACK, TFT_ORANGE);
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
    TFT_FillScreen(COLOR_BG_WEB);
    TFT_FillRectangle(0, 0, 320, 35, TFT_BLUE);
    TFT_PrintCentered(8, "WEB ADMIN MODE", Font_11x18, TFT_WHITE, TFT_BLUE);

    char qr_payload[64] = {0};

    if (ip_addr && strlen(ip_addr) > 0 && strcmp(ip_addr, "0.0.0.0") != 0)
    {
        TFT_PrintCentered(45, "Scan QR to access Web Portal:", Font_11x18, TFT_BLACK, COLOR_BG_WEB);
        snprintf(qr_payload, sizeof(qr_payload), "http://%s", ip_addr);
    }
    else
    {
        TFT_PrintCentered(45, "Connect AP & Scan QR:", Font_11x18, TFT_BLACK, COLOR_BG_WEB);
        snprintf(qr_payload, sizeof(qr_payload), "http://192.168.4.1");
    }

    ui_internal_draw_qrcode(110, 75, qr_payload, 3);
    TFT_PrintCentered(185, qr_payload, Font_11x18, TFT_BLUE, COLOR_BG_WEB);
    char mdns_text[64];
    snprintf(mdns_text, sizeof(mdns_text), "Or: http://attendance-%s.local", g_mac_str + 6);
    TFT_PrintCentered(215, mdns_text, Font_11x18, TFT_DARKGREY, COLOR_BG_WEB);
}

static void TFT_task(void *pvParameters)
{
    ui_cmd_t cmd;
    ui_event_t current_state = UI_EVT_BOOTING;
    uint32_t idle_time_counter = 0;
    TickType_t wait_time = portMAX_DELAY;

    ui_draw_booting();

    while (1)
    {
        int battery_level = app_get_battery_mv();
        if (xQueueReceive(QueuetoTFT, &cmd, wait_time) == pdPASS)
        {
        process_event:
            idle_time_counter = 0;

            if (!s_is_screen_on && cmd.event != UI_EVT_SLEEP)
            {
                TFT_Unsleep();
                s_is_screen_on = true;
            }

            current_state = cmd.event;

            switch (cmd.event)
            {

            case UI_EVT_ACCESS_GRANTED:
            {
                if (strcmp(cmd.user_id, "RESET") == 0)
                {
                    send_audio_safe("/sdcard/audio/SUCCESS.WAV");
                    ui_draw_reset_success();
                    wait_time = pdMS_TO_TICKS(5000);
                    break;
                }

                // Chấm công thành công bình thường
                send_audio_safe("/sdcard/audio/AC.WAV");
                ui_draw_popup(cmd.user_id, cmd.user_name, "SUCCESS", true);

                if (strncmp(cmd.msg, "HOLI:", 5) == 0)
                {
                    int gif_idx = atoi(cmd.msg + 5);

                    if (xQueueReceive(QueuetoTFT, &cmd, pdMS_TO_TICKS(1500)) == pdPASS)
                    {
                        Speaker_Stop();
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

                    // Chơi nhạc lễ hội từ mảng SPIFFS (không cần đổi)
                    send_audio_safe(GIF_infor_array[gif_idx].audio_path);
                    TFT_ShowGIFFromSPIFFS(gif_path, 3);

                    if (uxQueueMessagesWaiting(QueuetoTFT) > 0)
                    {
                        xQueueReceive(QueuetoTFT, &cmd, 0);
                        Speaker_Stop();
                        goto process_event;
                    }
                    wait_time = pdMS_TO_TICKS(1000);
                }
                else
                {
                    wait_time = pdMS_TO_TICKS(MSG_TIMEOUT_MS);
                }
                break;
            }
            case UI_EVT_ACCESS_DENIED:
                send_audio_safe("/sdcard/audio/DN.WAV");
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
                wait_time = pdMS_TO_TICKS(120000);
                break;

            case UI_EVT_WEB_OFF:
                current_state = UI_EVT_IDLE;
                ui_draw_idle_screen();
                ui_update_clock();
                wait_time = pdMS_TO_TICKS(CLOCK_UPDATE_MS);
                break;

            case UI_EVT_ENROLL_START:
                send_audio_safe("/sdcard/audio/DK.WAV");
                if (strcmp(cmd.user_id, "ADMIN") == 0)
                {
                    ui_draw_master_card_prompt();
                }
                else
                {
                    ui_draw_enroll_layout();
                }
                wait_time = portMAX_DELAY;
                break;

            // ĐÃ TÁCH RIÊNG TỪNG BƯỚC VÂN TAY / THẺ ĐỂ GỌI ĐÚNG FILE ÂM THANH
            case UI_EVT_ENROLL_STEP_1:
                send_audio_safe("/sdcard/audio/F_1.WAV");
                ui_update_enroll_step(cmd.msg, TFT_WHITE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_STEP_REMOVE:
                send_audio_safe("/sdcard/audio/F_OUT.WAV"); // Thêm âm thanh nhấc tay ra
                ui_update_enroll_step(cmd.msg, TFT_YELLOW);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_STEP_2:
                send_audio_safe("/sdcard/audio/F_2.WAV");
                ui_update_enroll_step(cmd.msg, TFT_WHITE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_CARD:
                send_audio_safe("/sdcard/audio/CARD.WAV");
                ui_update_enroll_step(cmd.msg, TFT_WHITE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_PROCESSING:
                send_audio_safe("/sdcard/audio/PROCESS.WAV");
                ui_update_enroll_step("Processing...", TFT_ORANGE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_ENROLL_SUCCESS:
                send_audio_safe("/sdcard/audio/SUCCESS.WAV");
                ui_update_enroll_step("SUCCESS", TFT_GREEN);
                wait_time = pdMS_TO_TICKS(MSG_TIMEOUT_MS);
                break;

            case UI_EVT_ENROLL_FAIL:
                send_audio_safe("/sdcard/audio/FAIL.WAV");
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
                ui_draw_booting();
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_WIFI_CONNECTING:
                ESP_LOGI(TAG, "TFT: Connecting to Wi-Fi...");
                TFT_FillScreen(TFT_WHITE);
                TFT_PrintCentered(60, "CONNECTING...", Font_16x26, TFT_ORANGE, TFT_WHITE);
                TFT_PrintCentered(120, cmd.msg, Font_11x18, TFT_BLACK, TFT_WHITE);
                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_WIFI_CONNECTED:
                ESP_LOGI(TAG, "TFT: Wi-Fi Connected Successfully!");
                send_audio_safe("/sdcard/audio/SUCCESS.WAV");

                ui_draw_web_screen(cmd.msg);

                TFT_FillRectangle(0, 0, 320, 35, TFT_GREEN);
                TFT_PrintCentered(8, "WIFI CONNECTED OK", Font_11x18, TFT_WHITE, TFT_GREEN);

                char current_ssid[32] = {0};
                char connected_ssid_txt[64] = "SSID: Unknown Network";
                wifi_manager_get_ssid(current_ssid, sizeof(current_ssid));
                if (strlen(current_ssid) > 0)
                {
                    snprintf(connected_ssid_txt, sizeof(connected_ssid_txt), "SSID: %s", current_ssid);
                }

                TFT_FillRectangle(0, 215, 320, 25, COLOR_BG_WEB);
                TFT_PrintCentered(215, connected_ssid_txt, Font_11x18, TFT_GREEN, COLOR_BG_WEB);

                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_WIFI_FAILED:
                ESP_LOGE(TAG, "TFT: Wi-Fi Connection Failed!");
                send_audio_safe("/sdcard/audio/FAIL.WAV");

                ui_draw_web_screen(NULL);

                TFT_FillRectangle(0, 0, 320, 35, TFT_RED);
                TFT_PrintCentered(8, "CONNECTION FAILED", Font_11x18, TFT_WHITE, TFT_RED);

                char rollback_txt[64];
                snprintf(rollback_txt, sizeof(rollback_txt), "Rollback to: %s", cmd.msg);

                TFT_FillRectangle(0, 215, 320, 25, COLOR_BG_WEB);
                TFT_PrintCentered(215, rollback_txt, Font_11x18, TFT_RED, COLOR_BG_WEB);

                wait_time = portMAX_DELAY;
                break;

            case UI_EVT_LOW_BATTERY_WARNING:
                TFT_FillScreen(TFT_RED);
                TFT_PrintCentered(100, "BATTERY LOW!", Font_16x26, TFT_WHITE, TFT_RED);
                if (strlen(cmd.msg) > 0)
                {
                    TFT_PrintCentered(140, cmd.msg, Font_11x18, TFT_YELLOW, TFT_RED);
                }
                send_audio_safe("/sdcard/audio/FAIL.WAV");
                wait_time = pdMS_TO_TICKS(3000);
                break;

            case UI_EVT_SLEEP:
                TFT_ShutDown();
                s_is_screen_on = false;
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
            if (current_state == UI_EVT_LOW_BATTERY_WARNING)
            {
                current_state = UI_EVT_SLEEP;
                TFT_ShutDown();
                s_is_screen_on = false;
                wait_time = portMAX_DELAY;
            }
            else if (current_state == UI_EVT_ACCESS_GRANTED || current_state == UI_EVT_ACCESS_DENIED ||
                     current_state == UI_EVT_ENROLL_SUCCESS || current_state == UI_EVT_ENROLL_FAIL ||
                     current_state == UI_EVT_WIFI_CONNECTED)
            {
                current_state = UI_EVT_IDLE;
                ui_draw_idle_screen();
                ui_update_clock();
                TFT_DrawBattery(battery_level / 1000.0f);
                TFT_DrawLogo(0);
                wait_time = pdMS_TO_TICKS(CLOCK_UPDATE_MS);
            }
            else if (current_state == UI_EVT_IDLE)
            {
                ui_update_clock();
                TFT_DrawBattery(battery_level / 1000.0f);
                TFT_DrawLogo(0);
                idle_time_counter += CLOCK_UPDATE_MS;

                if (idle_time_counter >= SLEEP_TIMEOUT_MS)
                {
                    current_state = UI_EVT_SLEEP;
                    TFT_ShutDown();
                    s_is_screen_on = false;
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

    if (SPIFFS_Manager_Mount() != ESP_OK)
    {
        ESP_LOGE("MAIN", "Lỗi nạp phân vùng SPIFFS Flash!");
    }

    TFT_Init();

    // MỞ KHÓA CHO LOA HOẠT ĐỘNG
    Speaker_Init();

    QueuetoTFT = xQueueCreate(10, sizeof(ui_cmd_t));
    QueuetoSpeaker = xQueueCreate(5, 64 * sizeof(char));

    xTaskCreatePinnedToCore(TFT_task, "TFT_task", 4096, NULL, 12, &TFT_task_handle, 1);
    xTaskCreatePinnedToCore(TFT_Interrupter_Task, "tft_interrupt", 4096, NULL, 15, NULL, 1);

    // MỞ KHÓA TASK XỬ LÝ ÂM THANH
    xTaskCreatePinnedToCore(audio_task, "audio_task", 8192, NULL, 11, &audio_task_handle, 1);
}