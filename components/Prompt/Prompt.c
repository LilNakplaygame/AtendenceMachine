// #include <stdio.h>
// #include "Prompt.h"
// #include "cJSON.h"
// #include "http_client_.h"
// #include "esp_log.h"
// #include <string.h>

// #define MAX_JSON_SIZE 2048
// #define MAX_CONTENT_SIZE 256

// static const char *TAG = "PROMPT";

// // static prompt_format_t type_of_content[] = {
// //     {.path = "/sdcard/HP.WAV", .prompt_text = "Cho tôi một lời chúc sinh nhật(dưới 10 từ, nội dung trả vể chỉ có lời chúc)"},
// //     {.path = "/sdcard/2011.WAV", .prompt_text = "Cho tôi một lời chúc ngày nhà giáo Việt Nam (dưới 10 từ, nội dung trả vể chỉ có lời chúc)"},
// //     {.path = "/sdcard/2010.WAV", .prompt_text = "Cho tôi một lời chúc ngày phụ nữ Việt Nam(dưới 10 từ, nội dung trả vể chỉ có lời chúc)"},
// //     {.path = "/sdcard/83.WAV", .prompt_text = "Cho tôi một lời chúc ngày quốc tế phụ nữ(dưới 10 từ, nội dung trả vể chỉ có lời chúc)"},
// //     {.path = "/sdcard/AC.WAV", .prompt_text = "Cho tôi một lời chào ngày mới(dưới 10 từ, nội dung trả vể chỉ có lời chào)"}};

// static prompt_format_t type_of_content[] = {
//     {.path = "/sdcard/xin_cam_on.WAV", .prompt_text = "Cho tôi một lời chúc ngày mới (dưới 10 từ, nội dung trả vể chỉ có lời chúc)"}};

// #define NUM_TYPE_OF_CONTENT (sizeof(type_of_content) / sizeof(type_of_content[0]))

// static char *create_promt_content_payload(char *promt_text)
// {
//     char *json_string = NULL;
//     cJSON *root = cJSON_CreateObject();
//     if (!root)
//         return NULL;
//     cJSON *contents = cJSON_AddArrayToObject(root, "contents");
//     cJSON *contents_item = cJSON_CreateObject();
//     cJSON_AddItemToArray(contents, contents_item);

//     cJSON *part = cJSON_AddArrayToObject(contents_item, "parts");

//     cJSON *part_item = cJSON_CreateObject();
//     cJSON_AddItemToArray(part, part_item);

//     cJSON *text = cJSON_AddStringToObject(part_item, "text", promt_text);

//     json_string = cJSON_PrintUnformatted(root);
//     cJSON_Delete(root);
//     return json_string;
// }

// static esp_err_t parse_content_from_json(char *output_buffer, size_t max_len, char *json_string)
// {
//     esp_err_t err = ESP_FAIL;
//     cJSON *root = cJSON_Parse(json_string);
//     cJSON *candidates = cJSON_GetObjectItemCaseSensitive(root, "candidates");
//     cJSON *first_candidates = cJSON_GetArrayItem(candidates, 0);
//     cJSON *content = cJSON_GetObjectItemCaseSensitive(first_candidates, "content");
//     cJSON *parts = cJSON_GetObjectItemCaseSensitive(content, "parts");
//     cJSON *first_part = cJSON_GetArrayItem(parts, 0);
//     cJSON *text = cJSON_GetObjectItemCaseSensitive(first_part, "text");
//     if (cJSON_IsString(text) && (text->valuestring != NULL))
//     {
//         snprintf(output_buffer, max_len, "%s", text->valuestring);
//         err = ESP_OK;
//     }
//     else
//     {
//         ESP_LOGE(TAG, "JSON format incorrect");
//     }
//     cJSON_Delete(root);
//     return err;
// }

// esp_err_t prompt_content()
// {
//     esp_err_t ret = ESP_OK;
//     char *response_buffer = calloc(1, MAX_JSON_SIZE);
//     char *content_buffer = calloc(1, MAX_CONTENT_SIZE);
//     if (!content_buffer || !response_buffer)
//     {
//         ESP_LOGE(TAG, "no memory!");
//         free(response_buffer);
//         free(content_buffer);
//         return ESP_ERR_NO_MEM;
//     }
//     for (int i = 0; i < NUM_TYPE_OF_CONTENT; i++)
//     {
//         char *post_json = create_promt_content_payload(type_of_content[i].prompt_text);
//         if (post_json == NULL)
//         {
//             ESP_LOGE(TAG, "Failed to create payload");
//             ret = ESP_ERR_NO_MEM;
//             break;
//         }
//         memset(response_buffer, 0, MAX_JSON_SIZE);
//         http_client_promt_content(post_json, response_buffer);
//         free(post_json);
//         if (parse_content_from_json(content_buffer, MAX_CONTENT_SIZE, response_buffer) == ESP_OK)
//         {
//             ESP_LOGI(TAG, "Content[%d]: %s", i, content_buffer);
//             http_client_secure_download(content_buffer, type_of_content[i].path);
//         }
//         else
//         {
//             ESP_LOGE(TAG, "Failed to parse response for index %d", i);
//         }
//     }
//     free(response_buffer);
//     free(content_buffer);
//     return ESP_OK;
// }

// esp_err_t save_audio_content(const char *content, const char *file_path)
// {
//     return http_client_secure_download(content, file_path);
// }