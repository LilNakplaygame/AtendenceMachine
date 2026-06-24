#include <stdio.h>
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "TFT.h"
#include "string.h"
#include "ceec.h"
#include "uit_20.h"
#include "esp_log.h"

#ifdef __cplusplus
extern "C"
{
#endif

#include "AnimatedGIF.h"

#ifdef __cplusplus
}
#endif
#define CHUNK_SIZE MAX_SPI_CHUNK_SIZE / 2 // Đảm bảo phù hơp vói dung lượng bus
#define CHUNK_WIDTH 320
#define CHUNK_HEIGHT (uint16_t)(CHUNK_SIZE / CHUNK_WIDTH / 2)
#define WIDTH 320
#define HEIGHT 240

#define LOGO_WIDTH 40
#define LOGO_HEIGHT 40

#define IMAGE_ADDR_OFFSET 0x026000

static AnimatedGIF gif;
static FILE *gif_file_handle = NULL;

static const char *TAG = "TFT";

static uint16_t *image[2] = {NULL, NULL};

volatile bool bStopGIF = false;

static void TFT_WriteCommand(uint8_t cmd)
{
    gpio_set_level(TFT_DC, 0);
    TFT_SPI_transmit(&cmd, 1);
}

void TFT_Sleep()
{
    TFT_WriteCommand(0x10);
    vTaskDelay(pdMS_TO_TICKS(120));
    gpio_set_level(TFT_LED, 0);
}

void TFT_Unsleep()
{
    TFT_WriteCommand(0x11);
    vTaskDelay(pdMS_TO_TICKS(120));
    gpio_set_level(TFT_LED, 1);
}

static void TFT_Reset()
{
    gpio_set_level(TFT_RES, 0);
    vTaskDelay(pdMS_TO_TICKS(120));
    gpio_set_level(TFT_RES, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
}

static void TFT_WriteData(uint8_t *buff, size_t buff_size)
{
    gpio_set_level(TFT_DC, 1);

    uint8_t *current_buff = buff;
    size_t bytes_remaining = buff_size;

    while (bytes_remaining > 0)
    {
        size_t chunk_size = (bytes_remaining > MAX_SPI_CHUNK_SIZE) ? MAX_SPI_CHUNK_SIZE : bytes_remaining;
        TFT_SPI_transmit(current_buff, chunk_size);

        bytes_remaining -= chunk_size;
        current_buff += chunk_size;
    }
}

static void TFT_WriteData_Queue(uint8_t *buff, size_t buff_size)
{
    gpio_set_level(TFT_DC, 1);

    uint8_t *current_buff = buff;
    size_t bytes_remaining = buff_size;

    while (bytes_remaining > 0)
    {
        size_t chunk_size = (bytes_remaining > MAX_SPI_CHUNK_SIZE) ? MAX_SPI_CHUNK_SIZE : bytes_remaining;
        TFT_SPI_queue_transmit(current_buff, chunk_size);

        bytes_remaining -= chunk_size;
        current_buff += chunk_size;
    }
}

static void TFT_SetAddressWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    // column address set
    TFT_WriteCommand(0x2A); // CASET
    {
        uint8_t data[] = {(uint8_t)((x0 >> 8) & 0xFF), (uint8_t)(x0 & 0xFF), (uint8_t)((x1 >> 8) & 0xFF), (uint8_t)(x1 & 0xFF)};
        TFT_WriteData(data, sizeof(data));
    }

    // row address set
    TFT_WriteCommand(0x2B); // RASET
    {
        uint8_t data[] = {(uint8_t)((y0 >> 8) & 0xFF), (uint8_t)(y0 & 0xFF), (uint8_t)((y1 >> 8) & 0xFF), (uint8_t)(y1 & 0xFF)};
        TFT_WriteData(data, sizeof(data));
    }

    // write to RAM
    TFT_WriteCommand(0x2C); // RAMWR
}

