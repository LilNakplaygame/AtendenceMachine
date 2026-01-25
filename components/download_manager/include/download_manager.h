#pragma once
#include <esp_err.h>

typedef struct
{
    FILE *fp;
} download_context_t;

/**
 * @brief Tải file từ url.
 * @param[in] url dường dẫn đến file cần tải.
 * @param[in] file_path đường dẫn đến nơi lưu file
 * @return ESP_OK nếu thực hiện thành công
 */
esp_err_t dl_manager_secure_download(const char *url, const char *file_path);
