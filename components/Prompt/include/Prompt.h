#ifndef PROMPT_H
#define PROMPT_H

#include <stdbool.h>
#include "esp_err.h"

// Cấu trúc lưu trữ thông tin file âm thanh tĩnh
typedef struct
{
    const char *path;
    const char *spoken_text;
} audio_prompt_t;

/**
 * @brief Gọi API Text-to-Speech để tải và lưu audio vào thẻ SD
 */
esp_err_t save_audio_content(const char *content, const char *file_path);

/**
 * @brief Kiểm tra và tải danh sách file âm thanh tiếng Anh.
 *
 * @param force_overwrite Nếu true: Xóa file cũ và tải đè lại toàn bộ (Dùng để đổi ngôn ngữ).
 *                        Nếu false: Chỉ tải những file bị thiếu, bỏ qua file đã có (Tiết kiệm thời gian boot).
 * @return esp_err_t ESP_OK nếu quá trình hoàn tất
 */
esp_err_t init_and_download_english_prompts(bool force_overwrite);

#endif // PROMPT_H