esp_err_t TFT_Init()
{
    esp_err_t err = TFT_SPI_init();
    if (err != ESP_OK)
    {
        return err;
    }
    TFT_gpio_init();
    image[0] = (uint16_t *)heap_caps_malloc(sizeof(uint8_t) * CHUNK_SIZE, MALLOC_CAP_DMA);
    image[1] = (uint16_t *)heap_caps_malloc(sizeof(uint8_t) * CHUNK_SIZE, MALLOC_CAP_DMA);
    if (!image[0] || !image[1])
    {
        ESP_LOGE(TAG, "Khong du bo nho DMA cho image");
        free(image[0]);
        free(image[1]);
        return ESP_ERR_NO_MEM;
    }
    TFT_Reset();

    // SOFTWARE RESET
    TFT_WriteCommand(0x01);
    vTaskDelay(pdMS_TO_TICKS(1000));

    // POWER CONTROL A
    TFT_WriteCommand(0xCB);
    {
        uint8_t data[] = {0x39, 0x2C, 0x00, 0x34, 0x02};
        TFT_WriteData(data, sizeof(data));
    }

    // POWER CONTROL B
    TFT_WriteCommand(0xCF);
    {
        uint8_t data[] = {0x00, 0xC1, 0x30};
        TFT_WriteData(data, sizeof(data));
    }

    // DRIVER TIMING CONTROL A
    TFT_WriteCommand(0xE8);
    {
        uint8_t data[] = {0x85, 0x00, 0x78};
        TFT_WriteData(data, sizeof(data));
    }

    // DRIVER TIMING CONTROL B
    TFT_WriteCommand(0xEA);
    {
        uint8_t data[] = {0x00, 0x00};
        TFT_WriteData(data, sizeof(data));
    }

    // POWER ON SEQUENCE CONTROL
    TFT_WriteCommand(0xED);
    {
        uint8_t data[] = {0x64, 0x03, 0x12, 0x81};
        TFT_WriteData(data, sizeof(data));
    }

    // PUMP RATIO CONTROL
    TFT_WriteCommand(0xF7);
    {
        uint8_t data[] = {0x20};
        TFT_WriteData(data, sizeof(data));
    }

    // POWER CONTROL,VRH[5:0]
    TFT_WriteCommand(0xC0);
    {
        uint8_t data[] = {0x23};
        TFT_WriteData(data, sizeof(data));
    }

    // POWER CONTROL,SAP[2:0];BT[3:0]
    TFT_WriteCommand(0xC1);
    {
        uint8_t data[] = {0x10};
        TFT_WriteData(data, sizeof(data));
    }

    // VCM CONTROL
    TFT_WriteCommand(0xC5);
    {
        uint8_t data[] = {0x3E, 0x28};
        TFT_WriteData(data, sizeof(data));
    }

    // VCM CONTROL 2
    TFT_WriteCommand(0xC7);
    {
        uint8_t data[] = {0x86};
        TFT_WriteData(data, sizeof(data));
    }

    // MEMORY ACCESS CONTROL
    TFT_WriteCommand(0x36);
    {
        uint8_t data[] = {0x48};
        TFT_WriteData(data, sizeof(data));
    }

    // PIXEL FORMAT
    TFT_WriteCommand(0x3A);
    {
        uint8_t data[] = {0x55};
        TFT_WriteData(data, sizeof(data));
    }

    // FRAME RATIO CONTROL, STANDARD RGB COLOR
    TFT_WriteCommand(0xB1);
    {
        uint8_t data[] = {0x00, 0x18};
        TFT_WriteData(data, sizeof(data));
    }

    // DISPLAY FUNCTION CONTROL
    TFT_WriteCommand(0xB6);
    {
        uint8_t data[] = {0x08, 0x82, 0x27};
        TFT_WriteData(data, sizeof(data));
    }

    // 3GAMMA FUNCTION DISABLE
    TFT_WriteCommand(0xF2);
    {
        uint8_t data[] = {0x00};
        TFT_WriteData(data, sizeof(data));
    }

    // GAMMA CURVE SELECTED
    TFT_WriteCommand(0x26);
    {
        uint8_t data[] = {0x01};
        TFT_WriteData(data, sizeof(data));
    }

    // POSITIVE GAMMA CORRECTION
    TFT_WriteCommand(0xE0);
    {
        uint8_t data[] = {0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1,
                          0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00};
        TFT_WriteData(data, sizeof(data));
    }

    // NEGATIVE GAMMA CORRECTION
    TFT_WriteCommand(0xE1);
    {
        uint8_t data[] = {0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1,
                          0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F};
        TFT_WriteData(data, sizeof(data));
    }

    // EXIT SLEEP
    TFT_Unsleep();

    // TURN ON DISPLAY
    TFT_WriteCommand(0x29);

    // MADCTL
    TFT_WriteCommand(0x36);
    {
        uint8_t data[] = {TFT_ROTATION};
        TFT_WriteData(data, sizeof(data));
    }
    swap_image_bytes((uint8_t *)uit, sizeof(uit));
    return err;
}

