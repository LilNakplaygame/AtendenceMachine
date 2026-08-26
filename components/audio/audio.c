#include "audio.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/ringbuf.h"
#include "esp_log.h"

#define SAMPLE_RATE 16000
#define SPEAKER_DOUT 48
#define SPEAKER_BCLK 45
#define SPEAKER_WS 35
#define SPEAKER_SD 47

#include "nvs_flash.h"
#include "nvs.h"

#define READ_BUF_SIZE 4096
#define RING_BUF_SIZE (16 * 1024)

static uint8_t g_volume_level = 5;
static const uint8_t vol_dividers[11] = { 255, 64, 48, 32, 24, 16, 12, 8, 4, 2, 1 };

static i2s_chan_handle_t speaker_handle;
static const char *TAG = "SPEAKER";
static RingbufHandle_t audio_rb = NULL;
static volatile bool is_eof = false;
volatile bool audio_force_stop = false;

static volatile bool s_i2s_is_enabled = false;

static void i2s_writer_task(void *pvParameters)
{
    size_t item_size;
    while (1)
    {
        // 1. NGAY KHI CÓ LỆNH DỪNG -> THOÁT NGAY LẬP TỨC ĐỂ TRẢ LẠI MÁY
        if (audio_force_stop)
            break;

        uint8_t *item = (uint8_t *)xRingbufferReceive(audio_rb, &item_size, pdMS_TO_TICKS(20));
        if (item != NULL)
        {
            if (!audio_force_stop)
            {
                size_t bytes_written;
                // 2. TRẢ LẠI portMAX_DELAY: Đảm bảo ghi trọn vẹn gói âm thanh, không làm rách sóng âm gây tiếng "è è"
                i2s_channel_write(speaker_handle, item, item_size, &bytes_written, portMAX_DELAY);
            }
            vRingbufferReturnItem(audio_rb, (void *)item);
        }
        else
        {
            if (is_eof)
                break;
        }
    }
    vTaskDelete(NULL);
}

esp_err_t Speaker_Init()
{
    i2s_chan_config_t speaker_chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    speaker_chan_cfg.dma_desc_num = 8;
    speaker_chan_cfg.dma_frame_num = 512;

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
    if (s_i2s_is_enabled)
    {
        i2s_channel_disable(speaker_handle);
        s_i2s_is_enabled = false;
    }

    FILE *file = fopen(path, "rb");
    if (!file)
    {
        ESP_LOGE(TAG, "Khong mo duoc file: %s", path);
        return ESP_FAIL;
    }

    audio_rb = xRingbufferCreate(RING_BUF_SIZE, RINGBUF_TYPE_BYTEBUF);
    if (audio_rb == NULL)
    {
        fclose(file);
        return ESP_ERR_NO_MEM;
    }

    is_eof = false;

    // BẬT LOA LÊN VÀ ĐÁNH DẤU LÀ ĐANG BẬT
    i2s_channel_enable(speaker_handle);
    s_i2s_is_enabled = true;

    gpio_set_level(SPEAKER_SD, 1);

    TaskHandle_t writer_task = NULL;
    xTaskCreate(i2s_writer_task, "i2s_writer", 4096, NULL, configMAX_PRIORITIES - 1, &writer_task);

    uint8_t *read_buf = malloc(READ_BUF_SIZE);
    bool is_first_chunk = true;

    while (true)
    {
        if (audio_force_stop)
            break;

        size_t read_size = fread(read_buf, 1, READ_BUF_SIZE, file);
        if (read_size == 0)
            break;

        int16_t *samples = (int16_t *)read_buf;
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

        // 3. SỬA CHỖ NÀY: Dùng vòng lặp timeout nhỏ để đẩy data.
        // Nếu ngắt ngang quẹt thẻ, nó sẽ lập tức thoát, không bị kẹt portMAX_DELAY
        while (xRingbufferSend(audio_rb, read_buf, read_size, pdMS_TO_TICKS(50)) != pdTRUE)
        {
            if (audio_force_stop)
                break;
        }
    }

    // 4. Đoạn kết thúc (Fail-safe)
    is_eof = true;

    if (writer_task != NULL)
    {
        int wait_timeout = 50; // Chờ tối đa 1 giây cho task dọn dẹp
        while (eTaskGetState(writer_task) != eDeleted && wait_timeout > 0)
        {
            vTaskDelay(pdMS_TO_TICKS(20));
            wait_timeout--;
        }
    }

    memset(read_buf, 0, READ_BUF_SIZE);
    for (int i = 0; i < 2; i++)
    {
        xRingbufferSend(audio_rb, read_buf, 1024, portMAX_DELAY);
    }

    is_eof = true;

    if (writer_task != NULL)
    {
        int wait_timeout = 50; // Chờ tối đa 1 giây (50 * 20ms)
        while (eTaskGetState(writer_task) != eDeleted && wait_timeout > 0)
        {
            vTaskDelay(pdMS_TO_TICKS(20));
            wait_timeout--;
        }
        // Fail-safe: Nếu vì lý do gì đó task vẫn treo, ép buộc tiêu diệt task
        if (wait_timeout == 0)
        {
            ESP_LOGE(TAG, "Writer task bi treo, ep buoc kill!");
            vTaskDelete(writer_task);
        }
    }
    // -----------------------------------------

    gpio_set_level(SPEAKER_SD, 0);
    vTaskDelay(pdMS_TO_TICKS(50));

    // HÁT XONG THÌ TẮT LOA VÀ ĐÁNH DẤU TẮT
    if (s_i2s_is_enabled)
    {
        i2s_channel_disable(speaker_handle);
        s_i2s_is_enabled = false;
    }

    vRingbufferDelete(audio_rb);
    free(read_buf);
    fclose(file);

    ESP_LOGI(TAG, "Da phat xong: %s", path);
    return ESP_OK;
}

void Speaker_Stop(void)
{
    audio_force_stop = true;
}

void audio_set_volume(uint8_t vol)
{
    g_volume_level = (vol > 10) ? 10 : vol;
}