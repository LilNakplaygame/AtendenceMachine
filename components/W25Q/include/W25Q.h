#ifndef __W25Q_H__
#define __W25Q_H__

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"

#define W25Q_CS 19
#define W25Q_CLK_SPEED 20 * 1000 * 1000

#define W25Q_ENABLE_RESET 0x66
#define W25Q_RESET 0x99
#define W25Q_WRITE_ENABLE 0x06
#define W25Q_WRITE_DISABLE 0x04
#define W25Q_ERASE 0xC7

#define STATUS_REG_1_READ 0x05
#define STATUS_REG_1_WRITE 0x01
#define BUSY_BIT 0

typedef enum
{
    BLOCK_4KB = 0x20,
    BLOCK_32KB = 0x52,
    BLOCK_64KB = 0xD8
} block_erase;

/**
 * @brief Cấu hình eeprom.
 * @return
 * - ESP_OK nếu thành công.
 * - Mã lỗi nếu có lỗi.
 */
esp_err_t W25Q_init(void);

/**
 * @brief Đọc giá trị tại địa chỉ truyền vào.
 * @note: Đọc địa chỉ chứa các dữ liệu được lưu ở file data.txt.
 * @param[in] address Địa chỉ đọc.
 * @param[in] data Con trỏ đến vùng nhớ để lưu dữ liệu đọc.
 * @param[in] data_size Số lượng dữ liệu cần đọc.
 * @return
 * - ESP_OK nếu thành công.
 * - Mã lỗi nếu có lỗi.
 */
esp_err_t W25Q_read(uint32_t address, uint8_t *data, size_t data_size);

/**
 * @brief Xóa hết dữ liệu trong eeprom ngoài.
 * @return
 * - ESP_OK nếu thành công.
 * - Mã lỗi nếu có lỗi.
 */
esp_err_t W25Q_erase_chip(void);

/**
 * @brief Xóa một khối dữ liệu tính từ địa chỉ truyền vào.
 * @param[in] address Địa chỉ bắt đầu xóa.
 * @param[in] block Lượng dữ liệu cần xóa.
 * @return
 * - ESP_OK nếu thành công.
 * - Mã lỗi nếu có lỗi.
 */
esp_err_t W25Q_erase(uint32_t address, block_erase block);

/**
 * @brief Xóa một ảnh bắt đầu từ địa chỉ truyền vào
 * @note: Đọc địa chỉ chứa các dữ liệu được lưu ở file data.txt.
 * @param[in] address Địa chỉ của ảnh cần xóa.
 * @return
 * - ESP_OK nếu thành công.
 * - Mã lỗi nếu có lỗi.
 */
esp_err_t W25Q_erase_image(uint32_t address);

/**
 * @brief Lưu một ảnh có dữ liệu nằm ở file data.h bắt đầu từ địa chỉ truyền vào.
 * @attention Sẽ xóa 152KB ở vùng nhớ đó để lưu ảnh
 * @note Mở file data.txt để ghi địa chỉ đã ưu ảnh vào.
 * @param[in] address Địa chỉ lưu ảnh.
 * @return
 * - ESP_OK nếu thành công.
 * - Mã lỗi nếu có lỗi.
 */
esp_err_t W25Q_program_image(uint32_t address);

#endif