static void TFT_WriteChar(uint16_t x, uint16_t y, char ch, FontDef font, uint16_t color, uint16_t bgcolor)
{
    uint32_t i, b, j;
    uint32_t pixel_count = font.width * font.height;

    // Tạo 1 mảng buffer trong RAM (Dùng DMA để truyền SPI tốc độ cao)
    uint8_t *char_buf = (uint8_t *)heap_caps_malloc(pixel_count * 2, MALLOC_CAP_DMA);
    if (char_buf == NULL)
        return; // Hết RAM thì nghỉ vẽ

    uint32_t idx = 0;
    for (i = 0; i < font.height; i++)
    {
        b = font.data[(ch - 32) * font.height + i];
        for (j = 0; j < font.width; j++)
        {
            if ((b << j) & 0x8000)
            {
                char_buf[idx++] = color >> 8;
                char_buf[idx++] = color & 0xFF;
            }
            else
            {
                char_buf[idx++] = bgcolor >> 8;
                char_buf[idx++] = bgcolor & 0xFF;
            }
        }
    }

    // Set khung và bắn nguyên 1 cục data qua SPI trong 1 nhịp duy nhất
    TFT_SetAddressWindow(x, y, x + font.width - 1, y + font.height - 1);
    TFT_WriteData(char_buf, idx);

    // Nhớ giải phóng RAM
    free(char_buf);
}

static void drawPixel(int16_t x, int16_t y, uint16_t color)
{
    if (x < 0 || x >= TFT_SCREEN_WIDTH || y < 0 || y >= TFT_SCREEN_HEIGHT)
    {
        return;
    }
    TFT_SetAddressWindow(x, y, x, y);
    uint8_t data[] = {(uint8_t)(color >> 8), (uint8_t)(color & 0xFF)};
    TFT_WriteData(data, sizeof(data));
}

/**
 * @brief Vẽ ảnh lên màn hình và bỏ qua màu nền chỉ định
 *
 * @param x_start        Tọa độ X bắt đầu vẽ
 * @param y_start        Tọa độ Y bắt đầu vẽ
 * @param w              Chiều rộng ảnh
 * @param h              Chiều cao ảnh
 * @param data           Mảng dữ liệu ảnh (pointer tới uint16_t)
 * @param background_color Giá trị màu cần xóa (ví dụ 0x0000 cho màu đen)
 */
void TFT_DrawImageTransparent(int16_t x_start, int16_t y_start, int16_t w, int16_t h, const uint16_t *data, uint16_t background_color1, uint16_t background_color2)
{
    for (int16_t y = 0; y < h; y++)
    {
        for (int16_t x = 0; x < w; x++)
        {
            uint16_t pixelColor = data[y * w + x];
            if (pixelColor != background_color1 && pixelColor != background_color2)
            {
                drawPixel(x_start + x, y_start + y, pixelColor);
            }
        }
    }
}

