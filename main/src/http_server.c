#include "http_server.h"
#include "app_logic.h"
#include "as608.h"
#include "http_client.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "esp_log.h"
#include "esp_http_server.h"
#include "mywifi.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static const char *TAG = "HTTP_SERVER";

static httpd_handle_t s_server = NULL;

// Forward declarations
static esp_err_t enroll_post_handler(httpd_req_t *req);
static esp_err_t members_list_handler(httpd_req_t *req);
static esp_err_t members_delete_handler(httpd_req_t *req);
static esp_err_t members_empty_handler(httpd_req_t *req);

extern const uint8_t wifi_manager_html_start[] asm("_binary_wifi_manager_html_start");
extern const uint8_t wifi_manager_html_end[] asm("_binary_wifi_manager_html_end");
extern const uint8_t members_html_start[] asm("_binary_members_html_start");
extern const uint8_t members_html_end[] asm("_binary_members_html_end");
extern const uint8_t style_css_start[] asm("_binary_style_css_start");
extern const uint8_t style_css_end[] asm("_binary_style_css_end");
extern const uint8_t favicon_icon_start[] asm("_binary_favicon_ico_start");
extern const uint8_t favicon_icon_end[] asm("_binary_favicon_ico_end");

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
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)wifi_manager_html_start, wifi_manager_html_end - wifi_manager_html_start);
}

static esp_err_t css_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/css; charset=utf-8");
    return httpd_resp_send(req, (const char *)style_css_start, style_css_end - style_css_start);
}

static esp_err_t favicon_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "image/x-icon");
    return httpd_resp_send(req, (const char *)favicon_icon_start, favicon_icon_end - favicon_icon_start);
}

static esp_err_t members_handler(httpd_req_t *req)
{
    set_no_cache(req);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)members_html_start, members_html_end - members_html_start);
}

static esp_err_t get_ssid_handler(httpd_req_t *req)
{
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
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.stack_size = 8192;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    ESP_LOGI(TAG, "Starting HTTP server on: %d", cfg.server_port);
    esp_err_t ret = httpd_start(&s_server, &cfg);
    if (ret != ESP_OK)
    {
        return ret;
    }
    httpd_uri_t uri_root =
        {
            .uri = "/",
            .method = HTTP_GET,
            .handler = root_handler};
    httpd_uri_t uri_css =
        {
            .uri = "/style.css",
            .method = HTTP_GET,
            .handler = css_handler};
    httpd_uri_t uri_ico =
        {
            .uri = "/favicon.ico",
            .method = HTTP_GET,
            .handler = favicon_handler};
    httpd_uri_t uri_members =
        {
            .uri = "/members",
            .method = HTTP_GET,
            .handler = members_handler};
    httpd_uri_t uri_getSsid =
        {
            .uri = "/getSsid",
            .method = HTTP_GET,
            .handler = get_ssid_handler};
    httpd_uri_t uri_scan =
        {
            .uri = "/scan",
            .method = HTTP_GET,
            .handler = scan_handler};
    httpd_uri_t uri_cfg =
        {
            .uri = "/cfgwifi",
            .method = HTTP_POST,
            .handler = cfgwifi_handler};
    httpd_uri_t uri_enroll =
        {
            .uri = "/enroll",
            .method = HTTP_POST,
            .handler = enroll_post_handler};
    httpd_uri_t uri_members_list =
        {
            .uri = "/members/list",
            .method = HTTP_GET,
            .handler = members_list_handler};
    httpd_uri_t uri_members_delete =
        {
            .uri = "/members/delete",
            .method = HTTP_POST,
            .handler = members_delete_handler};
    httpd_uri_t uri_members_empty =
        {
            .uri = "/members/empty",
            .method = HTTP_POST,
            .handler = members_empty_handler};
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
    httpd_register_uri_handler(s_server, &uri_members_empty);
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

static inline bool valid_len(const char *s)
{
    size_t n = s ? strlen(s) : 0;
    return (n >= ENROLL_MIN_LEN && n < ENROLL_MAX_LEN);
}

static bool parse_enroll_json(const char *buf, int len, enroll_infor *out)
{
    if (!buf || !out)
        return false;
    bool ok = false;
    cJSON *root = cJSON_ParseWithLength(buf, len);
    if (!root)
        return false;

    cJSON *j_mssv = cJSON_GetObjectItemCaseSensitive(root, "mssv");
    cJSON *j_fullname = cJSON_GetObjectItemCaseSensitive(root, "fullname");
    cJSON *j_class = cJSON_GetObjectItemCaseSensitive(root, "clazz");

    if (cJSON_IsString(j_mssv) && cJSON_IsString(j_fullname) && cJSON_IsString(j_class) &&
        valid_len(j_mssv->valuestring) && valid_len(j_fullname->valuestring) && valid_len(j_class->valuestring))
    {
        memset(out, 0, sizeof(*out));
        snprintf(out->mssv, sizeof(out->mssv), "%s", j_mssv->valuestring);
        snprintf(out->fullname, sizeof(out->fullname), "%s", j_fullname->valuestring);
        snprintf(out->class, sizeof(out->class), "%s", j_class->valuestring);
        ok = true;
    }

    cJSON_Delete(root);
    return ok;
}

// Helper trả lỗi text ngắn gọn
static inline void send_text(httpd_req_t *req, int code, const char *msg)
{
    char status[32];
    snprintf(status, sizeof(status), "%d %s", code,
             (code == 200) ? "OK" : (code == 400) ? "Bad Request"
                                : (code == 413)   ? "Payload Too Large"
                                : (code == 415)   ? "Unsupported Media Type"
                                : (code == 503)   ? "Service Unavailable"
                                                  : "");
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, msg ? msg : "");
}

