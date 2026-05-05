#include "app_ui.h"
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "TFT.h"
#include "audio.h"

static const char *TAG = "UI_MODULE";
#define DISPLAY_TIMEOUT_MS 5000

typedef struct
{
    IMAGE status;
    int gif_id; // Ép kiểu về int, nếu = -1 tức là không chạy GIF
    char user_id[16];
    char user_name[32];
    char msg[32];
} tft_cmd_t;

static QueueHandle_t QueuetoTFT = NULL;
static QueueHandle_t QueuetoSpeaker = NULL;
static TaskHandle_t TFT_task_handle = NULL;
static TaskHandle_t audio_task_handle = NULL;

// ==========================================
// HÀM LÕI ẨN (Truyền lệnh xuống Queue)
// ==========================================
// Đổi tên hàm cho đúng ý nghĩa: Kích hoạt toàn bộ UI (Cả hình lẫn tiếng)
static void _trigger_ui_event(IMAGE status, int gif_id, const char *user_name, const char *user_id, const char *msg)
{
    // ==========================================
    // 1. XỬ LÝ MÀN HÌNH
    // ==========================================
    if (QueuetoTFT != NULL)
    {
        tft_cmd_t cmd;
        memset(&cmd, 0, sizeof(tft_cmd_t));
        cmd.status = status;
        cmd.gif_id = gif_id;
        if (user_name != NULL)
            strlcpy(cmd.user_name, user_name, sizeof(cmd.user_name));
        if (user_id != NULL)
            strlcpy(cmd.user_id, user_id, sizeof(cmd.user_id));
        if (msg != NULL)
            strlcpy(cmd.msg, msg, sizeof(cmd.msg));

        xQueueSend(QueuetoTFT, &cmd, 0); // Bắn cho Task TFT
    }

    // ==========================================
    // 2. XỬ LÝ ÂM THANH (Tách biệt hoàn toàn)
    // ==========================================
    if (QueuetoSpeaker != NULL)
    {
        char a_path[64] = {0};
        if (gif_id != -1)
        {
            strlcpy(a_path, GIF_infor_array[gif_id].audio_path, sizeof(a_path));
        }
        else if (status >= 0 && status < IMAGE_NUM)
        {
            strlcpy(a_path, image_path_array[status].audio_path, sizeof(a_path));
        }

        if (strlen(a_path) > 0)
        {
            // xQueueSend(QueuetoSpeaker, a_path, 0); // Bắn cho Task Loa
        }
    }
}

// Hàm API 1: Ngày thường
void app_screen_show_normal(IMAGE status, const char *user_name, const char *user_id, const char *msg)
{
    _trigger_ui_event(status, -1, user_name, user_id, msg);
}

// Hàm API 2: Ngày lễ có GIF
void app_screen_show_event(IMAGE status, GIF_name gif_name, const char *user_name, const char *user_id, const char *msg)
{
    _trigger_ui_event(status, (int)gif_name, user_name, user_id, msg);
}

// ==========================================
// CÁC TASK XỬ LÝ CHÍNH
// ==========================================
static void audio_task(void *pvParameters)
{
    char audio_path[64];
    while (1)
    {
        // Nhận nguyên 1 mảng char (an toàn hơn là nhận con trỏ)
        if (xQueueReceive(QueuetoSpeaker, audio_path, portMAX_DELAY))
        {
            if (strlen(audio_path) > 0)
            {
                ESP_LOGI(TAG, "Play Audio: %s", audio_path);
                Speaker_Speak(audio_path);
            }
        }
    }
}

static void TFT_task(void *pvParameters)
{
    tft_cmd_t current_cmd;
    bool is_screen_on = false;

    while (1)
    {
        TickType_t wait_time = is_screen_on ? pdMS_TO_TICKS(DISPLAY_TIMEOUT_MS) : portMAX_DELAY;

        if (xQueueReceive(QueuetoTFT, &current_cmd, wait_time) == pdPASS)
        {

            if (!is_screen_on && current_cmd.status != SCREENOFF)
            {
                TFT_Unsleep();
                is_screen_on = true;
            }

            if (current_cmd.status == SCREENOFF)
            {
                TFT_ShutDown();
                is_screen_on = false;
                continue;
            }

            // --- XỬ LÝ HIỂN THỊ MÀN HÌNH ---
            if (current_cmd.status == SHOWINFO)
            {
                TFT_ShowUserInfo(current_cmd.user_id, current_cmd.user_name, current_cmd.msg);
                TFT_UpdateClockDisplay();
            }
            else
            {
                TFT_ShowImageFromSD(current_cmd.status);

                // Nếu có GIF đính kèm
                if (current_cmd.gif_id != -1)
                {
                    for (int i = 0; i < 4; i++)
                    {
                        if (uxQueueMessagesWaiting(QueuetoTFT) > 0)
                            break;
                        TFT_ShowGIFfromEEPROM((GIF_name)current_cmd.gif_id);
                    }
                }
            }
        }
        else
        {
            if (is_screen_on)
            {
                TFT_ShutDown();
                is_screen_on = false;
            }
        }
    }
}

void app_ui_init(void)
{
    ESP_LOGI(TAG, "Khoi tao phan cung UI (Man hinh, Loa)...");

    // Init phần cứng UI
    TFT_Init();
    Speaker_Init();

    // Init Queue
    QueuetoTFT = xQueueCreate(3, sizeof(tft_cmd_t));
    QueuetoSpeaker = xQueueCreate(3, 64 * sizeof(char));

    // Khởi chạy Task
    xTaskCreate(TFT_task, "TFT_task", 4096, NULL, 20, &TFT_task_handle);
    xTaskCreate(audio_task, "audio_task", 4096, NULL, 19, &audio_task_handle);
}