void TFT_WriteString(uint16_t x, uint16_t y, const char *str, FontDef font, uint16_t color, uint16_t bgcolor)
{
    while (*str)
    {
        if (x + font.width >= TFT_WIDTH)
        {
            x = 0;
            y += font.height;
            if (y + font.height >= TFT_HEIGHT)
            {
                break;
            }

            if (*str == ' ')
            {
                x += font.width;
                str++;
                continue;
            }
        }

        TFT_WriteChar(x, y, *str, font, color, bgcolor);
        x += font.width;
        str++;
    }
}

void TFT_PrintCentered(uint16_t y, const char *text, FontDef font, uint16_t color, uint16_t bgcolor)
{
    uint16_t text_width = strlen(text) * font.width;
    uint16_t x = (text_width < 320) ? (320 - text_width) / 2 : 0;
    TFT_WriteString(x, y, text, font, color, bgcolor);
}

void TFT_FillRectangle(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if ((w == 0) || (h == 0))
        return;

    if ((x + w - 1) >= TFT_WIDTH)
        w = TFT_WIDTH - x;
    if ((y + h - 1) >= TFT_HEIGHT)
        h = TFT_HEIGHT - y;

    TFT_SetAddressWindow(x, y, x + w - 1, y + h - 1);

    uint8_t pixel[] = {(uint8_t)(color >> 8), (uint8_t)(color & 0xFF)};
    uint16_t line_size_bytes = w * sizeof(pixel);

    uint8_t *line = (uint8_t *)heap_caps_malloc(line_size_bytes, MALLOC_CAP_DMA);
    if (line == NULL)
    {
        return;
    }
    for (uint16_t i = 0; i < w; ++i)
        memcpy(line + i * sizeof(pixel), pixel, sizeof(pixel));

    gpio_set_level(TFT_DC, 1);
    for (uint16_t j = h; j > 0; j--)
    {
        TFT_SPI_transmit(line, line_size_bytes);
    }

    free(line);
}

void TFT_FillScreen(uint16_t color)
{
    TFT_FillRectangle(0, 0, TFT_WIDTH, TFT_HEIGHT, color);
}

void TFT_DrawImage(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t *data)
{
    if ((x >= TFT_WIDTH) || (y >= TFT_HEIGHT))
        return;
    if ((x + w - 1) >= TFT_WIDTH)
        return;
    if ((y + h - 1) >= TFT_HEIGHT)
        return;
    for (uint16_t i = 0; i < (uint16_t)w * h; i++)
    {
        data[i] = (data[i] << 8) | (data[i] >> 8);
    }
    TFT_SetAddressWindow(x, y, x + w - 1, y + h - 1);
    TFT_WriteData((uint8_t *)data, sizeof(uint16_t) * w * h);
}

static void swap_image_bytes(uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size; i += 2)
    {
        uint8_t temp = data[i];
        data[i] = data[i + 1];
        data[i + 1] = temp;
    }
}

static void TFT_DrawImageNoSwap(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t *data)
{
    if ((x >= TFT_WIDTH) || (y >= TFT_HEIGHT))
        return;
    if ((x + w - 1) >= TFT_WIDTH)
        return;
    if ((y + h - 1) >= TFT_HEIGHT)
        return;
    TFT_SetAddressWindow(x, y, x + w - 1, y + h - 1);
    TFT_WriteData((uint8_t *)data, sizeof(uint16_t) * w * h);
}

void TFT_DrawImage_Queue(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t *data)
{
    if ((x >= TFT_WIDTH) || (y >= TFT_HEIGHT))
        return;
    if ((x + w - 1) >= TFT_WIDTH)
        return;
    if ((y + h - 1) >= TFT_HEIGHT)
        return;
    for (uint16_t i = 0; i < (uint16_t)w * h; i++)
    {
        data[i] = (data[i] << 8) | (data[i] >> 8);
    }
    TFT_SetAddressWindow(x, y, x + w - 1, y + h - 1);
    TFT_WriteData_Queue((uint8_t *)data, sizeof(uint16_t) * w * h);
}

