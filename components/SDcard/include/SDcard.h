#pragma once

#include <esp_err.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>
#include <dirent.h>
#include <sys/stat.h>
#include "driver/spi_master.h"
#include "driver/sdspi_host.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <errno.h>

#define SDCARD_CS   36
#define SDCARD_MOSI 37
#define SDCARD_SCLK 38
#define SDCARD_MISO 39

typedef struct
{
    FILE *output_file;
    uint16_t *line_buffer;
    uint32_t width;
} converter_data_t;

esp_err_t SDcard_Init(void);

esp_err_t SDcard_Remount(void);

void SDCard_Lock();

void SDcard_Unlock();

bool SDcard_file_exists(const char *path);

long SDcard_GetSize(const char *path);

/**
 * @brief Đọc file từ đường dẫn
 *        Lưu vào con trỏ truyền vào và đọc từ vị trí offset
 * @param[in] path Đường dẫn đến file.
 * @param[out] chunk_buffer Địa chỉ con trỏ để lưu dữ liệu
 * @param[in] offset Vị trí bắt đầu đọc.
 * @param[in] chunk_size Số byte cần đọc.
 * @return
 * - ESP_OK nếu đọc thành công.
 * - ESP_FAIL nếu mở file không được.
 */
esp_err_t SDcard_Read(const char *path, uint8_t *chunk_buffer, uint32_t offset, size_t chunk_size);

/**
 * @brief Xóa file
 * @param[in] path Đường dẫn đến file cần xóa.
 * @return
 * - ESP_OK nếu xóa thành công.
 * - ESP_FAIL nếu không xóa được.
 */
esp_err_t SDcard_Delete(const char *path);

/**
 * @brief List toàn bộ thư mục trong đường dẫn truyền vào.
 * @param[in] base_path đường dẫn gốc để list
 * @param[in] depth Chỉ dùng để đệ quy để hiển thị cho đẹp. (truyền vào 0 khi gọi).
 * @return
 * - ESP_OK nếu đọc thành công.
 * - ESP_FAIL nếu không mở được thư mục
 */
esp_err_t SDcard_list(const char *base_path);

esp_err_t SDcard_RotateLogIfNeeded(const char *file_path, const char *backup_path, long max_size);

long SDcard_GetOffsetOfLastLines(const char *path, int line_count);

esp_err_t SDcard_Rename(const char *old_path, const char *new_path);
