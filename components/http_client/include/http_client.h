// #ifndef HTTP_CLIENT_H
// #define HTTP_CLIENT_H

// #include "esp_err.h"
// #include <stddef.h>

// #ifdef __cplusplus
// extern "C"
// {
// #endif

//     esp_err_t http_client_init(void);

//     esp_err_t http_client_update_url(const char *new_url);

//     esp_err_t firebase_client_get(const char *path, char *response_buf, size_t response_len);

//     esp_err_t firebase_client_post(const char *path, const char *json_data, char *response_buf, size_t response_len);

//     esp_err_t firebase_client_put(const char *path, const char *json_data, char *response_buf, size_t response_len);

// #ifdef __cplusplus
// }
// #endif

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
    esp_err_t _http_client_post(const char *action, const char *post_data, char *response_buf, size_t response_len);

    /**
     * @brief Gửi bản tin GET để lấy dữ liệu.
     * @param[out] out_buf Buffer để chứa dữ liệu trả về.
     * @param[in] out_buf_len Độ dài của buffer.
     * @return ESP_OK nếu thành công.
     */
    esp_err_t _http_client_get(const char *action, char *response_buf, size_t response_len);
    /**
     * @brief Cập nhật URL mới vào RAM và lưu xuống NVS.
     * @param[in] new_url URL mới.
     * @param[in] key NVS key.
     * @return ESP_OK nếu cập nhật thành công.
     */
    esp_err_t _http_client_update_url(const char *new_url);

    /**
     * @brief Cập nhập đoạn file wav mới
     * @param[in] post_data Đoạn text cần chuyển thành âm thanh.
     * @param[in] file_path Đường dẫn đến file âm thanh.
     * @return ESP_OK nếu thành công
     */
    esp_err_t http_client_secure_download(const char *post_data, const char *file_path);

    /**
     * @brief Thực hiện prompt nội dung mới
     * @param[in] post_data Câu prompt
     * @param[out] JSON_response phản hồi nhận về
     * @return ESP_OK nếu thành công
     */
    esp_err_t http_client_promt_content(char *post_data, char *JSON_response);

    esp_err_t http_client_get_url_from_gas(const char *email, char *out_url, size_t out_len);

    esp_err_t http_client_get_sheet_url(char *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif // HTTP_CLIENT_H