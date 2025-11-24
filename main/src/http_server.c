#include "http_server.h"
#include "app_logic.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "esp_log.h"
#include "esp_http_server.h"
#include "mywifi.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "web_auth.h"
#include "sync_service.h"
#include "web_portal.h"
#include "nvs.h"
#include "http_client.h"
#include "mdns_helper.h"
#include "lwip/sockets.h"
#include "esp_timer.h"

#define IP_LOCK_TIMEOUT 300

static const char *TAG = "HTTP_SERVER";

static httpd_handle_t s_server = NULL;

static esp_err_t enroll_post_handler(httpd_req_t *req);
static esp_err_t members_list_handler(httpd_req_t *req);
static esp_err_t members_delete_handler(httpd_req_t *req);
static esp_err_t members_update_handler(httpd_req_t *req);
static esp_err_t sync_handler(httpd_req_t *req);
static esp_err_t config_gas_url_handler(httpd_req_t *req);
static esp_err_t settings_handler(httpd_req_t *req);
static esp_err_t settings_change_password_handler(httpd_req_t *req);
static esp_err_t deep_sleep_handler(httpd_req_t *req);

extern const uint8_t wifi_manager_html_start[] asm("_binary_wifi_manager_html_start");
extern const uint8_t wifi_manager_html_end[] asm("_binary_wifi_manager_html_end");
extern const uint8_t members_html_start[] asm("_binary_members_html_start");
extern const uint8_t members_html_end[] asm("_binary_members_html_end");
extern const uint8_t style_css_start[] asm("_binary_style_css_start");
extern const uint8_t style_css_end[] asm("_binary_style_css_end");
extern const uint8_t favicon_icon_start[] asm("_binary_favicon_ico_start");
extern const uint8_t favicon_icon_end[] asm("_binary_favicon_ico_end");
extern const uint8_t settings_html_start[] asm("_binary_settings_html_start");
extern const uint8_t settings_html_end[] asm("_binary_settings_html_end");

static uint32_t s_active_ip = 0;
static int64_t s_active_ts = 0;

static bool http_check_operator(httpd_req_t *req)
{
    int sock = httpd_req_to_sockfd(req);

    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    if (getpeername(sock, (struct sockaddr *)&addr, &addr_len) < 0)
    {
        ESP_LOGW(TAG, "getpeername failed");
        return false;
    }

    uint32_t ip4 = addr.sin_addr.s_addr; // IPv4, network order

    int64_t now_us = esp_timer_get_time();
    int64_t now_s = now_us / 1000000;

    if (s_active_ip != 0 && (now_s - s_active_ts) > IP_LOCK_TIMEOUT)
    {
        ESP_LOGW(TAG, "Operator lock timeout, clear");
        s_active_ip = 0;
    }

    if (s_active_ip == 0)
    {
        s_active_ip = ip4;
        s_active_ts = now_s;
        ESP_LOGI(TAG, "Lock operator to IP=0x%08x", (unsigned)ip4);
        return true;
    }

    if (ip4 == s_active_ip)
    {
        // đúng IP đã lock → cho xài + update time
        s_active_ts = now_s;
        return true;
    }

    // IP khác → không cho
    return false;
}

static bool http_guard_operator(httpd_req_t *req)
{
    if (!http_check_operator(req))
    {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_set_type(req, "application/json; charset=utf-8");
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"another_operator\"}");
        return false;
    }
    return true;
}

static void set_no_cache(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    httpd_resp_set_hdr(req, "Expires", "0");
}

static int hex2int(char c)
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f')
    {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    return -1;
}

