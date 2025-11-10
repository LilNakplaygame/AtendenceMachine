#ifndef GPIO_H
#define GPIO_H

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#define AS608_IRQ_PIN GPIO_NUM_27
#define WIFI_WAKE_SYNC_PIN GPIO_NUM_19
#define EMPTY_PIN GPIO_NUM_21
#define PN532_IRQ_PIN GPIO_NUM_33

#define BIT_IRQ_AS608 (1 << 0)
#define BIT_ENROLL (1 << 1)
#define BIT_EMPTY (1 << 2)
#define BIT_WIFI_WAKE_SYNC (1 << 4)
#define BIT_IRQ_PN532 (1 << 5)

typedef enum
{
    EVT_WIFI_WAKE_SYNC,
    EVT_EMPTY,
    EVT_AS608,
    EVT_PN532
} event_type_t;

typedef struct
{
    event_type_t type;
    uint32_t pin;
} gpio_event_t;

extern QueueHandle_t gpio_evt_queue;

void gpio_init(void);

#endif