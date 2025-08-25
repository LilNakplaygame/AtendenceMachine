#include "gpio.h"
#include "esp_log.h"

static const char *TAG = "GPIO";
static EventGroupHandle_t s_app_events = NULL;

QueueHandle_t gpio_evt_queue = NULL;

static void IRAM_ATTR gpio_isr_handle(void *arg)
{
    gpio_event_t evt;
    evt.pin = (uint32_t)(uintptr_t)arg;
    if (evt.pin == AS608_IRQ_Pin)
    {
        evt.type = EVT_AS608;
    }
    else if (evt.pin == ENROLL_PIN)
    {
        evt.type = EVT_ENROLL;
    }
    else if (evt.pin == EMPTY_PIN)
    {
        evt.type = EVT_EMPTY;
    }
    else
    {
        return;
    }
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    xQueueSendFromISR(gpio_evt_queue, &evt, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

static void gpio_task(void *arg)
{
    gpio_event_t evt;
    while (1)
    {
        if (xQueueReceive(gpio_evt_queue, &evt, portMAX_DELAY))
        {
            switch (evt.type)
            {
            case EVT_AS608:
                xEventGroupSetBits(s_app_events, BIT_IRQ);
                break;
            case EVT_ENROLL:
                xEventGroupSetBits(s_app_events, BIT_ENROLL);
                break;
            case EVT_EMPTY:
                xEventGroupSetBits(s_app_events, BIT_EMPTY);
                break;
            }
        }
    }
}

void gpio_init(EventGroupHandle_t app_events)
{
    s_app_events = app_events;

    gpio_evt_queue = xQueueCreate(10, sizeof(gpio_event_t));

    if (!gpio_evt_queue)
    {
        ESP_LOGE(TAG, "Loi tao queue");
        return;
    }
    gpio_config_t interrupt_cfg = {
        .pin_bit_mask = 1ULL << AS608_IRQ_Pin,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE};
    gpio_config(&interrupt_cfg);

    gpio_config_t enroll_cfg = {
        .pin_bit_mask = 1ULL << ENROLL_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE};
    gpio_config(&enroll_cfg);

    gpio_config_t empty_cfg = {
        .pin_bit_mask = 1ULL << EMPTY_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE};
    gpio_config(&empty_cfg);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(AS608_IRQ_Pin, gpio_isr_handle, (void *)(uintptr_t)AS608_IRQ_Pin);
    gpio_isr_handler_add(ENROLL_PIN, gpio_isr_handle, (void *)(uintptr_t)ENROLL_PIN);
    gpio_isr_handler_add(EMPTY_PIN, gpio_isr_handle, (void *)(uintptr_t)EMPTY_PIN);
    xTaskCreate(gpio_task, "gpio_task", 2048, NULL, 5, NULL);
}