static void url_decode(char *s)
{
    char *src = s, *dst = s;
    while (*src)
    {
        if (*src == '+')
        {
            *dst++ = ' ';
            src++;
        }
        else if (*src == '%' && isxdigit((unsigned char)src[1]) && isxdigit((unsigned char)src[2]))
        {
            int hi = hex2int(src[1]);
            int lo = hex2int(src[2]);
            if (hi >= 0 && lo >= 0)
            {
                *dst++ = (char)((hi << 4) | lo);
                src += 3;
            }
            else
            {
                *dst++ = *src++;
            }
        }
        else
        {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

static bool form_get_value(const char *body, const char *key, char *out, size_t out_len)
{
    size_t keylen = strlen(key);
    const char *p = body;
    while (p && *p)
    {
        char *amp = strchr(p, '&');
        size_t seg_len = amp ? (size_t)(amp - p) : strlen(p);
        if (seg_len >= keylen + 1 && strncmp(p, key, keylen) == 0 && p[keylen] == '=')
        {
            size_t vlen = seg_len - keylen - 1;
            if (vlen >= out_len)
            {
                vlen = out_len - 1;
            }
            memcpy(out, p + keylen + 1, vlen);
            out[vlen] = 0;
            url_decode(out);
            return true;
        }
        p = amp ? amp + 1 : NULL;
    }
    return false;
}

static esp_err_t root_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK; // chưa login → không kick
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)wifi_manager_html_start, wifi_manager_html_end - wifi_manager_html_start);
}

static esp_err_t css_handler(httpd_req_t *req)
{
    web_portal_kick();
    httpd_resp_set_type(req, "text/css; charset=utf-8");
    return httpd_resp_send(req, (const char *)style_css_start, style_css_end - style_css_start);
}

static esp_err_t favicon_handler(httpd_req_t *req)
{
    web_portal_kick();
    httpd_resp_set_type(req, "image/x-icon");
    return httpd_resp_send(req, (const char *)favicon_icon_start, favicon_icon_end - favicon_icon_start);
}

static esp_err_t members_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK; // chưa login → không kick
    }
    set_no_cache(req);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)members_html_start, members_html_end - members_html_start);
}

static esp_err_t get_ssid_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK; // chưa login → không kick
    }
    set_no_cache(req);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    char ssid[64];
    Get_SSID(ssid, sizeof(ssid));
    if (!ssid[0])
    {
        strcpy(ssid, "None");
    }
    return httpd_resp_sendstr(req, ssid);
}

static esp_err_t scan_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK; // chưa login → không kick
    }
    set_no_cache(req);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    char *buf = (char *)malloc(4096);
    if (!buf)
    {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no mem"), ESP_ERR_NO_MEM;
    }
    esp_err_t err = Scan_Wifi(buf, 4096);
    if (err != ESP_OK)
    {
        free(buf);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "scan failed");
    }
    esp_err_t r = httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    free(buf);
    return r;
}

static esp_err_t cfgwifi_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK; // chưa login → không kick
    }
    if (!http_guard_operator(req))
    {
        return ESP_OK;
    }
    set_no_cache(req);
    const int total = req->content_len;
    if (total <= 0 || total > 1024)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    }
    char *body = (char *)malloc(total + 1);
    if (!body)
    {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no mem"), ESP_ERR_NO_MEM;
    }
    int rec = 0;
    while (rec < total)
    {
        int r = httpd_req_recv(req, body + rec, total - rec);
        if (r <= 0)
        {
            free(body);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "recv error");
            return ESP_FAIL;
        }
        rec += r;
    }
    body[rec] = 0;
    char ssid[64] = {0}, pass[64] = {0};
    bool ok1 = form_get_value(body, "ssid", ssid, sizeof(ssid));
    form_get_value(body, "pass", pass, sizeof(pass)); // Password is optional
    free(body);
    if (!ok1)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing ssid");
    }
    esp_err_t err = Connect_New_Wifi(ssid, pass);
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    if (err == ESP_OK)
    {
        return httpd_resp_sendstr(req, "OK. Redirecting");
    }
    else
    {
        return httpd_resp_sendstr(req, "Connect failed. Redirecting");
    }
}

