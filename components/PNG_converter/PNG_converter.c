#include "PNG_converter.h"

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "pngle.h"

static const char *TAG = "PNG_CONVERT";

typedef struct
{
    FILE *output_file;
    uint16_t *line_buffer;
    uint32_t width;
} converter_data_t;

static void on_init(pngle_t *pngle, uint32_t w, uint32_t h)
{
    converter_data_t *data = (converter_data_t *)pngle_get_user_data(pngle);
    ESP_LOGI(TAG, "Kich thuoc anh: %lu x %lu", w, h);

    data->line_buffer = malloc(w * sizeof(uint16_t));
    data->width = w;

    if (data->line_buffer == NULL)
    {
        ESP_LOGE(TAG, "Khong du bo nho de tao line buffer!");
    }
}

static void on_draw(pngle_t *pngle, uint32_t x, uint32_t y,
                    uint32_t w, uint32_t h, const uint8_t rgba[4])
{
    converter_data_t *data = (converter_data_t *)pngle_get_user_data(pngle);

    if (data->line_buffer == NULL)
        return;

    uint8_t r = rgba[0];
    uint8_t g = rgba[1];
    uint8_t b = rgba[2];

    uint16_t rgb565 = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
    data->line_buffer[x] = rgb565;

    if (x == data->width - 1)
    {
        fwrite(data->line_buffer, sizeof(uint16_t), data->width, data->output_file);
    }
}

void convert_png_to_bin_on_sd(const char *input_path, const char *output_path)
{
    uint8_t read_buffer[1024];
    size_t len;

    FILE *f_in = fopen(input_path, "rb");
    if (!f_in)
    {
        ESP_LOGE(TAG, "Loi! Khong mo duoc file PNG: %s", input_path);
        return;
    }

    FILE *f_out = fopen(output_path, "wb");
    if (!f_out)
    {
        ESP_LOGE(TAG, "Loi! Khong tao duoc file BIN: %s", output_path);
        fclose(f_in);
        return;
    }

    pngle_t *pngle = pngle_new();
    converter_data_t data = {0};
    data.output_file = f_out;

    pngle_set_user_data(pngle, &data);
    pngle_set_init_callback(pngle, on_init);
    pngle_set_draw_callback(pngle, on_draw);

    ESP_LOGI(TAG, "Bat dau chuyen doi...");

    while ((len = fread(read_buffer, 1, sizeof(read_buffer), f_in)) > 0)
    {
        int ret = pngle_feed(pngle, read_buffer, len);
        if (ret < 0)
        {
            ESP_LOGE(TAG, "Loi pngle: %s", pngle_error(pngle));
            break;
        }
    }

    if (data.line_buffer)
    {
        free(data.line_buffer);
    }
    pngle_destroy(pngle);
    fclose(f_in);
    fclose(f_out);

    ESP_LOGI(TAG, "Chuyen doi hoan tat: %s", output_path);
}