static esp_err_t enroll_post_handler(httpd_req_t *req)
{
    set_no_cache(req);

    // 1) Content-Type
    char ctype[64] = {0};
    size_t need = httpd_req_get_hdr_value_len(req, "Content-Type");
    if (need == 0 || need >= sizeof(ctype))
    {
        ESP_LOGW(TAG, "Missing/too long Content-Type (len=%u)", (unsigned)need);
        send_text(req, 415, "Expect application/json");
        return ESP_OK;
    }
    httpd_req_get_hdr_value_str(req, "Content-Type", ctype, sizeof(ctype));
    if (!content_type_is_json(ctype))
    {
        ESP_LOGW(TAG, "Unsupported Content-Type: %s", ctype);
        send_text(req, 415, "Expect application/json");
        return ESP_OK;
    }

    // 2) Body length (ESP-IDF httpd không hỗ trợ chunked → content_len phải hợp lệ)
    int total = req->content_len;
    if (total <= 0 || total > ENROLL_MAX_BODY)
    {
        ESP_LOGW(TAG, "Bad body len=%d (max=%d)", total, ENROLL_MAX_BODY);
        send_text(req, (total > ENROLL_MAX_BODY) ? 413 : 400,
                  (total > ENROLL_MAX_BODY) ? "Payload too large" : "Bad body");
        return ESP_OK;
    }

    // 3) Đọc body
    char *buf = (char *)malloc((size_t)total + 1);
    if (!buf)
    {
        send_text(req, 500, "No memory");
        return ESP_OK;
    }

    int cur = 0;
    while (cur < total)
    {
        int r = httpd_req_recv(req, buf + cur, total - cur);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue; // cho phép client gửi tiếp
        if (r <= 0)
        {
            ESP_LOGW(TAG, "recv body fail r=%d after %d/%d", r, cur, total);
            free(buf);
            send_text(req, 400, "Failed to read body");
            return ESP_OK;
        }
        cur += r;
    }
    buf[cur] = '\0';

    // 4) Validate JSON format only (no parsing to struct)
    cJSON *test = cJSON_Parse(buf);
    if (!test)
    {
        ESP_LOGW(TAG, "Invalid JSON format");
        free(buf);
        send_text(req, 400, "Invalid JSON format");
        return ESP_OK;
    }

    // Basic validation - check required fields exist
    cJSON *j_mssv = cJSON_GetObjectItemCaseSensitive(test, "mssv");
    cJSON *j_fullname = cJSON_GetObjectItemCaseSensitive(test, "fullname");
    cJSON *j_class = cJSON_GetObjectItemCaseSensitive(test, "clazz");

    if (!cJSON_IsString(j_mssv) || !cJSON_IsString(j_fullname) || !cJSON_IsString(j_class))
    {
        ESP_LOGW(TAG, "Missing required fields: mssv, fullname, clazz");
        cJSON_Delete(test);
        free(buf);
        send_text(req, 400, "Missing required fields");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Enroll request received - JSON: %s", buf);
    cJSON_Delete(test);

    // 5) Send raw JSON to app_logic (no struct conversion)
    esp_err_t r = app_logic_request_enroll(buf);
    free(buf);

    if (r != ESP_OK)
    {
        httpd_resp_set_hdr(req, "Retry-After", "3");
        send_text(req, 503, "System busy, try again later");
        return ESP_OK;
    }

    // 6) Phản hồi nhanh cho UI
    send_text(req, 200, "Enroll request accepted. Please place your finger on the sensor.");
    return ESP_OK;
}

// Handler for GET /members/list - Lấy danh sách members từ Google Sheets
static esp_err_t members_list_handler(httpd_req_t *req)
{
    set_no_cache(req);

    ESP_LOGI(TAG, "Members list requested");

    // Initialize HTTP client for GAS request
    esp_err_t err = http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to init HTTP client: %s", esp_err_to_name(err));
        send_text(req, 500, "Failed to connect to server");
        return ESP_OK;
    }

    // Create request to get member list
    cJSON *request_json = cJSON_CreateObject();
    cJSON_AddStringToObject(request_json, "action", "list");

    char *json_string = cJSON_Print(request_json);
    cJSON_Delete(request_json);

    if (!json_string)
    {
        http_client_cleanup();
        send_text(req, 500, "JSON creation failed");
        return ESP_OK;
    }

    // Send POST request to GAS
    ESP_LOGI(TAG, "Sending request to GAS: %s", json_string);
    err = http_client_post(json_string);
    free(json_string);
    http_client_cleanup();

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP POST failed: %s", esp_err_to_name(err));
        send_text(req, 500, "Failed to get member list");
        return ESP_OK;
    }

    // TODO: Parse response from GAS and return it
    // For now, return mock data
    const char *mock_data = "["
                            "{\"mssv\":\"CT012345\",\"fullname\":\"Nguyen Van A\",\"clazz\":\"CNTT-K61\",\"finger_id\":1},"
                            "{\"mssv\":\"CT012346\",\"fullname\":\"Tran Thi B\",\"clazz\":\"CNTT-K62\",\"finger_id\":2}"
                            "]";

    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_sendstr(req, mock_data);
}