esp_err_t TFT_ShowImageFromSD(IMAGE name)
{
    SDCard_Lock();

    int index = 0;
    const char *path = image_path_array[name].image_path;

    // 2. MỞ FILE
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        ESP_LOGE(TAG, "Failed to open: %s", path);
        SDcard_Unlock(); // QUAN TRỌNG: Phải unlock trước khi thoát
        return ESP_FAIL;
    }

    // Đọc chunk đầu tiên (Tiền xử lý)
    size_t z = fread(image[index], sizeof(uint8_t), CHUNK_SIZE, f);
    if (z == 0)
    {
        fclose(f);
        SDcard_Unlock();
        return ESP_FAIL;
    }

    // 3. VÒNG LẶP ĐỌC VÀ VẼ (PING-PONG BUFFER)
    for (int i = 0; i < (TFT_HEIGHT / CHUNK_HEIGHT) - 1; i++)
    {
        // Ra lệnh vẽ (Sử dụng DMA nên không block CPU nhiều)
        TFT_DrawImage_Queue(0, i * CHUNK_HEIGHT, CHUNK_WIDTH, CHUNK_HEIGHT, image[index]);

        // Đổi buffer (Ping-pong)
        index = (index + 1) % 2;

        // Đọc chunk tiếp theo từ SD Card TRONG KHI DMA ĐANG VẼ chunk trước
        // Đây là chỗ tối ưu đa nhiệm: CPU đọc SD card, DMA đẩy dữ liệu ra màn hình
        z = fread(image[index], sizeof(uint8_t), CHUNK_SIZE, f);

        // Đợi cho đến khi DMA vẽ xong chunk trước đó thì mới được lặp tiếp
        // để đảm bảo không ghi đè vào buffer đang vẽ
        TFT_SPI_Wait_And_Cleanup();

        if (z < CHUNK_SIZE && i < (TFT_HEIGHT / CHUNK_HEIGHT) - 2)
        {
            break;
        }
    }

    TFT_DrawImage_Queue(0, TFT_HEIGHT - CHUNK_HEIGHT, CHUNK_WIDTH, CHUNK_HEIGHT, image[index]);
    TFT_SPI_Wait_And_Cleanup();

    fclose(f);
    SDcard_Unlock();

    return ESP_OK;
}

void TFT_ShowGIFfromEEPROM(GIF_name name)
{
    GIF_infor infor = GIF_infor_array[name];
    uint32_t offset = 0;
    for (int i = 0; i < infor.n_frame; i++)
    {
        for (int j = 0; j < HEIGHT / CHUNK_HEIGHT; j++)
        {
            W25Q_read(infor.addr + j * CHUNK_SIZE, (uint8_t *)image[0], CHUNK_SIZE);
            TFT_DrawImage(0, j * CHUNK_HEIGHT, CHUNK_WIDTH, CHUNK_HEIGHT, image[0]);
            offset += 2 * CHUNK_SIZE;
        }
        vTaskDelay(pdMS_TO_TICKS(70));
        infor.addr += IMAGE_ADDR_OFFSET;
    }
}

void TFT_ShutDown()
{
    TFT_FillScreen(TFT_WHITE);
    vTaskDelay(pdMS_TO_TICKS(100));
    TFT_Sleep();
    vTaskDelay(pdMS_TO_TICKS(100));
}

static void TFT_PrintCenterScreen(const char *text, FontDef font, uint16_t color, uint16_t bgcolor)
{
    uint16_t text_width = strlen(text) * font.width;
    uint16_t text_height = font.height;

    uint16_t x = (text_width < 320) ? (320 - text_width) / 2 : 0;
    uint16_t y = (text_height < 240) ? (240 - text_height) / 2 : 0;

    TFT_WriteString(x, y, text, font, color, bgcolor);
}

void TFT_ShowEventMessage(char *message)
{
    TFT_FillScreen(TFT_WHITE);
    TFT_PrintCentered(100, message, Font_16x26, TFT_BLACK, TFT_WHITE);
}

