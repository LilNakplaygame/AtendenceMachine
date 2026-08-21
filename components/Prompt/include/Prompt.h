// #ifndef PROMPT_H
// #define PROMPT_H

// #include <stdbool.h>
// #include "esp_err.h"

// // Cấu trúc lưu trữ thông tin file âm thanh tĩnh
// typedef struct
// {
//     const char *path;
//     const char *spoken_text;
// } audio_prompt_t;

// /**
//  * @brief Gọi API Text-to-Speech để tải và lưu audio vào thẻ SD
//  */
// esp_err_t save_audio_content(const char *content, const char *file_path);

// /**
//  * @brief Kiểm tra và tải danh sách file âm thanh tiếng Anh.
//  *
//  * @param force_overwrite Nếu true: Xóa file cũ và tải đè lại toàn bộ (Dùng để đổi ngôn ngữ).
//  *                        Nếu false: Chỉ tải những file bị thiếu, bỏ qua file đã có (Tiết kiệm thời gian boot).
//  * @return esp_err_t ESP_OK nếu quá trình hoàn tất
//  */
// esp_err_t init_and_download_vietnamese_prompts(bool force_overwrite);

// #endif // PROMPT_H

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