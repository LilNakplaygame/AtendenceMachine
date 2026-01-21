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