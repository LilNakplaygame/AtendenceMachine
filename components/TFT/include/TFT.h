#ifndef TFT_H
#define TFT_H

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef __cplusplus
extern "C"
{
#endif
#include "TFT_spi.h"
#include "TFT_gpio.h"
#include "fonts.h"
#include "W25Q.h"
#include "SDcard.h"
#include "Sheet.h"
#include "bsp_data_spi_bus.h"

#define TFT_SCREEN_WIDTH 320
#define TFT_SCREEN_HEIGHT 240

#define TFT_MADCTL_MY 0x80
#define TFT_MADCTL_MX 0x40
#define TFT_MADCTL_MV 0x20
#define TFT_MADCTL_ML 0x10
#define TFT_MADCTL_RGB 0x00
#define TFT_MADCTL_BGR 0x08
#define TFT_MADCTL_MH 0x04

/*** Redefine if necessary ***/
#define TFT_SPI_PORT spi
    extern spi_device_handle_t TFT_SPI_PORT;

    // default orientation
    /*
    #define TFT_WIDTH 240
    #define TFT_HEIGHT 320
    #define TFT_ROTATION (TFT_MADCTL_MX | TFT_MADCTL_BGR)
    */
    // rotate right

#define TFT_WIDTH 320
#define TFT_HEIGHT 240
#define TFT_ROTATION (TFT_MADCTL_MX | TFT_MADCTL_MY | TFT_MADCTL_MV | TFT_MADCTL_BGR)

// rotate left
/*
#define TFT_WIDTH  320
#define TFT_HEIGHT 240
#define TFT_ROTATION (TFT_MADCTL_MV | TFT_MADCTL_BGR)
*/

// upside down
/*
#define TFT_WIDTH  240
#define TFT_HEIGHT 320
#define TFT_ROTATION (TFT_MADCTL_MY | TFT_MADCTL_BGR)
*/

/****************************/

// Color definitions
#define TFT_BLACK 0x0000
#define TFT_BLUE 0x001F
#define TFT_RED 0xF800
#define TFT_GREEN 0x07E0
#define TFT_CYAN 0x07FF
#define TFT_MAGENTA 0xF81F
#define TFT_YELLOW 0xFFE0
#define TFT_WHITE 0xFFFF
#define TFT_DARKGREY 0x7BEF
#define TFT_ORANGE 0xFD20
#define TFT_COLOR565(r, g, b) (((r & 0xF8) << 8) | ((g & 0xFC) << 3) | ((b & 0xF8) >> 3))

    // call before initializing any SPI devices

    /**
     * @brief Khởi tạo màn hình TFT và khởi tạo vùng nhớ để DMA để truyền hình ảnh.
     * @return
     * - ESP_OK: thành công.
     * - ESP_ERR_NO_MEM: không đủ RAM.
     * - Mã lỗi nếu khởi tạo spi không thành công.
     */
    esp_err_t TFT_Init(void);

    /**
     * @brief Tắt màn hình
     */
    void TFT_Unsleep(void);

    void TFT_PrintCentered(uint16_t y, const char *text, FontDef font, uint16_t color, uint16_t bgcolor);
    /**
     * @brief Bật màn hình
     */
    void TFT_Sleep(void);

    /**
     * @brief Phủ toàn bộ màn hình một màu.
     * @param[in] color màu để phủ màn hình.
     */
    void TFT_PrintCentered(uint16_t y, const char *text, FontDef font, uint16_t color, uint16_t bgcolor);

    void TFT_FillScreen(uint16_t color);

    void TFT_FillRectangle(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);

    static void swap_image_bytes(uint8_t *data, size_t size);

    static void TFT_DrawImageNoSwap(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t *data);

    void TFT_DrawImage_Queue(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t *data);

    void TFT_DrawImage(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t *data);

    void TFT_WriteString(uint16_t x, uint16_t y, const char *str, FontDef font, uint16_t color, uint16_t bgcolor);
    /**
     * @brief Hiển thị hình ảnh từ SD Card lên màn hình.
     * @param[in] name Tên của hình ảnh, được ánh xạ cho index của một mảng chứa đường dẫn đến file ảnh.
     * @return
     * - ESP_OK nếu mở file thành công.
     * - ESP_FAIL nếu mở file thất bại.
     */
    esp_err_t TFT_ShowImageFromSD(IMAGE name);

    /**
     * @brief Hiển thị GIF từ EEPROM lên màn hình.
     * @param[in] name Tên của GIF, được ánh xạ cho index của một mảng chứa thông tin của GIF
     */
    void TFT_ShowGIFfromEEPROM(GIF_name name);

    /**
     * @brief Phủ trắng màn hình rồi tắt.
     */
    void TFT_ShutDown();

    /**
     * @brief In thông tin thành viên ra màn hình.
     * @param[in] student: con trỏ tới thông tin thành viên cần in.
     * @param[in] event_content: con trỏ tới vùng nhớ chứa nội dung của việc in (Enroll, Update,...)
     */

    void TFT_ShowEventMessage(char *message);

    void TFT_DrawImageTransparent(int16_t x_start, int16_t y_start, int16_t w, int16_t h, const uint16_t *data, uint16_t background_color1, uint16_t background_color2);

    void TFT_DrawLogo(int16_t y_start);

    void TFT_DrawBattery(float v_adc_measured);

    esp_err_t TFT_ShowGIFFromSPIFFS(const char *file_path);

    void TFT_StopGIF();

#ifdef __cplusplus
}
#endif

#endif