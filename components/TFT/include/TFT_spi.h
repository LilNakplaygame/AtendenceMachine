#pragma once

#include "driver/spi_master.h"
#include "esp_log.h"

#define TFT_MOSI 23
#define TFT_CLK 18

#define MAX_SPI_CHUNK_SIZE 38400
#define TFT_SPI_CLOCK_SPEED 20 * 1000 * 1000

extern SemaphoreHandle_t transmit_done_semaphore;

/**
 * @brief Khởi tạo SPI bus cho màn hình TFT
 * @return ESP_OK nếu thành công, mã lỗi nếu thất bại
 */
esp_err_t TFT_SPI_init(void);

/**
 * @brief Gửi dữ liệu đồng bộ qua SPI
 * @param[in] data Con trỏ tới dữ liệu (Nên ở trong DRAM hoặc DMA capable memory nếu len lớn)
 * @param[in] len Độ dài dữ liệu (bytes)
 * @return ESP_OK nếu truyền thành công
 */
esp_err_t TFT_SPI_transmit(const uint8_t *data, size_t len);

/**
 * @brief Gửi dữ liệu bất đồng bộ qua SPI
 * @param[in] data Con trỏ tới dữ liệu (Nên ở trong DRAM hoặc DMA capable memory nếu len lớn)
 * @param[in] len Độ dài dữ liệu (bytes)
 * @return ESP_OK nếu truyền thành công
 */
esp_err_t TFT_SPI_queue_transmit(const uint8_t *data, size_t len);

/**
 * @brief Đợi việc truyền dữ liệu đồng bộ thực hiện xong
 * @return
 * - ESP_OK nếu truyền thành công
 * - Mã lỗi nếu có lỗi
 */
esp_err_t TFT_SPI_Wait_And_Cleanup();