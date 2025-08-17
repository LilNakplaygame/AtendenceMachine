#ifndef GPIO_H
#define GPIO_H

#include <stdbool.h>

#define SEARCH_PIN GPIO_NUM_18
#define ENROLL_PIN GPIO_NUM_19
#define EMPTY_PIN GPIO_NUM_21

void gpio_init(void);
bool gpio_search_ready(void);
bool gpio_enroll_ready(void);
bool gpio_empty_ready(void);

#endif