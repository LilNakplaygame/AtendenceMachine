#ifndef _UART_H
#define _UART_H

#include "driver/uart.h"
#include "esp_err.h"

#define UART_BUF_SIZE 1024

void uart_init(uart_port_t uart_num, int tx_pin, int rx_pin, int baudrate);

#endif