#include "time_sync.h"
#include "esp_sntp.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <time.h>
#include <stdbool.h>

static const char *TAG = "TIME_SYNC";

// Configuration constants
#define TIME_SYNC_RETRY_COUNT 15
#define TIME_SYNC_RETRY_DELAY_MS 2000
#define TIME_SYNC_MIN_YEAR 2020

// State tracking
static bool is_time_synced = false;

void time_sync_init(void)
{
    ESP_LOGI(TAG, "Initializing SNTP time synchronization");

    // Use new ESP-IDF SNTP APIs with multiple servers
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.google.com");     // Backup server
    esp_sntp_setservername(2, "time.cloudflare.com"); // Second backup
    esp_sntp_init();

    time_t now = 0;
    struct tm timeinfo = {0};
    int retry = 0;

    while (timeinfo.tm_year < (TIME_SYNC_MIN_YEAR - 1900) && ++retry < TIME_SYNC_RETRY_COUNT)
    {
        ESP_LOGI(TAG, "Waiting for system time to be set... (%d/%d)", retry, TIME_SYNC_RETRY_COUNT);
        vTaskDelay(pdMS_TO_TICKS(TIME_SYNC_RETRY_DELAY_MS));
        time(&now);
        localtime_r(&now, &timeinfo);
    }

    // Set timezone to Vietnam (GMT+7)
    setenv("TZ", "ICT-7", 1);
    tzset();

    if (timeinfo.tm_year >= (TIME_SYNC_MIN_YEAR - 1900))
    {
        is_time_synced = true;
        char buf[64];
        strftime(buf, sizeof(buf), "%c", &timeinfo);
        ESP_LOGI(TAG, "Time synced successfully: %s", buf);
    }
    else
    {
        ESP_LOGW(TAG, "Time sync failed after %d retries", TIME_SYNC_RETRY_COUNT);
        is_time_synced = false;
    }
}

void time_sync_get_timestamp(char *buf, size_t buf_size)
{
    // Input validation
    if (buf == NULL || buf_size == 0)
    {
        ESP_LOGE(TAG, "Invalid buffer parameters");
        return;
    }

    time_t now;
    struct tm timeinfo;
    time(&now);
    localtime_r(&now, &timeinfo);

    size_t written = strftime(buf, buf_size, "%Y-%m-%d %H:%M:%S", &timeinfo);

    // Ensure null termination and check for errors
    if (written == 0 && buf_size > 0)
    {
        buf[0] = '\0';
        ESP_LOGW(TAG, "Failed to format timestamp - buffer too small");
    }
}

time_t time_sync_get_current_time(void)
{
    time_t now;
    time(&now);

    // Validate time is reasonable (after min year)
    struct tm timeinfo;
    localtime_r(&now, &timeinfo);

    if (timeinfo.tm_year < (TIME_SYNC_MIN_YEAR - 1900))
    {
        ESP_LOGW(TAG, "Current time seems invalid (year: %d)", timeinfo.tm_year + 1900);
        return 0; // Return 0 to indicate invalid time
    }

    return now;
}

bool time_sync_is_synchronized(void)
{
    // First check cached state
    if (!is_time_synced)
    {
        return false;
    }

    // Double check with current time to ensure it's still valid
    time_t now;
    struct tm timeinfo;
    time(&now);
    localtime_r(&now, &timeinfo);

    // Verify time is still reasonable
    bool time_valid = (timeinfo.tm_year >= (TIME_SYNC_MIN_YEAR - 1900));

    if (!time_valid)
    {
        ESP_LOGW(TAG, "Time sync lost - current year: %d", timeinfo.tm_year + 1900);
        is_time_synced = false; // Update cached state
    }

    return time_valid;
}