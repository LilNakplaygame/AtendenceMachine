#include <stdio.h>
#include <driver/spi_master.h>
#include <string.h>
#include "W25Q.h"
#include "data.h"

#define CHUNK 256
#define IMAGE_NUM_PAGE 600
#define SECTOR 4096
#define IMAGE_NUM_SECTOR 38

static const char *TAG = "W25Q";

static spi_device_handle_t spi_w25q;

esp_err_t W25Q_init(void)
{
    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = W25Q_CLK_SPEED,
        .mode = 0,
        .spics_io_num = W25Q_CS,
        .queue_size = 5,
    };
    esp_err_t err = spi_bus_add_device(SPI2_HOST, &devcfg, &spi_w25q);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "add device failed");
        return err;
    }
    return ESP_OK;
}

static esp_err_t W25Q_send(const uint8_t *tx_data, size_t len)
{
    if (tx_data == NULL || len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }
    spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = tx_data;
    t.rx_buffer = NULL;
    t.rxlength = 0;
    esp_err_t err = spi_device_transmit(spi_w25q, &t);
    return err;
}

static esp_err_t W25Q_send_and_receive(const uint8_t *tx_data, uint8_t *rx_data, size_t len)
{
    if (tx_data == NULL || len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }
    spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = tx_data;
    t.rx_buffer = rx_data;
    t.rxlength = len * 8;
    spi_device_acquire_bus(spi_w25q, portMAX_DELAY);
    esp_err_t err = spi_device_transmit(spi_w25q, &t);
    spi_device_release_bus(spi_w25q);
    return err;
}

static esp_err_t W25Q_send_then_receive(const uint8_t *tx_data, size_t tx_len, uint8_t *rx_data, size_t rx_len)
{
    if (tx_data == NULL || tx_len == 0 || rx_len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }
    size_t total_len = tx_len + rx_len;
    uint8_t *buffer = (uint8_t *)malloc(total_len * sizeof(uint8_t));
    if (buffer == NULL)
    {
        free(buffer);
        return ESP_FAIL;
    }
    memset(buffer, 0, total_len);
    memcpy(buffer, tx_data, tx_len);
    esp_err_t err = W25Q_send_and_receive(buffer, buffer, total_len);
    memcpy(rx_data, buffer + tx_len, rx_len);
    free(buffer);
    return err;
}

static esp_err_t W25Q_reset(void)
{
    uint8_t cmd[] = {W25Q_ENABLE_RESET, W25Q_RESET};
    return W25Q_send(cmd, 2);
}

static esp_err_t W25Q_enable_write(void)
{
    uint8_t data[] = {W25Q_WRITE_ENABLE};
    return W25Q_send(data, 1);
}

static esp_err_t W25Q_disable_write(void)
{
    uint8_t data[] = {W25Q_WRITE_DISABLE};
    return W25Q_send(data, 1);
}

static bool W25Q_check_status_reg_bit(uint8_t reg, uint8_t bit)
{
    uint8_t status;
    W25Q_send_then_receive(&reg, 1, &status, 1);
    return (status >> bit) & 1;
}

static void W25Q_wait_busy_bit()
{
    while (W25Q_check_status_reg_bit(STATUS_REG_1_READ, BUSY_BIT))
    {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

static esp_err_t W25Q_program_page(uint32_t address, uint8_t *data, size_t data_size)
{
    size_t total_size = data_size + 4;
    uint8_t data_trans[total_size];
    data_trans[0] = 0x02;
    data_trans[1] = (address >> 16) & 0xFF;
    data_trans[2] = (address >> 8) & 0xFF;
    data_trans[3] = address & 0xFF;
    memcpy(&data_trans[4], data, data_size);
    W25Q_wait_busy_bit();
    esp_err_t err = W25Q_enable_write();
    if (err != ESP_OK)
        return err;
    err = W25Q_send(data_trans, total_size);
    if (err != ESP_OK)
        return err;
    return ESP_OK;
}

esp_err_t W25Q_read(uint32_t address, uint8_t *data, size_t data_size)
{
    uint8_t data_trans[4];
    data_trans[0] = 0x03;
    data_trans[1] = (address >> 16) & 0xFF;
    data_trans[2] = (address >> 8) & 0xFF;
    data_trans[3] = address & 0xFF;
    W25Q_wait_busy_bit();
    return W25Q_send_then_receive(data_trans, 4, data, data_size);
}

esp_err_t W25Q_erase_chip(void)
{
    W25Q_wait_busy_bit();
    esp_err_t err = W25Q_enable_write();
    if (err != ESP_OK)
        return err;
    uint8_t cmd[] = {W25Q_ERASE};
    err = W25Q_send(cmd, 1);
    if (err != ESP_OK)
        return err;
    return ESP_OK;
}

esp_err_t W25Q_erase(uint32_t address, block_erase block)
{
    uint8_t data_trans[4];
    data_trans[0] = (uint8_t)block;
    data_trans[1] = (address >> 16) & 0xFF;
    data_trans[2] = (address >> 8) & 0xFF;
    data_trans[3] = address & 0xFF;
    W25Q_wait_busy_bit();
    esp_err_t err = W25Q_enable_write();
    if (err != ESP_OK)
        return err;
    err = W25Q_send(data_trans, 4);
    if (err != ESP_OK)
        return err;
    return ESP_OK;
}

esp_err_t W25Q_erase_image(uint32_t address)
{
    esp_err_t err = ESP_FAIL;
    for (int i = 0; i < IMAGE_NUM_SECTOR; i++)
    {
        err = W25Q_erase(address, BLOCK_4KB);
        if (err != ESP_OK)
            return err;
        address += SECTOR;
    }
    return err;
}

esp_err_t W25Q_program_image(uint32_t address)
{
    esp_err_t err = W25Q_erase_image(address);
    if (err != ESP_OK)
        return err;
    for (int i = 0; i < IMAGE_NUM_PAGE; i++)
    {
        err = W25Q_program_page(address + i * CHUNK, &data[i * CHUNK], CHUNK);
        if (err != ESP_OK)
            return err;
    }
    printf("0x%lx: PROGRAM DONE!\n", address);
    return err;
}