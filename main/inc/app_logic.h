#ifndef APP_LOGIC_H
#define APP_LOGIC_H

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include "gpio.h"        // For event bits and gpio_event_t
#include "http_client.h" // For HTTP_CLIENT_URL and HTTP_CLIENT_TIMEOUT

#define ENROLL_MAX_BODY 512
#define ENROLL_MIN_LEN 2
#define ENROLL_MAX_LEN 64

// Additional event bits not defined in gpio.h
#define BIT_POST (1 << 3)

typedef enum
{
    STATE_SEARCH,
    STATE_ENROLL,
    STATE_EMPTY
} finger_state_t;

// Fingerprint search result structure
typedef struct
{
    uint16_t id;
    uint16_t confidence;
} fingerprint_search_t;

// Queue item for enrollment requests with raw JSON
typedef struct
{
    char json_data[1024]; // Raw JSON from HTTP request
    uint16_t finger_id;   // Will be filled after enrollment
} enroll_queue_item_t;

// Queue item for HTTP POST requests
typedef struct
{
    char *json_data; // Complete JSON to send (malloc'd)
    size_t data_len; // Length of JSON data
} http_post_queue_item_t;

typedef struct
{
    EventGroupHandle_t events;
    QueueHandle_t q_enroll_in;  // Queue for enrollment requests (enroll_queue_item_t)
    QueueHandle_t q_enroll_out; // Queue for HTTP POST (http_post_queue_item_t)
    QueueHandle_t q_http_post;  // New queue for HTTP posting
    TaskHandle_t finger_task_handle;
    TaskHandle_t http_task_handle;
} app_context_t;

typedef struct
{
    char mssv[16];
    char fullname[64];
    char class[16];
} enroll_infor;

typedef struct
{
    char mssv[16];
    char fullname[64];
    char class[16];
    uint16_t finger_id;
} enroll_final;

void app_logic_init(void);
void app_logic_system_init(void);                          // Initialize all system components
void app_logic_trigger_manual_sync(void);                  // Debug function
esp_err_t app_logic_request_enroll(const char *json_data); // Changed to accept raw JSON

#endif