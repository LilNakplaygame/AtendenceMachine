#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "http_client.h"
#include "Prompt.h"

// THAY ĐỊA CHỈ IP NÀY THÀNH IPv4 CỦA MÁY TÍNH BẠN (Lấy từ lệnh ipconfig)
#define PC_SERVER_URL "http://10.90.128.37:8000"

static const prompt_format_t system_prompts[] = {
    // KHỚP 100% VỚI 18 FILE TRONG MÁY TÍNH CỦA BẠN
    {.prompt_text = PC_SERVER_URL "/chk_duplicate.wav", .path = "/sdcard/audio/chk_duplicate.wav"},
    {.prompt_text = PC_SERVER_URL "/chk_fail.wav", .path = "/sdcard/audio/chk_fail.wav"},
    {.prompt_text = PC_SERVER_URL "/chk_success.wav", .path = "/sdcard/audio/chk_success.wav"},

    {.prompt_text = PC_SERVER_URL "/enr_card_swipe.wav", .path = "/sdcard/audio/enr_card_swipe.wav"},
    {.prompt_text = PC_SERVER_URL "/enr_exit.wav", .path = "/sdcard/audio/enr_exit.wav"},
    {.prompt_text = PC_SERVER_URL "/enr_fail.wav", .path = "/sdcard/audio/enr_fail.wav"},
    {.prompt_text = PC_SERVER_URL "/enr_finger_again.wav", .path = "/sdcard/audio/enr_finger_again.wav"},
    {.prompt_text = PC_SERVER_URL "/enr_finger_put.wav", .path = "/sdcard/audio/enr_finger_put.wav"},
    {.prompt_text = PC_SERVER_URL "/enr_finger_take.wav", .path = "/sdcard/audio/enr_finger_take.wav"},
    {.prompt_text = PC_SERVER_URL "/enr_processing.wav", .path = "/sdcard/audio/enr_processing.wav"},
    {.prompt_text = PC_SERVER_URL "/enr_start.wav", .path = "/sdcard/audio/enr_start.wav"},
    {.prompt_text = PC_SERVER_URL "/enr_success.wav", .path = "/sdcard/audio/enr_success.wav"},
    {.prompt_text = PC_SERVER_URL "/enr_timeout.wav", .path = "/sdcard/audio/enr_timeout.wav"},

    {.prompt_text = PC_SERVER_URL "/net_wifi_fail.wav", .path = "/sdcard/audio/net_wifi_fail.wav"},
    {.prompt_text = PC_SERVER_URL "/net_wifi_success.wav", .path = "/sdcard/audio/net_wifi_success.wav"},

    {.prompt_text = PC_SERVER_URL "/sys_bat_low.wav", .path = "/sdcard/audio/sys_bat_low.wav"},
    {.prompt_text = PC_SERVER_URL "/sys_ready.wav", .path = "/sdcard/audio/sys_ready.wav"},
    {.prompt_text = PC_SERVER_URL "/sys_sd_error.wav", .path = "/sdcard/audio/sys_sd_error.wav"}};

#define NUM_PROMPTS (sizeof(system_prompts) / sizeof(system_prompts[0]))

esp_err_t prompt_content(void)
{
    struct stat st;

    // Tự động tạo folder nếu chưa có
    if (stat("/sdcard/audio", &st) == -1)
    {
        mkdir("/sdcard/audio", 0777);
    }

    ESP_LOGI("PROMPT", "=== BẮT ĐẦU ĐỒNG BỘ TỪ MÁY TÍNH ===");

    for (int i = 0; i < NUM_PROMPTS; i++)
    {
        // Nếu thẻ SD đã có file rồi thì bỏ qua để tiết kiệm thời gian
        if (stat(system_prompts[i].path, &st) == 0)
        {
            ESP_LOGI("PROMPT", "✔ Đã có sẵn file: %s", system_prompts[i].path);
            continue;
        }

        ESP_LOGI("PROMPT", "⬇ Đang tải: %s", system_prompts[i].prompt_text);

        // Gọi hàm tải file
        esp_err_t err = http_client_secure_download(system_prompts[i].prompt_text, system_prompts[i].path);

        if (err != ESP_OK)
        {
            ESP_LOGE("PROMPT", "❌ Lỗi khi tải file: %s", system_prompts[i].path);
        }
        else
        {
            ESP_LOGI("PROMPT", "✅ Tải thành công!");
        }
    }

    ESP_LOGI("PROMPT", "=== HOÀN TẤT ĐỒNG BỘ ÂM THANH ===");
    return ESP_OK;
}