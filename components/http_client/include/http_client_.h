#ifndef HTTP_CLIENT__H
#define HTTP_CLIENT__H

#include "esp_err.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Khởi tạo HTTP client, load URL từ NVS.
     * @return ESP_OK nếu thành công.
     */
    esp_err_t _http_client_init(void);

    /**
     * @brief Gửi bản tin POST (JSON) đến URL đã lưu.
     * @param[in] data Chuỗi JSON cần gửi.
     * @return ESP_OK nếu gửi thành công và response code 2xx.
     */
    esp_err_t _http_client_post(const char *post_data, char *response_buf, size_t response_len);

    /**
     * @brief Gửi bản tin GET để lấy dữ liệu.
     * @param[out] out_buf Buffer để chứa dữ liệu trả về.
     * @param[in] out_buf_len Độ dài của buffer.
     * @return ESP_OK nếu thành công.
     */
    esp_err_t _http_client_get(char *response_bug, size_t response_len);

    /**
     * @brief Cập nhật URL mới vào RAM và lưu xuống NVS.
     * @param[in] new_url URL mới.
     * @return ESP_OK nếu cập nhật thành công.
     */
    esp_err_t _http_client_update_url(const char *new_url);

#ifdef __cplusplus
}
#endif

#endif // HTTP_CLIENT__H