void TFT_DrawLogo(int16_t y_start)
{
    TFT_DrawImageNoSwap(TFT_WIDTH - LOGO_WIDTH, y_start, LOGO_WIDTH, LOGO_HEIGHT, (uint16_t *)uit);
    TFT_DrawImageTransparent(TFT_WIDTH - LOGO_WIDTH, y_start + LOGO_HEIGHT, LOGO_WIDTH, LOGO_HEIGHT, (uint16_t *)ceec, 0x0000, 0xFFFF);
}

void TFT_DrawBattery(float v_adc_measured)
{
    float v_battery = v_adc_measured * 2.0f;
    const uint16_t x = 2;
    const uint16_t y = 2;
    const uint16_t bat_w = 20;
    const uint16_t bat_h = 7;
    // Màu nền pin
    const uint16_t bg_color = TFT_WHITE;

    float percentage = (v_battery - 3.4f) / (4.15f - 3.4f);
    if (percentage > 1.0f)
        percentage = 1.0f;
    if (percentage < 0.0f)
        percentage = 0.0f;

    uint16_t bar_color = TFT_GREEN;
    if (percentage <= 0.15f)
    {
        bar_color = TFT_RED;
    }
    else if (percentage <= 0.40f)
    {
        bar_color = TFT_ORANGE;
    }

    uint16_t filled_w = (uint16_t)(percentage * bat_w);
    uint16_t empty_w = bat_w - filled_w;

    if (filled_w > 0)
    {
        TFT_FillRectangle(x, y, filled_w, bat_h, bar_color);
    }

    if (empty_w > 0)
    {
        TFT_FillRectangle(x + filled_w, y, empty_w, bat_h, bg_color);
    }

    uint16_t tip_w = 2;
    uint16_t tip_h = 4;
    uint16_t tip_x = x + bat_w;
    uint16_t tip_y = y + (bat_h - tip_h) / 2;

    if (percentage > 0.95f)
    {
        TFT_FillRectangle(tip_x, tip_y, tip_w, tip_h, bar_color);
    }
    else
    {
        TFT_FillRectangle(tip_x, tip_y, tip_w, tip_h, bg_color);
    }
}

static void *GIF_OpenFile(const char *fname, int32_t *pSize)
{
    gif_file_handle = fopen(fname, "rb");
    if (gif_file_handle)
    {
        setvbuf(gif_file_handle, NULL, _IOFBF, 8192);
        fseek(gif_file_handle, 0, SEEK_END);
        *pSize = ftell(gif_file_handle);
        fseek(gif_file_handle, 0, SEEK_SET);
        return (void *)gif_file_handle;
    }
    return NULL;
}

static void GIF_CloseFile(void *pHandle)
{
    FILE *f = (FILE *)pHandle;
    if (f)
        fclose(f);
}

static int64_t total_read_time_us = 0;
static int64_t total_draw_time_us = 0;

static int32_t GIF_ReadFile(GIFFILE *pFile, uint8_t *pBuf, int32_t iLen)
{
    int64_t t_start = esp_timer_get_time();

    FILE *f = (FILE *)pFile->fHandle;
    size_t bytesRead = fread(pBuf, 1, iLen, f);
    pFile->iPos += bytesRead;

    total_read_time_us += (esp_timer_get_time() - t_start);
    return bytesRead;
}

static int32_t GIF_SeekFile(GIFFILE *pFile, int32_t iPosition)
{
    FILE *f = (FILE *)pFile->fHandle;
    fseek(f, iPosition, SEEK_SET);

    pFile->iPos = iPosition;

    return iPosition;
}

static int current_chunk_lines = 0;
static int chunk_start_y = 0;

