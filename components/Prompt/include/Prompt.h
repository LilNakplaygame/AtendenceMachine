#pragma once
#include "esp_err.h"
typedef struct
{
    char *path;
    char *prompt_text;
} prompt_format_t;

typedef struct
{
    FILE *fp;
} download_context_t;

/**
 * @brief Thực hiện làm mới nội dung của các âm thanh
 * @return
 * - ESP_OK: Thành công.
 * - ESP_ERR_NO_MEM: Calloc không thành công.
 */
esp_err_t prompt_content(void);

/**
 * @brief Lưu nội dung âm thanh đã tải về vào file
 * @param content nội dung âm thanh (text)
 * @param file_path Đường dẫn file trên SD card để lưu nội dung
 * @return
 * - ESP_OK: Thành công.
 * - ESP_FAIL: Lỗi trong quá trình tải hoặc lưu file.
 */
esp_err_t save_audio_content(const char *content, const char *file_path);