esp_err_t start_webserver(void)
{
    if (s_server != NULL)
    {
        ESP_LOGW(TAG, "Server already running");
        return ESP_OK;
    }

    ESP_ERROR_CHECK_WITHOUT_ABORT(web_auth_init());

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();

    config.max_uri_handlers = 20;
    config.stack_size = 10240;
    config.recv_wait_timeout = 10;
    config.send_wait_timeout = 10;
    config.lru_purge_enable = true;

    ESP_LOGI(TAG, "Starting HTTP server with %d max URI handlers", config.max_uri_handlers);

    if (httpd_start(&s_server, &config) != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to start HTTP server");
        s_server = NULL;
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "HTTP server started successfully");

    httpd_uri_t uri_root = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = root_handler};
    httpd_uri_t uri_css = {
        .uri = "/style.css",
        .method = HTTP_GET,
        .handler = css_handler};
    httpd_uri_t uri_ico = {
        .uri = "/favicon.ico",
        .method = HTTP_GET,
        .handler = favicon_handler};
    httpd_uri_t uri_members = {
        .uri = "/members",
        .method = HTTP_GET,
        .handler = members_handler};
    httpd_uri_t uri_getSsid = {
        .uri = "/getSsid",
        .method = HTTP_GET,
        .handler = get_ssid_handler};
    httpd_uri_t uri_scan = {
        .uri = "/scan",
        .method = HTTP_GET,
        .handler = scan_handler};
    httpd_uri_t uri_cfg = {
        .uri = "/cfgwifi",
        .method = HTTP_POST,
        .handler = cfgwifi_handler};
    httpd_uri_t uri_enroll = {
        .uri = "/members/enroll",
        .method = HTTP_POST,
        .handler = enroll_post_handler};
    httpd_uri_t uri_members_list = {
        .uri = "/members/list",
        .method = HTTP_GET,
        .handler = members_list_handler};
    httpd_uri_t uri_members_delete = {
        .uri = "/members/delete",
        .method = HTTP_POST,
        .handler = members_delete_handler};
    httpd_uri_t uri_members_update = {
        .uri = "/members/update",
        .method = HTTP_POST,
        .handler = members_update_handler};
    httpd_uri_t uri_sync = {
        .uri = "/members/sync",
        .method = HTTP_POST,
        .handler = sync_handler};
    httpd_uri_t uri_config_gas_url = {
        .uri = "/members/url",
        .method = HTTP_POST,
        .handler = config_gas_url_handler};
    httpd_uri_t uri_settings = {
        .uri = "/settings",
        .method = HTTP_GET,
        .handler = settings_handler};
    httpd_uri_t uri_change_pass = {
        .uri = "/settings/change_password",
        .method = HTTP_POST,
        .handler = settings_change_password_handler};
    httpd_uri_t uri_deep_sleep_handler = {
        .uri = "/settings/deep_sleep",
        .method = HTTP_POST,
        .handler = deep_sleep_handler};
    httpd_register_uri_handler(s_server, &uri_root);
    httpd_register_uri_handler(s_server, &uri_css);
    httpd_register_uri_handler(s_server, &uri_ico);
    httpd_register_uri_handler(s_server, &uri_members);
    httpd_register_uri_handler(s_server, &uri_getSsid);
    httpd_register_uri_handler(s_server, &uri_scan);
    httpd_register_uri_handler(s_server, &uri_cfg);
    httpd_register_uri_handler(s_server, &uri_enroll);
    httpd_register_uri_handler(s_server, &uri_members_list);
    httpd_register_uri_handler(s_server, &uri_members_delete);
    httpd_register_uri_handler(s_server, &uri_members_update);
    httpd_register_uri_handler(s_server, &uri_sync);
    httpd_register_uri_handler(s_server, &uri_config_gas_url);
    httpd_register_uri_handler(s_server, &uri_settings);
    httpd_register_uri_handler(s_server, &uri_change_pass);
    httpd_register_uri_handler(s_server, &uri_deep_sleep_handler);

    ESP_LOGI(TAG, "All URI handlers registered successfully");

    esp_err_t err = mdns_helper_init();
    if (err != ESP_OK)
    {
        ESP_LOGW(TAG, "mDNS init failed: %s", esp_err_to_name(err));
    }
    else
    {
        err = mdns_helper_start_http(config.server_port);
        if (err != ESP_OK)
        {
            ESP_LOGW(TAG, "Failed to start mDNS HTTP service: %s", esp_err_to_name(err));
        }
        else
        {
            ESP_LOGI(TAG, "mDNS HTTP service started on port %u", config.server_port);
        }
    }
    return ESP_OK;
}

