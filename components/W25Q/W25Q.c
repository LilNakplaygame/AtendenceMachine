#include <stdio.h>
#include <driver/spi_master.h>
#include <string.h>
#include "W25Q.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "data.h"

#define W25Q_MOSI 13
#define W25Q_MISO 12
#define W25Q_SCLK 14
#define W25Q_CS 15
#define W25Q_MAX_TRANSFER_SIZE 38400 * 2
#define W25Q_CLK_SPEED 20 * 1000 * 1000 // 40 MHz

#define W25Q_ENABLE_RESET 0x66
#define W25Q_RESET 0x99
#define W25Q_WRITE_ENABLE 0x06
#define W25Q_WRITE_DISABLE 0x04
#define W25Q_ERASE 0xC7

#define STATUS_REG_1_READ 0x05
#define STATUS_REG_1_WRITE 0x01
#define BUSY_BIT 0

const char *TAG = "W25Q";

spi_device_handle_t spi_w25q;

SemaphoreHandle_t mutex_w25q_using;

const GIF_infor GIF_infor_array[NUM] = {
    {.addr = 0x000000, .n_frame = 11},
    {.addr = 0x1A2000, .n_frame = 3},
    {.addr = 0x214000, .n_frame = 8},
    {.addr = 0x344000, .n_frame = 5}};

void W25Q_callback()
{
}

void W25Q_init()
{
    spi_bus_config_t cfg = {
        .mosi_io_num = W25Q_MOSI,
        .miso_io_num = W25Q_MISO,
        .sclk_io_num = W25Q_SCLK,
        .quadhd_io_num = -1,
        .quadwp_io_num = -1,
        .max_transfer_sz = W25Q_MAX_TRANSFER_SIZE,
    };

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = W25Q_CLK_SPEED,
        .mode = 0,
        .spics_io_num = W25Q_CS,
        .queue_size = 5,
        .post_cb = W25Q_callback,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(HSPI_HOST, &cfg, SPI_DMA_CH2));
    ESP_ERROR_CHECK(spi_bus_add_device(HSPI_HOST, &devcfg, &spi_w25q));

    mutex_w25q_using = xSemaphoreCreateMutex();
}

void W25Q_send(const uint8_t *tx_data, size_t len)
{
    if (len == 0)
        return;

    spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = tx_data;
    t.rx_buffer = NULL;
    t.rxlength = 0;
    xSemaphoreTake(mutex_w25q_using, portMAX_DELAY);
    ESP_ERROR_CHECK(spi_device_transmit(spi_w25q, &t));
    xSemaphoreGive(mutex_w25q_using);
    return;
}

void W25Q_receive(uint8_t *rx_data, size_t len)
{
    if (len == 0)
        return;

    spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = NULL;
    t.rxlength = len * 8;
    t.rx_buffer = rx_data;
    xSemaphoreTake(mutex_w25q_using, portMAX_DELAY);
    ESP_ERROR_CHECK(spi_device_transmit(spi_w25q, &t));
    xSemaphoreGive(mutex_w25q_using);
    return;
}

void W25Q_send_and_receive(const uint8_t *tx_data, uint8_t *rx_data, size_t len)
{
    if (len == 0)
        return;

    spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = tx_data;
    t.rx_buffer = rx_data;
    t.rxlength = len * 8;
    xSemaphoreTake(mutex_w25q_using, portMAX_DELAY);
    ESP_ERROR_CHECK(spi_device_transmit(spi_w25q, &t));
    xSemaphoreGive(mutex_w25q_using);
    return;
}

void W25Q_send_then_receive(const uint8_t *tx_data, size_t tx_len, uint8_t *rx_data, size_t rx_len)
{
    if (tx_len == 0 || rx_len == 0)
        return;
    size_t total_len = tx_len + rx_len;
    uint8_t *new_tx_data = (uint8_t *)malloc(total_len * sizeof(uint8_t));
    uint8_t *new_rx_data = (uint8_t *)malloc(total_len * sizeof(uint8_t));
    if (new_tx_data == NULL || new_rx_data == NULL)
    {
        free(new_tx_data);
        free(new_rx_data);
        return;
    }
    for (int i = 0; i < total_len; i++)
    {
        new_rx_data[i] = 0;
        new_tx_data[i] = 0;
    }
    memcpy(new_tx_data, tx_data, tx_len);
    W25Q_send_and_receive(new_tx_data, new_rx_data, total_len);
    memcpy(rx_data, new_rx_data + tx_len, rx_len);
    free(new_tx_data);
    free(new_rx_data);
    return;
}

