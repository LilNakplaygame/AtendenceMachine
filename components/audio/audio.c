#include "audio.h"
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#define SAMPLE_RATE 16000
#define SPEAKER_DOUT 48
#define SPEAKER_BCLK 45
#define SPEAKER_WS 35
#define SPEAKER_SD 47

#include "nvs_flash.h"
#include "nvs.h"

static uint8_t g_volume_level = 5;
static const uint8_t vol_dividers[11] = { 255, 64, 48, 32, 24, 16, 12, 8, 4, 2, 1 };

static i2s_chan_handle_t speaker_handle;
static const char *TAG = "SPEAKER";
volatile bool audio_force_stop = false;
static volatile bool s_i2s_is_enabled = false;
static volatile bool s_audio_is_playing = false;

bool audio_is_playing(void)
{
    return s_audio_is_playing;
}

// Buffer tinh cho playback theo chuan MISRA C, tranh malloc/free trong runtime loop
static uint8_t s_audio_read_buf[2048];

esp_err_t Speaker_Init()
{
    gpio_set_direction(SPEAKER_SD, GPIO_MODE_OUTPUT);
    gpio_set_level(SPEAKER_SD, 0);

    i2s_chan_config_t speaker_chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    speaker_chan_cfg.dma_desc_num = 16; // Nâng từ 8 lên 16 để chống đói DMA khi SD card bận ghi log
    speaker_chan_cfg.dma_frame_num = 512;
    speaker_chan_cfg.auto_clear = true; // BẮT BUỘC: Khi hết dữ liệu, tự động bơm 0 (im lặng), triệt tiêu hoàn toàn lặp từ 'công công công' và rè DMA

    esp_err_t err = i2s_new_channel(&speaker_chan_cfg, &speaker_handle, NULL);
    if (err != ESP_OK)
        return err;

    nvs_handle_t my_handle;
    if (nvs_open("storage", NVS_READONLY, &my_handle) == ESP_OK) {
        uint8_t vol = 5;
        if (nvs_get_u8(my_handle, "volume", &vol) == ESP_OK) {
            g_volume_level = vol > 10 ? 10 : vol;
        }
        nvs_close(my_handle);
    }

    i2s_std_config_t speaker_i2s_config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = SPEAKER_BCLK,
            .ws = SPEAKER_WS,
            .dout = SPEAKER_DOUT,
            .din = I2S_GPIO_UNUSED,
        },
    };

    return i2s_channel_init_std_mode(speaker_handle, &speaker_i2s_config);
}

esp_err_t Speaker_Speak(const char *path)
{
    audio_force_stop = false;
    s_audio_is_playing = true;

    SDCard_Lock();
    FILE *file = fopen(path, "rb");
    int open_err = (file == NULL) ? errno : 0;
    SDcard_Unlock();

    if (!file)
    {
        ESP_LOGW(TAG, "Khong mo duoc file: %s (errno: %d - %s). Thu phuc hoi SD card qua remount...",
                 path, open_err, strerror(open_err));
        if (SDcard_Remount() == ESP_OK)
        {
            SDCard_Lock();
            file = fopen(path, "rb");
            open_err = (file == NULL) ? errno : 0;
            SDcard_Unlock();
        }
    }

    if (!file)
    {
        ESP_LOGE(TAG, "Khong mo duoc file: %s (errno: %d - %s)", path, open_err, strerror(open_err));

        SDCard_Lock();
        DIR *dir = opendir("/sdcard/audio");
        if (dir != NULL)
        {
            struct dirent *ent;
            ESP_LOGI(TAG, "=== Danh sach file thuc te trong /sdcard/audio: ===");
            while ((ent = readdir(dir)) != NULL)
            {
                ESP_LOGI(TAG, "  -> [%s]", ent->d_name);
            }
            closedir(dir);
        }
        else
        {
            ESP_LOGE(TAG, "Khong the opendir /sdcard/audio (errno: %d - %s)", errno, strerror(errno));
        }
        SDcard_Unlock();

        s_audio_is_playing = false;
        return ESP_FAIL;
    }

    // BẬT LOA LÊN VÀ ĐÁNH DẤU LÀ ĐANG BẬT
    if (!s_i2s_is_enabled)
    {
        i2s_channel_enable(speaker_handle);
        s_i2s_is_enabled = true;
    }
    gpio_set_level(SPEAKER_SD, 1);

    // Bỏ qua 44 bytes Header RIFF/WAVE chuẩn để tránh DAC phát tiếng "bụp" do giải mã meta-data
    SDCard_Lock();
    fseek(file, 44, SEEK_SET);
    SDcard_Unlock();

    bool is_first_chunk = true;

    while (true)
    {
        if (audio_force_stop)
            break;

        SDCard_Lock();
        size_t read_size = fread(s_audio_read_buf, 1, sizeof(s_audio_read_buf), file);
        SDcard_Unlock();

        if (read_size == 0)
        {
            if (ferror(file))
            {
                ESP_LOGE(TAG, "Loi doc fread tren the SD khi phat am thanh!");
            }
            break;
        }

        int16_t *samples = (int16_t *)s_audio_read_buf;
        int num_samples = read_size / 2;

        for (int i = 0; i < num_samples; i++)
        {
            int32_t current_sample = samples[i];
            
            if (g_volume_level == 0) {
                current_sample = 0;
            } else {
                current_sample = current_sample / vol_dividers[g_volume_level];
            }

            if (is_first_chunk)
            {
                current_sample = (current_sample * i) / num_samples;
            }
            samples[i] = (int16_t)current_sample;
        }
        is_first_chunk = false;

        size_t bytes_written = 0;
        esp_err_t write_err = i2s_channel_write(speaker_handle, s_audio_read_buf, read_size, &bytes_written, pdMS_TO_TICKS(500));
        if (write_err != ESP_OK)
        {
            ESP_LOGW(TAG, "i2s write warning: %s", esp_err_to_name(write_err));
            break;
        }
    }

    if (!audio_force_stop)
    {
        // Bơm một đoạn dữ liệu rỗng (zeros) để đẩy trọn vẹn các mẫu âm thanh cuối cùng ra khỏi DAC và xả sạch DMA
        memset(s_audio_read_buf, 0, sizeof(s_audio_read_buf));
        size_t dummy_bytes = 0;
        i2s_channel_write(speaker_handle, s_audio_read_buf, sizeof(s_audio_read_buf), &dummy_bytes, pdMS_TO_TICKS(200));
        vTaskDelay(pdMS_TO_TICKS(150)); // Đợi DAC giải mã nốt phần đuôi âm thanh một cách êm ái
    }

    // TẮT AMPLY VÀ DỪNG I2S
    gpio_set_level(SPEAKER_SD, 0);
    if (!audio_force_stop)
    {
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    if (s_i2s_is_enabled)
    {
        i2s_channel_disable(speaker_handle);
        s_i2s_is_enabled = false;
    }

    SDCard_Lock();
    fclose(file);
    SDcard_Unlock();

    s_audio_is_playing = false;
    ESP_LOGI(TAG, "Da phat xong: %s", path);
    return ESP_OK;
}

void Speaker_Stop(void)
{
    audio_force_stop = true;
    gpio_set_level(SPEAKER_SD, 0); // Ngắt amply lập tức để chống rè lặp
}

void audio_set_volume(uint8_t vol)
{
    g_volume_level = (vol > 10) ? 10 : vol;
}