void stop_webserver(void)
{
    if (s_server)
    {
        httpd_stop(s_server);
        s_server = NULL;
    }
}

static inline bool content_type_is_json(const char *ctype)
{
    if (!ctype || !*ctype)
        return false;
    // Chuẩn MIME không phân biệt hoa/thường; chỉ cần bắt đầu bằng application/json
    // và cho phép tham số ; charset=utf-8...
    // Ví dụ: "application/json", "Application/JSON; charset=utf-8"
    const char *p = ctype;
    // so khớp case-insensitive phần đầu "application/json"
    const char *needle = "application/json";
    for (int i = 0; needle[i]; ++i)
    {
        char a = p[i];
        if (!a)
            return false;
        if (a >= 'A' && a <= 'Z')
            a = (char)(a - 'A' + 'a');
        if (needle[i] != a)
            return false;
    }
    return true;
}

esp_err_t enroll_post_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK;
    }
    if (!http_guard_operator(req))
    {
        return ESP_OK;
    }
    // (khuyến nghị) không cache
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    httpd_resp_set_hdr(req, "Expires", "0");

    char ctype[64] = {0};
    size_t len = httpd_req_get_hdr_value_len(req, "Content-Type");
    if (len > 0 && len < sizeof(ctype))
    {
        httpd_req_get_hdr_value_str(req, "Content-Type", ctype, sizeof(ctype));
        if (!content_type_is_json(ctype))
        {
            httpd_resp_set_type(req, "application/json; charset=utf-8");
            httpd_resp_sendstr(req, "{\"status\":\"fail\"}");
            return ESP_FAIL;
        }
    }
    else
    {
        // Không có header → coi như fail (tuỳ bạn có thể cho qua)
        httpd_resp_set_type(req, "application/json; charset=utf-8");
        httpd_resp_sendstr(req, "{\"status\":\"fail\"}");
        return ESP_FAIL;
    }

    int total = req->content_len;
    if (total <= 0 || total > 4096)
    {
        httpd_resp_set_type(req, "application/json; charset=utf-8");
        httpd_resp_sendstr(req, "{\"status\":\"fail\"}");
        return ESP_FAIL;
    }
    char *body = (char *)malloc(total + 1);
    if (!body)
    {
        httpd_resp_set_type(req, "application/json; charset=utf-8");
        httpd_resp_sendstr(req, "{\"status\":\"fail\"}");
        return ESP_ERR_NO_MEM;
    }
    int rec = 0;
    while (rec < total)
    {
        int r = httpd_req_recv(req, body + rec, total - rec);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0)
        {
            free(body);
            httpd_resp_set_type(req, "application/json; charset=utf-8");
            httpd_resp_sendstr(req, "{\"status\":\"fail\"}");
            return ESP_FAIL;
        }
        rec += r;
    }
    body[rec] = '\0';

    // Parse JSON đầu vào
    enroll_request_t request = {0};
    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root)
    {
        httpd_resp_set_type(req, "application/json; charset=utf-8");
        httpd_resp_sendstr(req, "{\"status\":\"fail\"}");
        return ESP_FAIL;
    }
    cJSON *name_item = cJSON_GetObjectItem(root, "name");
    cJSON *sid_item = cJSON_GetObjectItem(root, "student_id");
    cJSON *class_item = cJSON_GetObjectItem(root, "class");
    if (cJSON_IsString(name_item))
        strncpy(request.name, name_item->valuestring, sizeof(request.name) - 1);
    if (cJSON_IsString(sid_item))
        strncpy(request.student_id, sid_item->valuestring, sizeof(request.student_id) - 1);
    if (cJSON_IsString(class_item))
        strncpy(request.class_name, class_item->valuestring, sizeof(request.class_name) - 1);
    cJSON_Delete(root);

    // Gọi logic enroll
    enroll_result_t result = {0};
    esp_err_t err = app_enroll_member(&request, &result);

    // Trả về TỐI GIẢN: chỉ success/fail
    const bool ok = (err == ESP_OK && result.status == ENROLL_STATUS_SUCCESS);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    if (ok)
    {
        // 200 OK + {"status":"success"}
        httpd_resp_sendstr(req, "{\"status\":\"success\"}");
        return ESP_OK;
    }
    else
    {
        // (tuỳ chọn) có thể trả 200 luôn cho đơn giản UI
        // httpd_resp_set_status(req, "200 OK");
        httpd_resp_sendstr(req, "{\"status\":\"fail\"}");
        return ESP_OK;
    }
}

