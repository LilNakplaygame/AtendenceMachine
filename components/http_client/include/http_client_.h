#ifndef HTTP_CLIENT__H
#define HTTP_CLIENT__H

#include "esp_err.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

    typedef enum
    {
        GAS_MODE_MANUAL = 0,
        GAS_MODE_AUTO = 1
    } gas_mode_t;

    typedef struct
    {
        gas_mode_t mode;
        char url[256];
        char email[64];
        bool is_configured;
    } google_config_t;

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
    esp_err_t _http_client_get(const char *url, char *response_buf, size_t response_len);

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

    void http_client_get_url(char *buf, size_t len);

    void http_client_get_google_config(google_config_t *config);

    esp_err_t http_client_set_manual(const char *url);

    esp_err_t http_client_set_auto(const char *email);

    void http_client_get_google_config(google_config_t *config);

    esp_err_t http_client_generate_url_from_email(const char *email, char *out_url, size_t out_len);

#ifdef __cplusplus
}
#endif

#endif // HTTP_CLIENT_H