void W25Q_reset()
{
    uint8_t cmd[] = {W25Q_ENABLE_RESET, W25Q_RESET};
    W25Q_send(cmd, 2);
    return;
}

void W25Q_enable_write()
{
    uint8_t data[] = {W25Q_WRITE_ENABLE};
    W25Q_send(data, 1);
}

void W25Q_disable_write()
{
    uint8_t data[] = {W25Q_WRITE_DISABLE};
    W25Q_send(data, 1);
}

bool W25Q_check_status_reg_bit(uint8_t reg, uint8_t bit)
{
    uint8_t status;
    W25Q_send_then_receive(&reg, 1, &status, 1);
    return (status >> bit) & 1;
}

void W25Q_wait_busy_bit()
{
    while (W25Q_check_status_reg_bit(STATUS_REG_1_READ, BUSY_BIT))
    {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

void W25Q_program_page(uint32_t address, uint8_t *data, size_t data_size)
{
    size_t total_size = data_size + 4;
    uint8_t *data_trans = (uint8_t *)malloc(sizeof(uint8_t) * total_size);
    if (!data_trans)
    {
        ESP_LOGE(TAG, "out of memory");
        return;
    }
    data_trans[0] = 0x02;
    data_trans[1] = (address >> 16) & 0xFF;
    data_trans[2] = (address >> 8) & 0xFF;
    data_trans[3] = address & 0xFF;
    memcpy(&data_trans[4], data, data_size);
    W25Q_wait_busy_bit();
    W25Q_enable_write();
    W25Q_send(data_trans, total_size);
    free(data_trans);
    W25Q_wait_busy_bit();
}

void W25Q_read(uint32_t address, uint8_t *data, size_t data_size)
{
    uint8_t *data_trans = (uint8_t *)malloc(sizeof(uint8_t) * 4);
    if (!data_trans)
    {
        ESP_LOGE(TAG, "out of memory");
        return;
    }
    data_trans[0] = 0x03;
    data_trans[1] = (address >> 16) & 0xFF;
    data_trans[2] = (address >> 8) & 0xFF;
    data_trans[3] = address & 0xFF;
    W25Q_wait_busy_bit();
    W25Q_send_then_receive(data_trans, 4, data, data_size);
    W25Q_wait_busy_bit();
    free(data_trans);
}

void W25Q_erase_chip()
{
    W25Q_wait_busy_bit();
    W25Q_enable_write();
    uint8_t cmd[] = {W25Q_ERASE};
    W25Q_send(cmd, 1);
    W25Q_wait_busy_bit();
}

void W25Q_erase(uint32_t address, block_erase block)
{
    uint8_t data_trans[4];
    data_trans[0] = (uint8_t)block;
    data_trans[1] = (address >> 16) & 0xFF;
    data_trans[2] = (address >> 8) & 0xFF;
    data_trans[3] = address & 0xFF;
    W25Q_wait_busy_bit();
    W25Q_enable_write();
    W25Q_send(data_trans, 4);
    W25Q_wait_busy_bit();
}

void W25Q_erase_image(uint32_t address)
{
    for (int i = 0; i < 38; i++)
    {
        W25Q_erase(address, BLOCK_4KB);
        address += 4 * 1024;
    }
}

void W25Q_program_image(uint32_t address)
{
    W25Q_erase_image(address);
    uint32_t chunk = 256;
    for (int i = 0; i < 600; i++)
    {
        W25Q_program_page(address + i * chunk, &data[i * chunk], chunk);
    }
    printf("0x%lx: PROGRAM DONE!\n", address);
}