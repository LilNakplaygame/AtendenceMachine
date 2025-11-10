#include "web_auth.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>

#include "mbedtls/base64.h"
static const char *TAG = "WEB_AUTH";

#define WEB_AUTH_NVS_NAMESPACE "web_auth"
#define WEB_AUTH_NVS_KEY_PASS "password"

// Lưu mật khẩu hiện tại trong RAM
static char s_password[WEB_AUTH_MAX_PASS_LEN] = WEB_AUTH_DEFAULT_PASS;

/* ------------ NVS helper ------------ */

static esp_err_t load_password_from_nvs(void)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(WEB_AUTH_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return err;
    }

    size_t len = sizeof(s_password);
    err = nvs_get_str(nvs, WEB_AUTH_NVS_KEY_PASS, s_password, &len);
    if (err == ESP_ERR_NVS_NOT_FOUND)
    {
        // chưa có -> set default
        ESP_LOGW(TAG, "No password in NVS, set default: %s", WEB_AUTH_DEFAULT_PASS);
        strncpy(s_password, WEB_AUTH_DEFAULT_PASS, sizeof(s_password) - 1);
        s_password[sizeof(s_password) - 1] = '\0';

        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(nvs, WEB_AUTH_NVS_KEY_PASS, s_password));
        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_commit(nvs));
        err = ESP_OK;
    }
    else if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "nvs_get_str failed: %s", esp_err_to_name(err));
    }
    else
    {
        ESP_LOGI(TAG, "Loaded password from NVS (len=%u)", (unsigned)len);
    }

    nvs_close(nvs);
    return err;
}

static esp_err_t save_password_to_nvs(const char *new_pass)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(WEB_AUTH_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_str(nvs, WEB_AUTH_NVS_KEY_PASS, new_pass);
    if (err == ESP_OK)
    {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "save_password_to_nvs failed: %s", esp_err_to_name(err));
    }
    return err;
}

/* ------------ Public API ------------ */

esp_err_t web_auth_init(void)
{
    // Giả sử NVS đã init trong wifi_init() / app_main()
    return load_password_from_nvs();
}

/**
 * Gửi 401 + header WWW-Authenticate cho client
 */
static void send_unauthorized(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "WWW-Authenticate",
                       "Basic realm=\"AttendanceDevice\", charset=\"UTF-8\"");
    httpd_resp_sendstr(req, "Unauthorized");
}

/**
 * Parse header "Authorization: Basic xxxx", decode base64, so sánh user/pass.
 */
bool web_auth_check(httpd_req_t *req)
{
    // Đọc header Authorization
    size_t len = httpd_req_get_hdr_value_len(req, "Authorization");
    if (len == 0 || len >= 128)
    {
        ESP_LOGW(TAG, "No Authorization header");
        send_unauthorized(req);
        return false;
    }

    char auth_hdr[128];
    if (httpd_req_get_hdr_value_str(req, "Authorization", auth_hdr, sizeof(auth_hdr)) != ESP_OK)
    {
        ESP_LOGW(TAG, "Failed to get Authorization header");
        send_unauthorized(req);
        return false;
    }

    if (strncmp(auth_hdr, "Basic ", 6) != 0)
    {
        ESP_LOGW(TAG, "Authorization not Basic");
        send_unauthorized(req);
        return false;
    }

    const char *b64 = auth_hdr + 6;
    size_t b64_len = strlen(b64);

    // decode "username:password"
    unsigned char decoded[64];
    size_t out_len = 0;
    if (mbedtls_base64_decode(decoded, sizeof(decoded), &out_len,
                              (const unsigned char *)b64, b64_len) != 0)
    {
        ESP_LOGW(TAG, "Base64 decode failed");
        send_unauthorized(req);
        return false;
    }

    if (out_len == 0 || out_len >= sizeof(decoded))
    {
        send_unauthorized(req);
        return false;
    }
    decoded[out_len] = '\0';

    char *colon = (char *)memchr(decoded, ':', out_len);
    if (!colon)
    {
        ESP_LOGW(TAG, "Invalid Basic format (no colon)");
        send_unauthorized(req);
        return false;
    }

    *colon = '\0';
    const char *user = (const char *)decoded;
    const char *pass = colon + 1;

    if (strcmp(user, WEB_AUTH_USERNAME) != 0)
    {
        ESP_LOGW(TAG, "Wrong username: %s", user);
        send_unauthorized(req);
        return false;
    }
    if (strcmp(pass, s_password) != 0)
    {
        ESP_LOGW(TAG, "Wrong password");
        send_unauthorized(req);
        return false;
    }

    // OK
    return true;
}

esp_err_t web_auth_change_password(const char *old_pass, const char *new_pass)
{
    if (!old_pass || !new_pass)
    {
        return ESP_ERR_INVALID_ARG;
    }

    // check old
    if (strcmp(old_pass, s_password) != 0)
    {
        return ESP_ERR_INVALID_ARG; // sai mật khẩu cũ
    }

    size_t len = strlen(new_pass);
    if (len == 0 || len >= WEB_AUTH_MAX_PASS_LEN)
    {
        return ESP_ERR_INVALID_SIZE; // quá dài hoặc rỗng
    }

    // cập nhật RAM
    strncpy(s_password, new_pass, sizeof(s_password) - 1);
    s_password[sizeof(s_password) - 1] = '\0';

    // lưu NVS
    return save_password_to_nvs(s_password);
}
