#include "audio.h"

#define SAMPLE_RATE 22050
#define BUFFER_SIZE 1024
#define TAG "AUDIO"
#define CHUNK_SIZE 5120
#define DESCNUM 5

dac_continuous_handle_t dac1;
QueueHandle_t que;

extern SemaphoreHandle_t spi_mutex;

uint8_t silent_buffer[BUFFER_SIZE] = {[0 ...(BUFFER_SIZE - 1)] = 128};

static bool IRAM_ATTR
audio_done_cb(dac_continuous_handle_t handle, const dac_event_data_t *event, void *user_data)
{
    BaseType_t need_awoke;
    if (xQueueIsQueueFullFromISR(que))
    {
        dac_event_data_t dummy;
        xQueueReceiveFromISR(que, &dummy, &need_awoke);
    }
    xQueueSendFromISR(que, event, &need_awoke);
    return need_awoke;
}

static void audio_write_data(dac_continuous_handle_t handle, uint8_t *data, size_t data_size)
{
    dac_event_data_t evt_data;
    size_t byte_written = 0;
    while (byte_written < data_size)
    {
        xQueueReceive(que, &evt_data, portMAX_DELAY);
        size_t loaded_bytes = 0;
        ESP_ERROR_CHECK(dac_continuous_write_asynchronously(handle, evt_data.buf, evt_data.buf_size,
                                                            data + byte_written, data_size - byte_written, &loaded_bytes));
        byte_written += loaded_bytes;
    }
}

void audio_init()
{
    dac_continuous_config_t dac1_cfg = {
        .chan_mask = DAC_CHANNEL_MASK_CH0,
        .desc_num = DESCNUM,
        .buf_size = BUFFER_SIZE,
        .freq_hz = SAMPLE_RATE,
        .offset = 0,
        .clk_src = DAC_DIGI_CLK_SRC_APLL,
        .chan_mode = DAC_CHANNEL_MODE_SIMUL,
    };
    ESP_ERROR_CHECK(dac_continuous_new_channels(&dac1_cfg, &dac1));
    que = xQueueCreate(10, sizeof(dac_event_data_t));
    assert(que);
    dac_event_callbacks_t cb = {
        .on_convert_done = audio_done_cb,
        .on_stop = NULL,
    };
    ESP_ERROR_CHECK(dac_continuous_register_event_callback(dac1, &cb, que));
    ESP_ERROR_CHECK(dac_continuous_enable(dac1));
    ESP_LOGI(TAG, "DAC initialized success, DAC DMA is ready");
    ESP_ERROR_CHECK(dac_continuous_start_async_writing(dac1));
}

void audio_speak_path(char *path)
{
    size_t file_size = 0;
    size_t read_size = 0;
    size_t count_read_size = 0;
    size_t chunk_size = CHUNK_SIZE;
    FILE *file = fopen(path, "rb");
    if (!file)
    {
        ESP_LOGE(TAG, "mo file that bai");
        return;
    }
    fseek(file, 0, SEEK_SET);
    file_size = SDcard_GetSize(path);
    uint8_t *readbuffer = heap_caps_malloc(chunk_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!readbuffer)
    {
        ESP_LOGE(TAG, "Cap phat bo nho cho am thanh that bai");
        fclose(file);
        return;
    }
    while (count_read_size < file_size)
    {
        read_size = fread(readbuffer, 1, chunk_size, file);
        if (read_size > 0)
        {
            count_read_size += read_size;
            audio_write_data(dac1, readbuffer, read_size);
        }
        else
        {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    for (int i = 0; i < DESCNUM; i++)
    {
        audio_write_data(dac1, silent_buffer, BUFFER_SIZE);
    }
    fclose(file);
    free(readbuffer);
    return;
}

void audio_test(uint8_t *test, size_t size)
{
    audio_write_data(dac1, (uint8_t *)test, size);
}