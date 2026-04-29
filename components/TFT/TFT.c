#include <stdio.h>
#include "TFT.h"
#include "app.h"
#include "task_manager.h"
#include "sync_service.h"

#define CHUNK_SIZE MAX_SPI_CHUNK_SIZE / 2 // Đảm bảo phù hơp vói dung lượng bus
#define CHUNK_WIDTH 320
#define CHUNK_HEIGHT (uint16_t)(CHUNK_SIZE / CHUNK_WIDTH / 2)
#define WIDTH 320
#define HEIGHT 240

#define IMAGE_ADDR_OFFSET 0x026000

static const char *TAG = "TFT";

static uint16_t *image[2] = {NULL, NULL};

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
        uint8_t data[] = {(x0 >> 8) & 0xFF, x0 & 0xFF, (x1 >> 8) & 0xFF, x1 & 0xFF};
        TFT_WriteData(data, sizeof(data));
    }

    // row address set
    TFT_WriteCommand(0x2B); // RASET
    {
        uint8_t data[] = {(y0 >> 8) & 0xFF, y0 & 0xFF, (y1 >> 8) & 0xFF, y1 & 0xFF};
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
    return err;
}

static void TFT_WriteChar(uint16_t x, uint16_t y, char ch, FontDef font, uint16_t color, uint16_t bgcolor)
{
    uint32_t i, b, j;

    TFT_SetAddressWindow(x, y, x + font.width - 1, y + font.height - 1);

    for (i = 0; i < font.height; i++)
    {
        b = font.data[(ch - 32) * font.height + i];
        for (j = 0; j < font.width; j++)
        {
            if ((b << j) & 0x8000)
            {
                uint8_t data[] = {color >> 8, color & 0xFF};
                TFT_WriteData(data, sizeof(data));
            }
            else
            {
                uint8_t data[] = {bgcolor >> 8, bgcolor & 0xFF};
                TFT_WriteData(data, sizeof(data));
            }
        }
    }
}

static void TFT_WriteString(uint16_t x, uint16_t y, const char *str, FontDef font, uint16_t color, uint16_t bgcolor)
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

    uint8_t pixel[] = {color >> 8, color & 0xFF};
    uint16_t line_size_bytes = w * sizeof(pixel);

    uint8_t *line = malloc(line_size_bytes);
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
    SDCard_Lock(pdMS_TO_TICKS(2000));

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
            if (has_new_request())
            {
                interrupt = true;
                return;
            }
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

void TFT_ShowUserInfo(const char *user_id, const char *user_name, const char *event_content)
{
    int32_t BACKGROUND = TFT_WHITE;
    int32_t FONT_COLOR = TFT_BLACK;

    // 1. Xóa nền màn hình
    TFT_FillScreen(BACKGROUND);

    // 2. Hiện thông điệp (Ví dụ: "Xin chao", "Thanh cong") - Chữ to, màu xanh
    TFT_PrintCentered(20, event_content, Font_16x26, TFT_GREEN, BACKGROUND);

    // 3. Hiện Tên người dùng (Ngay giữa màn hình, dễ nhìn nhất)
    TFT_PrintCentered(60, user_name, Font_16x26, FONT_COLOR, BACKGROUND);

    // 4. Hiện các thông tin phụ (ID)
    uint16_t y_pos = 120;
    uint16_t x_label = 20;
    uint16_t x_value = 100;

    // In User ID (Mã nhân viên / Mã số)
    TFT_WriteString(x_label, y_pos, "ID:", Font_11x18, TFT_DARKGREY, BACKGROUND);
    TFT_WriteString(x_value, y_pos, user_id, Font_11x18, FONT_COLOR, BACKGROUND);

    // (Phòng ban department mình bỏ đi vì trong tft_cmd_t của bạn không có trường này.
    // Nếu bạn muốn hiển thị lại, chỉ cần thêm department vào tft_cmd_t và truyền thêm vào hàm là xong).
}

void TFT_UpdateClockDisplay()
{
    char time_str[16];
    char display_str[32];

    // 1. Lấy giờ hệ thống hiện tại
    time_t now;
    time(&now);
    struct tm timeinfo;
    localtime_r(&now, &timeinfo);

    // 2. Format giờ dạng "HH:MM" (Ví dụ: "14:30")
    // Nếu muốn có cả giây thì dùng "%H:%M:%S"
    strftime(time_str, sizeof(time_str), "%H:%M", &timeinfo);

    // 3. Tọa độ đặt đồng hồ (Góc trên bên phải)
    // Giả sử dùng Font_11x18, chuỗi dài nhất khoảng 9 ký tự ("23:59 (!)") -> tốn ~99 pixels
    // Nên ta đặt x_pos lùi lại khoảng 100px so với mép phải (320 - 110 = 210)
    uint16_t x_pos = 210;
    uint16_t y_pos = 5;

    // 4. Xóa vùng nền cũ để chống nhiễu chữ (Ghosting)
    // Vẽ một hình chữ nhật màu trắng đè lên khu vực đồng hồ cũ
    TFT_FillRectangle(x_pos, y_pos, 110, 20, TFT_WHITE);

    // 5. Kiểm tra độ tin cậy của thời gian và in ra màn hình
    if (sync_service_is_time_valid())
    {
        // Giờ Chuẩn: In bình thường, màu đen (hoặc xanh)
        snprintf(display_str, sizeof(display_str), "%s", time_str);
        TFT_WriteString(x_pos, y_pos, display_str, Font_11x18, TFT_BLACK, TFT_WHITE);
    }
    else
    {
        // Giờ Sai/Chưa Sync: Thêm dấu (!), in màu đỏ để cảnh báo
        snprintf(display_str, sizeof(display_str), "%s (!)", time_str);
        TFT_WriteString(x_pos, y_pos, display_str, Font_11x18, TFT_RED, TFT_WHITE);
    }
}