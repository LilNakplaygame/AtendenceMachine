#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctype.h>
#include "esp_log.h"
#include "Prompt.h"
#include "download_manager.h"

static const char *TAG = "PROMPT";

#define TTS_API_BASE_URL "http://api.voicerss.org/?key=6916184d02d94417a696e1af6fed86e4&hl=vi-vn&c=WAV&f=16khz_16bit_mono&src="
/*
 * TỐI ƯU HÓA: Đưa toàn bộ file vào thư mục /sdcard/audio/
 */
static const audio_prompt_t english_prompts[] = {
    // --- 1. HOẠT ĐỘNG CHẤM CÔNG HÀNG NGÀY ---
    {.path = "/sdcard/audio/AC.WAV", .spoken_text = "Access granted"},
    {.path = "/sdcard/audio/DN.WAV", .spoken_text = "Access denied. Please try again"},

    // --- 2. QUÁ TRÌNH ĐĂNG KÝ VÂN TAY / THẺ ---
    {.path = "/sdcard/audio/DK.WAV", .spoken_text = "Enrollment started"},
    {.path = "/sdcard/audio/F_1.WAV", .spoken_text = "Please place your finger on the device"},
    {.path = "/sdcard/audio/F_OUT.WAV", .spoken_text = "Please remove your finger"},
    {.path = "/sdcard/audio/F_2.WAV", .spoken_text = "Place finger again to confirm"},
    {.path = "/sdcard/audio/CARD.WAV", .spoken_text = "Please scan your card"},
    {.path = "/sdcard/audio/PROCESS.WAV", .spoken_text = "Processing"},
    {.path = "/sdcard/audio/SUCCESS.WAV", .spoken_text = "Enrollment successful"},
    {.path = "/sdcard/audio/FAIL.WAV", .spoken_text = "Enrollment failed"}};

#define NUM_PROMPTS (sizeof(english_prompts) / sizeof(english_prompts[0]))

static void url_encode(const char *src, char *dest, size_t max_len)
{
    size_t d = 0;
    for (size_t i = 0; src[i] && d < max_len - 4; i++)
    {
        if (isalnum((unsigned char)src[i]) || src[i] == '-' || src[i] == '_' || src[i] == '.' || src[i] == '~')
        {
            dest[d++] = src[i];
        }
        else if (src[i] == ' ')
        {
            dest[d++] = '%';
            dest[d++] = '2';
            dest[d++] = '0';
        }
    }
    dest[d] = '\0';
}

esp_err_t save_audio_content(const char *text, const char *file_path)
{
    if (text == NULL || file_path == NULL)
        return ESP_ERR_INVALID_ARG;
    char encoded_text[128];
    url_encode(text, encoded_text, sizeof(encoded_text));
    char full_api_url[384];
    snprintf(full_api_url, sizeof(full_api_url), "%s%s", TTS_API_BASE_URL, encoded_text);
    return dl_manager_secure_download(full_api_url, file_path);
}

esp_err_t init_and_download_english_prompts(bool force_overwrite)
{
    esp_err_t final_ret = ESP_OK;
    struct stat st;

    // TỰ ĐỘNG TẠO THƯ MỤC AUDIO NẾU CHƯA CÓ
    if (stat("/sdcard/audio", &st) == -1)
    {
        mkdir("/sdcard/audio", 0777);
        ESP_LOGI(TAG, "Đã tạo thư mục mới: /sdcard/audio");
    }

    ESP_LOGI(TAG, "=== STARTING TTS AUDIO SYNCHRONIZATION ===");

    for (size_t i = 0; i < NUM_PROMPTS; i++)
    {
        bool file_exists = (stat(english_prompts[i].path, &st) == 0);

        if (file_exists)
        {
            if (!force_overwrite)
            {
                ESP_LOGI(TAG, "File đã có sẵn trong thư mục audio, bỏ qua: %s", english_prompts[i].path);
                continue;
            }
            else
            {
                unlink(english_prompts[i].path);
            }
        }

        ESP_LOGI(TAG, "Đang tải vào: %s", english_prompts[i].path);
        esp_err_t err = save_audio_content(english_prompts[i].spoken_text, english_prompts[i].path);

        if (err != ESP_OK)
        {
            ESP_LOGE(TAG, "LỖI: Không thể tải %s", english_prompts[i].path);
            final_ret = ESP_FAIL;
        }
    }

    ESP_LOGI(TAG, "=== TTS AUDIO SYNCHRONIZATION FINISHED ===");
    return final_ret;
}