esp_err_t members_list_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK; // chưa login → không kick
    }

    ESP_LOGI(TAG, "members_list_handler called");

    set_no_cache(req);
    httpd_resp_set_type(req, "application/json; charset=utf-8");

    // Buffer tạm để nhận JSON từ app_logic
    const size_t BUF_SIZE = 4096;
    char *buf = malloc(BUF_SIZE);
    if (!buf)
    {
        ESP_LOGE(TAG, "No memory for members list");
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no mem");
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = app_members_list_json(buf, BUF_SIZE);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "app_members_list_json failed: %s", esp_err_to_name(err));
        free(buf);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "list failed");
        return err;
    }

    // Đảm bảo null-terminate
    buf[BUF_SIZE - 1] = '\0';

    ESP_LOGI(TAG, "Sending members list JSON (len=%d)", (int)strlen(buf));
    httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    free(buf);
    return ESP_OK;
}

esp_err_t members_delete_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK; // chưa login → không kick
    }
    if (!http_guard_operator(req))
    {
        return ESP_OK;
    }
    ESP_LOGI(TAG, "members_delete_handler called");

    set_no_cache(req);
    httpd_resp_set_type(req, "application/json; charset=utf-8");

    // 1) Đọc body JSON
    int total = req->content_len;
    if (total <= 0 || total > 1024)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"bad body\"}");
        return ESP_FAIL;
    }

    char *body = malloc(total + 1);
    if (!body)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"no mem\"}");
        return ESP_ERR_NO_MEM;
    }

    int rec = 0;
    while (rec < total)
    {
        int r = httpd_req_recv(req, body + rec, total - rec);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0)
        {
            free(body);
            httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"recv error\"}");
            return ESP_FAIL;
        }
        rec += r;
    }
    body[rec] = '\0';

    ESP_LOGI(TAG, "DELETE body: %s", body);

    // 2) Parse JSON
    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"invalid json\"}");
        return ESP_FAIL;
    }

    cJSON *mssv_item = cJSON_GetObjectItem(root, "mssv");
    cJSON *fid_item = cJSON_GetObjectItem(root, "finger_id");

    char mssv[32] = {0};
    int finger_id = -1;

    if (cJSON_IsString(mssv_item))
        strncpy(mssv, mssv_item->valuestring, sizeof(mssv) - 1);

    if (cJSON_IsNumber(fid_item))
        finger_id = fid_item->valueint;
    else if (cJSON_IsString(fid_item))
        finger_id = atoi(fid_item->valuestring);

    cJSON_Delete(root);

    if (mssv[0] == '\0' && finger_id < 0)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"missing mssv/finger_id\"}");
        return ESP_FAIL;
    }

    // 3) Gọi logic xóa
    esp_err_t err = app_delete_member(mssv, finger_id);
    if (err == ESP_OK)
    {
        httpd_resp_sendstr(req, "{\"status\":\"success\"}");
        return ESP_OK;
    }
    else
    {
        ESP_LOGE(TAG, "app_delete_member failed: %s", esp_err_to_name(err));
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"delete failed\"}");
        return ESP_FAIL;
    }
}