static void GIF_DrawCallback(GIFDRAW *pDraw)
{
    int64_t t_start = esp_timer_get_time();

    uint8_t *pPixels = (uint8_t *)pDraw->pPixels;
    uint16_t *pPaletteRGB565 = (uint16_t *)pDraw->pPalette;

    int y = pDraw->y + pDraw->iY;
    int width = pDraw->iWidth;

    if (pDraw->ucHasTransparency)
    {
        static uint16_t line_buffer[320];
        uint8_t ucTransparentIndex = pDraw->ucTransparent;
        int start_x = -1;
        int count = 0;

        for (int x = 0; x < width; x++)
        {
            uint8_t pixel_index = pPixels[x];
            if (pixel_index != ucTransparentIndex)
            {
                if (start_x == -1)
                    start_x = x;
                line_buffer[count++] = __builtin_bswap16(pPaletteRGB565[pixel_index]);
            }
            else
            {
                if (start_x != -1)
                {
                    TFT_DrawImageNoSwap(pDraw->iX + start_x, y, count, 1, line_buffer);
                    start_x = -1;
                    count = 0;
                }
            }
        }
        if (start_x != -1)
        {
            TFT_DrawImageNoSwap(pDraw->iX + start_x, y, count, 1, line_buffer);
        }
    }
    else
    {
        if (image[0] != NULL)
        {
            if (current_chunk_lines == 0)
            {
                chunk_start_y = y;
            }

            for (int x = 0; x < width; x++)
            {
                image[0][current_chunk_lines * width + x] = __builtin_bswap16(pPaletteRGB565[pPixels[x]]);
            }

            current_chunk_lines++;

            if (current_chunk_lines == CHUNK_HEIGHT || pDraw->y == pDraw->iHeight - 1)
            {
                TFT_DrawImageNoSwap(pDraw->iX, chunk_start_y, width, current_chunk_lines, image[0]);
                current_chunk_lines = 0;
            }
        }
    }

    total_draw_time_us += (esp_timer_get_time() - t_start);
}

static void *GIF_Alloc_Wrapper(uint32_t iSize)
{
    printf("[TFT_DEBUG] Cấp phát bộ nhớ IRAM cho GIF: %ld bytes\n", iSize);
    return heap_caps_malloc(iSize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

static void GIF_Free_Wrapper(void *pPtr)
{
    printf("[TFT_DEBUG] Giải phóng bộ nhớ SPIRAM cho GIF\n");
    heap_caps_free(pPtr);
}

esp_err_t TFT_ShowGIFFromSPIFFS(const char *file_path)
{
    gif.begin(GIF_PALETTE_RGB565_LE);

    if (!gif.open(file_path, GIF_OpenFile, GIF_CloseFile, GIF_ReadFile, GIF_SeekFile, GIF_DrawCallback))
    {
        ESP_LOGE(TAG, "Không thể mở file GIF: %s", file_path);
        return ESP_FAIL;
    }

    gif.setDrawType(GIF_DRAW_RAW);

    current_chunk_lines = 0;

    ESP_LOGI(TAG, "GIF Mapped thành công: %dx%d", gif.getCanvasWidth(), gif.getCanvasHeight());

    int iDelay = 0;

    while (1)
    {
        if (bStopGIF)
            break;

        total_read_time_us = 0;
        total_draw_time_us = 0;

        int64_t start_time = esp_timer_get_time();
        int rc = gif.playFrame(false, &iDelay, NULL);
        int64_t end_time = esp_timer_get_time();

        int frame_process_time_ms = (end_time - start_time) / 1000;
        int read_ms = total_read_time_us / 1000;
        int draw_ms = total_draw_time_us / 1000;
        int decode_ms = frame_process_time_ms - read_ms - draw_ms;

        printf("[PROFILE] TỔNG: %d ms | Đọc: %d ms | Vẽ SPI: %d ms | Decode: %d ms\n",
               frame_process_time_ms, read_ms, draw_ms, decode_ms);

        if (rc < 0)
        {
            ESP_LOGE(TAG, "Lỗi giải mã: %d", gif.getLastError());
            break;
        }
        if (rc == 0)
        {
            gif.reset();
            continue;
        }

        vTaskDelay(pdMS_TO_TICKS(1));
    }

    gif.close();
    return ESP_OK;
}

void TFT_StopGIF()
{
    bStopGIF = true;
}