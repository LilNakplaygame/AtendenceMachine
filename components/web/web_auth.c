#include "web_auth.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include <string.h>
#include <stdlib.h>
#include "mbedtls/base64.h"

static const char *TAG = "WEB_AUTH";

#define NVS_NAMESPACE "web_auth"
#define NVS_KEY_PASS "password"
#define HTTP_HEADER_BUF_SIZE 128
#define BASE64_DECODE_BUF_SIZE 64

static char s_password[WEB_AUTH_MAX_PASS_LEN + 1] = WEB_AUTH_DEFAULT_PASS;

static void send_unauthorized(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"AttendanceDevice\"");
    httpd_resp_sendstr(req, "Unauthorized Access");
}

static esp_err_t nvs_operation(bool write, const char *value)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Error opening NVS handle: %s", esp_err_to_name(err));
        return err;
    }

    if (write)
    {
        err = nvs_set_str(nvs, NVS_KEY_PASS, value);
        if (err == ESP_OK)
            err = nvs_commit(nvs);
    }
    else
    {
        size_t len = sizeof(s_password);
        err = nvs_get_str(nvs, NVS_KEY_PASS, s_password, &len);
    }

    nvs_close(nvs);
    return err;
}

esp_err_t web_auth_init(void)
{
    memset(s_password, 0, sizeof(s_password));
    strncpy(s_password, WEB_AUTH_DEFAULT_PASS, WEB_AUTH_MAX_PASS_LEN);

    esp_err_t err = nvs_operation(false, NULL);

    if (err == ESP_ERR_NVS_NOT_FOUND)
    {
        ESP_LOGW(TAG, "Password not found in NVS, creating default.");
        return web_auth_change_password(WEB_AUTH_DEFAULT_PASS, WEB_AUTH_DEFAULT_PASS);
    }
    else if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Password loaded from NVS.");
    }
    else
    {
        ESP_LOGE(TAG, "Failed to load password: %s", esp_err_to_name(err));
    }
    return err;
}

bool web_auth_check(httpd_req_t *req)
{
    char auth_hdr[HTTP_HEADER_BUF_SIZE] = {0};

    if (httpd_req_get_hdr_value_str(req, "Authorization", auth_hdr, sizeof(auth_hdr)) != ESP_OK)
    {
        ESP_LOGD(TAG, "Missing Authorization header");
        send_unauthorized(req);
        return false;
    }

    if (strncmp(auth_hdr, "Basic ", 6) != 0)
    {
        ESP_LOGW(TAG, "Not Basic Auth");
        send_unauthorized(req);
        return false;
    }

    unsigned char decoded[BASE64_DECODE_BUF_SIZE] = {0};
    size_t out_len = 0;
    int ret = mbedtls_base64_decode(decoded, sizeof(decoded) - 1, &out_len,
                                    (const unsigned char *)(auth_hdr + 6), strlen(auth_hdr + 6));

    if (ret != 0 || out_len == 0)
    {
        ESP_LOGW(TAG, "Base64 decode failed");
        send_unauthorized(req);
        return false;
    }
    decoded[out_len] = '\0';

    char *colon = strchr((char *)decoded, ':');
    if (!colon)
    {
        ESP_LOGW(TAG, "Invalid format (no colon)");
        send_unauthorized(req);
        return false;
    }

    *colon = '\0';
    const char *user = (const char *)decoded;
    const char *pass = colon + 1;

    if (strcmp(user, WEB_AUTH_USERNAME) == 0 && strcmp(pass, s_password) == 0)
    {
        return true;
    }

    ESP_LOGW(TAG, "Auth failed. User: %s", user);
    send_unauthorized(req);
    return false;
}

esp_err_t web_auth_change_password(const char *old_pass, const char *new_pass)
{
    if (!old_pass || !new_pass)
        return ESP_ERR_INVALID_ARG;

    if (strcmp(old_pass, s_password) != 0)
    {
        ESP_LOGW(TAG, "Change pass failed: Wrong old password");
        return ESP_ERR_INVALID_ARG;
    }

    size_t len = strlen(new_pass);
    if (len == 0 || len > WEB_AUTH_MAX_PASS_LEN)
    {
        ESP_LOGW(TAG, "Change pass failed: Invalid length (%d)", len);
        return ESP_ERR_INVALID_SIZE;
    }

    memset(s_password, 0, sizeof(s_password));
    strncpy(s_password, new_pass, WEB_AUTH_MAX_PASS_LEN);

    esp_err_t err = nvs_operation(true, s_password);
    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Password changed successfully.");
    }
    else
    {
        ESP_LOGE(TAG, "Failed to save password to NVS");
    }

    return err;
}

const char *web_auth_get_password(void)
{
    return s_password;
}