static esp_err_t members_update_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK;
    }
    if (!http_guard_operator(req))
    {
        return ESP_OK;
    }
    ESP_LOGI(TAG, "members_update_handler called");

    set_no_cache(req);
    httpd_resp_set_type(req, "application/json; charset=utf-8");

    int total = req->content_len;
    if (total <= 0 || total > 1024)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"bad body\"}");
        return ESP_FAIL;
    }

    char *body = malloc(total + 1);
    if (!body)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"no mem\"}");
        return ESP_ERR_NO_MEM;
    }

    int rec = 0;
    while (rec < total)
    {
        int r = httpd_req_recv(req, body + rec, total - rec);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0)
        {
            free(body);
            httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"recv error\"}");
            return ESP_FAIL;
        }
        rec += r;
    }
    body[rec] = '\0';

    ESP_LOGI(TAG, "UPDATE body: %s", body);

    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"invalid json\"}");
        return ESP_FAIL;
    }

    cJSON *mssv_item = cJSON_GetObjectItem(root, "mssv");
    cJSON *name_item = cJSON_GetObjectItem(root, "name");
    cJSON *class_item = cJSON_GetObjectItem(root, "class");

    member_update_request_t req_info = {0};

    if (cJSON_IsString(mssv_item))
        strncpy(req_info.mssv, mssv_item->valuestring,
                sizeof(req_info.mssv) - 1);
    if (cJSON_IsString(name_item))
        strncpy(req_info.name, name_item->valuestring,
                sizeof(req_info.name) - 1);
    if (cJSON_IsString(class_item))
        strncpy(req_info.class_name, class_item->valuestring,
                sizeof(req_info.class_name) - 1);

    cJSON_Delete(root);

    if (req_info.mssv[0] == '\0' ||
        req_info.name[0] == '\0' ||
        req_info.class_name[0] == '\0')
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"missing fields\"}");
        return ESP_FAIL;
    }

    esp_err_t err = app_update_member(&req_info);
    if (err == ESP_OK)
    {
        httpd_resp_sendstr(req, "{\"status\":\"success\"}");
        return ESP_OK;
    }
    else
    {
        ESP_LOGE(TAG, "app_update_member failed: %s", esp_err_to_name(err));
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"update failed\"}");
        return ESP_FAIL;
    }
}

static esp_err_t settings_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK; // chưa login → không kick portal
    }
    if (!http_guard_operator(req))
    {
        return ESP_OK;
    }
    set_no_cache(req);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req,
                           (const char *)settings_html_start,
                           settings_html_end - settings_html_start);
}

static esp_err_t settings_change_password_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK;
    }
    if (!http_guard_operator(req))
    {
        return ESP_OK;
    }
    set_no_cache(req);
    httpd_resp_set_type(req, "application/json; charset=utf-8");

    int total = req->content_len;
    if (total <= 0 || total > 512)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"bad body\"}");
        return ESP_FAIL;
    }

    char *body = malloc(total + 1);
    if (!body)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"no mem\"}");
        return ESP_ERR_NO_MEM;
    }

    int rec = 0;
    while (rec < total)
    {
        int r = httpd_req_recv(req, body + rec, total - rec);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
        {
            continue;
        }
        if (r <= 0)
        {
            free(body);
            httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"recv error\"}");
            return ESP_FAIL;
        }
        rec += r;
    }
    body[rec] = '\0';

    ESP_LOGI(TAG, "change_password body: %s", body);

    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"invalid json\"}");
        return ESP_FAIL;
    }

    cJSON *old_item = cJSON_GetObjectItem(root, "old");
    cJSON *new_item = cJSON_GetObjectItem(root, "new");

    const char *old_pass = cJSON_IsString(old_item) ? old_item->valuestring : NULL;
    const char *new_pass = cJSON_IsString(new_item) ? new_item->valuestring : NULL;

    if (!old_pass || !new_pass)
    {
        cJSON_Delete(root);
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"missing fields\"}");
        return ESP_FAIL;
    }

    esp_err_t err = web_auth_change_password(old_pass, new_pass);
    cJSON_Delete(root);

    if (err == ESP_OK)
    {
        // Sau khi đổi pass, các request tiếp theo với pass cũ sẽ bị 401 → browser hỏi lại pass mới
        httpd_resp_sendstr(req, "{\"status\":\"success\"}");
        return ESP_OK;
    }
    else if (err == ESP_ERR_INVALID_ARG)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"wrong_old_pass_or_invalid\"}");
        return ESP_FAIL;
    }
    else if (err == ESP_ERR_INVALID_SIZE)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"new_pass_too_long_or_empty\"}");
        return ESP_FAIL;
    }
    else
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"nvs_error\"}");
        return ESP_FAIL;
    }
}

