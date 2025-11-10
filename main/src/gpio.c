#include "gpio.h"
#include "esp_log.h"

static const char *TAG = "GPIO";

QueueHandle_t gpio_evt_queue = NULL;

static void IRAM_ATTR gpio_isr_handle(void *arg)
{
    gpio_event_t evt;
    evt.pin = (uint32_t)(uintptr_t)arg;

    if (evt.pin == AS608_IRQ_PIN)
    {
        evt.type = EVT_AS608;
    }
    else if (evt.pin == WIFI_WAKE_SYNC_PIN)
    {
        evt.type = EVT_WIFI_WAKE_SYNC;
    }
    else if (evt.pin == EMPTY_PIN)
    {
        evt.type = EVT_EMPTY;
    }
    else if (evt.pin == PN532_IRQ_PIN)
    {
        evt.type = EVT_PN532;
    }
    else
    {
        return; // Unknown pin, ignore
    }

    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    xQueueSendFromISR(gpio_evt_queue, &evt, &xHigherPriorityTaskWoken);
    if (xHigherPriorityTaskWoken == pdTRUE)
    {
        portYIELD_FROM_ISR();
    }
}

void gpio_init(void)
{
    esp_err_t ret;

    // Create GPIO event queue
    gpio_evt_queue = xQueueCreate(10, sizeof(gpio_event_t));
    if (!gpio_evt_queue)
    {
        ESP_LOGE(TAG, "Failed to create GPIO event queue");
        return;
    }
    ESP_LOGI(TAG, "GPIO event queue created successfully");

    // Configure AS608 interrupt pin (finger detection)
    gpio_config_t as608_interrupt_cfg = {
        .pin_bit_mask = 1ULL << AS608_IRQ_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE};
    ret = gpio_config(&as608_interrupt_cfg);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to configure AS608 interrupt pin: %s", esp_err_to_name(ret));
        return;
    }

    // Configure WiFi wake sync pin
    gpio_config_t wifi_wake_cfg = {
        .pin_bit_mask = 1ULL << WIFI_WAKE_SYNC_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE};
    ret = gpio_config(&wifi_wake_cfg);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to configure WiFi wake pin: %s", esp_err_to_name(ret));
        return;
    }

    // Configure empty button pin
    gpio_config_t empty_cfg = {
        .pin_bit_mask = 1ULL << EMPTY_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE};
    ret = gpio_config(&empty_cfg);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to configure empty button pin: %s", esp_err_to_name(ret));
        return;
    }

    // Configure PN532 interrupt pin
    gpio_config_t pn532_interrupt_cfg = {
        .pin_bit_mask = 1ULL << PN532_IRQ_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE};
    ret = gpio_config(&pn532_interrupt_cfg);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to configure PN532 interrupt pin: %s", esp_err_to_name(ret));
        return;
    }

    // Install GPIO ISR service
    ret = gpio_install_isr_service(0);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to install GPIO ISR service: %s", esp_err_to_name(ret));
        return;
    }

    // Add ISR handlers for each pin
    ret = gpio_isr_handler_add(AS608_IRQ_PIN, gpio_isr_handle, (void *)(uintptr_t)AS608_IRQ_PIN);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to add AS608 ISR handler: %s", esp_err_to_name(ret));
        return;
    }

    ret = gpio_isr_handler_add(WIFI_WAKE_SYNC_PIN, gpio_isr_handle, (void *)(uintptr_t)WIFI_WAKE_SYNC_PIN);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to add WiFi wake ISR handler: %s", esp_err_to_name(ret));
        return;
    }

    ret = gpio_isr_handler_add(EMPTY_PIN, gpio_isr_handle, (void *)(uintptr_t)EMPTY_PIN);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to add empty button ISR handler: %s", esp_err_to_name(ret));
        return;
    }

    ret = gpio_isr_handler_add(PN532_IRQ_PIN, gpio_isr_handle, (void *)(uintptr_t)PN532_IRQ_PIN);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to add PN532 ISR handler: %s", esp_err_to_name(ret));
        return;
    }

    ESP_LOGI(TAG, "All GPIO pins configured successfully:");
    ESP_LOGI(TAG, "  AS608 IRQ: GPIO_%d", AS608_IRQ_PIN);
    ESP_LOGI(TAG, "  WiFi Wake: GPIO_%d", WIFI_WAKE_SYNC_PIN);
    ESP_LOGI(TAG, "  Empty Button: GPIO_%d", EMPTY_PIN);
    ESP_LOGI(TAG, "  PN532 IRQ: GPIO_%d", PN532_IRQ_PIN);
}