// Handler for POST /members/delete - Xóa member và vân tay
static esp_err_t members_delete_handler(httpd_req_t *req)
{
    set_no_cache(req);

    // 1) Kiểm tra Content-Type
    char ctype[64] = {0};
    size_t need = httpd_req_get_hdr_value_len(req, "Content-Type");
    if (need == 0 || need >= sizeof(ctype))
    {
        send_text(req, 415, "Expect application/json");
        return ESP_OK;
    }
    httpd_req_get_hdr_value_str(req, "Content-Type", ctype, sizeof(ctype));
    if (!content_type_is_json(ctype))
    {
        send_text(req, 415, "Expect application/json");
        return ESP_OK;
    }

    // 2) Đọc body
    int total = req->content_len;
    if (total <= 0 || total > 512)
    {
        send_text(req, (total > 512) ? 413 : 400, "Bad body size");
        return ESP_OK;
    }

    char *buf = (char *)malloc((size_t)total + 1);
    if (!buf)
    {
        send_text(req, 500, "No memory");
        return ESP_OK;
    }

    int cur = 0;
    while (cur < total)
    {
        int r = httpd_req_recv(req, buf + cur, total - cur);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0)
        {
            free(buf);
            send_text(req, 400, "Failed to read body");
            return ESP_OK;
        }
        cur += r;
    }
    buf[cur] = '\0';

    // 3) Parse JSON để lấy mssv và finger_id
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root)
    {
        send_text(req, 400, "Invalid JSON format");
        return ESP_OK;
    }

    cJSON *j_mssv = cJSON_GetObjectItemCaseSensitive(root, "mssv");
    cJSON *j_finger_id = cJSON_GetObjectItemCaseSensitive(root, "finger_id");

    if (!cJSON_IsString(j_mssv) || !cJSON_IsNumber(j_finger_id))
    {
        cJSON_Delete(root);
        send_text(req, 400, "Missing mssv or finger_id");
        return ESP_OK;
    }

    const char *mssv = j_mssv->valuestring;
    int finger_id = (int)j_finger_id->valuedouble;

    ESP_LOGI(TAG, "Delete request: MSSV=%s, Finger ID=%d", mssv, finger_id);

    cJSON_Delete(root);

    // 4) Delete fingerprint from AS608 sensor
    ESP_LOGI(TAG, "Deleting fingerprint ID %d from sensor", finger_id);
    esp_err_t as608_result = as608_delete_finger((uint16_t)finger_id);
    if (as608_result != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to delete fingerprint from sensor: %s", esp_err_to_name(as608_result));
        send_text(req, 500, "Failed to delete fingerprint from sensor");
        return ESP_OK;
    }

    // 5) Delete from Google Apps Script
    ESP_LOGI(TAG, "Deleting member %s from Google Sheets", mssv);
    esp_err_t http_err = http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);
    if (http_err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to init HTTP client: %s", esp_err_to_name(http_err));
        send_text(req, 500, "Failed to connect to server");
        return ESP_OK;
    }

    // Create delete request JSON
    cJSON *delete_json = cJSON_CreateObject();
    cJSON_AddStringToObject(delete_json, "action", "delete");
    cJSON_AddStringToObject(delete_json, "mssv", mssv);
    cJSON_AddNumberToObject(delete_json, "finger_id", finger_id);

    char *json_string = cJSON_Print(delete_json);
    cJSON_Delete(delete_json);

    if (!json_string)
    {
        http_client_cleanup();
        send_text(req, 500, "JSON creation failed");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Sending delete request to GAS: %s", json_string);
    http_err = http_client_post(json_string);
    free(json_string);
    http_client_cleanup();

    if (http_err != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP POST to GAS failed: %s", esp_err_to_name(http_err));
        send_text(req, 500, "Failed to delete from database");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Member %s deleted successfully", mssv);
    send_text(req, 200, "Member deleted successfully");
    return ESP_OK;
}

// Handler for POST /members/empty - Xóa tất cả members và vân tay
static esp_err_t members_empty_handler(httpd_req_t *req)
{
    set_no_cache(req);

    ESP_LOGI(TAG, "Empty all members requested");

    // 1) Empty all fingerprints from AS608 sensor
    ESP_LOGI(TAG, "Clearing all fingerprints from sensor");
    esp_err_t as608_result = as608_do_empty();
    if (as608_result != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to clear fingerprints from sensor: %s", esp_err_to_name(as608_result));
        send_text(req, 500, "Failed to clear fingerprints from sensor");
        return ESP_OK;
    }

    // 2) Clear all data from Google Apps Script
    ESP_LOGI(TAG, "Clearing all members from Google Sheets");
    esp_err_t http_err = http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);
    if (http_err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to init HTTP client: %s", esp_err_to_name(http_err));
        send_text(req, 500, "Failed to connect to server");
        return ESP_OK;
    }

    // Create empty request JSON
    cJSON *empty_json = cJSON_CreateObject();
    cJSON_AddStringToObject(empty_json, "action", "empty");

    char *json_string = cJSON_Print(empty_json);
    cJSON_Delete(empty_json);

    if (!json_string)
    {
        http_client_cleanup();
        send_text(req, 500, "JSON creation failed");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Sending empty request to GAS: %s", json_string);
    http_err = http_client_post(json_string);
    free(json_string);
    http_client_cleanup();

    if (http_err != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP POST to GAS failed: %s", esp_err_to_name(http_err));
        send_text(req, 500, "Failed to clear database");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "All members deleted successfully");
    send_text(req, 200, "All members deleted successfully");
    return ESP_OK;
}