static esp_err_t sync_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK; // chưa login
    }

    set_no_cache(req);
    httpd_resp_set_type(req, "application/json; charset=utf-8");

    // Nếu front-end có gửi body (dù là "{}") thì đọc bỏ để không ảnh hưởng request sau
    int total = req->content_len;
    while (total > 0)
    {
        char tmp[64];
        int r = httpd_req_recv(req, tmp, sizeof(tmp));
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0)
            break;
        total -= r;
    }

    esp_err_t err = sync_service();
    if (err == ESP_OK)
    {
        httpd_resp_sendstr(req, "{\"status\":\"success\"}");
        return ESP_OK;
    }
    else if (err == ESP_ERR_INVALID_STATE)
    {
        // đang sync rồi, tránh double-click
        httpd_resp_sendstr(req, "{\"status\":\"busy\"}");
        return ESP_OK;
    }
    else
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\"}");
        return ESP_FAIL;
    }
}

static esp_err_t config_gas_url_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        return ESP_OK;
    }
    if (!http_guard_operator(req))
    {
        return ESP_OK;
    }
    set_no_cache(req);
    httpd_resp_set_type(req, "application/json; charset=utf-8");

    int total = req->content_len;
    if (total <= 0 || total > 512)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"bad body\"}");
        return ESP_FAIL;
    }

    char *body = malloc(total + 1);
    if (!body)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"no mem\"}");
        return ESP_ERR_NO_MEM;
    }

    int rec = 0;
    while (rec < total)
    {
        int r = httpd_req_recv(req, body + rec, total - rec);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0)
        {
            free(body);
            httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"recv error\"}");
            return ESP_FAIL;
        }
        rec += r;
    }
    body[rec] = '\0';

    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root)
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"invalid json\"}");
        return ESP_FAIL;
    }

    cJSON *url_item = cJSON_GetObjectItem(root, "gas_url");
    const char *url = cJSON_IsString(url_item) ? url_item->valuestring : NULL;
    if (!url || !url[0])
    {
        cJSON_Delete(root);
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"missing gas_url\"}");
        return ESP_FAIL;
    }

    esp_err_t err = http_client_update_url(url);
    cJSON_Delete(root);

    if (err == ESP_OK)
    {
        httpd_resp_sendstr(req, "{\"status\":\"success\"}");
        return ESP_OK;
    }
    else
    {
        httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"update_failed\"}");
        return ESP_FAIL;
    }
}

static esp_err_t deep_sleep_handler(httpd_req_t *req)
{
    web_portal_kick();
    if (!web_auth_check(req))
    {
        // chưa login -> không làm gì
        return ESP_OK;
    }

    set_no_cache(req);
    httpd_resp_set_type(req, "application/json; charset=utf-8");

    // Đọc & bỏ body (nếu có) cho sạch socket giống sync_handler
    int total = req->content_len;
    while (total > 0)
    {
        char tmp[64];
        int r = httpd_req_recv(req, tmp, sizeof(tmp));
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0)
            break;
        total -= r;
    }

    // Trả response trước cho browser
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");

    // GỢI Ý: nên cho deep sleep chạy sau 1 task khác / delay 1 chút
    // để response kịp gửi xong rồi mới tắt Wi-Fi.

    vTaskDelay(pdMS_TO_TICKS(500));
    deep_sleep_service();

    return ESP_OK;
}
