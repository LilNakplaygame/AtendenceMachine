#include "SDcard.h"
#include <string.h> // Để dùng strcmp, strerror
#include <errno.h>

esp_err_t ret;
static const char *TAG = "SDcard";
extern SemaphoreHandle_t spi_mutex;

void SDcard_Init()
{
    /*
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = SDCARD_MOSI,
        .miso_io_num = SDCARD_MISO,
        .sclk_io_num = SDCARD_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };
    ret = spi_bus_initialize(HSPI_HOST, &bus_cfg, SPI_DMA_CH2);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to initialize SPI bus.");
        return;
    }
    else
    {
        ESP_LOGI(TAG, "SPI bus initialized.");
    }
    */
    // Đã được init ở w25q

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 5,
        .allocation_unit_size = 16 * 1024};

    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = SDCARD_CS;
    slot_config.host_id = HSPI_HOST;

    sdmmc_card_t *card;
    const char *SD_path = "/sdcard";
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.max_freq_khz = 12000; // SDMMC_FREQ_DEFAULT;
    // host.slot = HSPI_HOST;
    ret = esp_vfs_fat_sdspi_mount(SD_path, &host, &slot_config, &mount_config, &card);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to mount filesystem.");
        return;
    }
    else
    {
        ESP_LOGI(TAG, "Filesystem mounted.");
    }
    printf("SD card mounted at %s\n", SD_path);
    sdmmc_card_print_info(stdout, card);
}

long SDcard_GetSize(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        ESP_LOGE(TAG, " open to read file size failed: %s", path);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    printf(" File size: %ld bytes", file_size);
    rewind(f);
    fclose(f);
    return file_size;
}

void SDcard_Read(const char *path, uint16_t *chunk_data, uint32_t offset, uint16_t chunk_size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        ESP_LOGE(TAG, " open file failed: %s", path);
        return;
    }
    ESP_LOGI(TAG, "File opened: %s", path);
    long file_size = SDcard_GetSize(path);
    fseek(f, offset, SEEK_SET);
    size_t Read_SizeData = fread(chunk_data, 2, chunk_size, f);
    if (Read_SizeData != chunk_size)
    {
        ESP_LOGE(TAG, "File read error: %s", path);
    }
    else
    {
        ESP_LOGI(TAG, "File read successfully: %s", path);
    }
    fclose(f);
    return;
}

void SDcard_delete(const char *path)
{
    ESP_LOGI(TAG, "Dang xoa file: %s", path);
    int res = remove(path);
    if (res == 0)
    {
        ESP_LOGI(TAG, "Xoa file: %s thanh cong.", path);
    }
    else
    {
        ESP_LOGE(TAG, "Xoa file %s khong thanh cong, ma loi: %d", path, errno);
        ESP_LOGE(TAG, "MO TA LOI: %s", strerror(errno));
    }
}

void SDcard_list(const char *base_path, int depth)
{
    char full_path[512];
    struct dirent *entry;

    DIR *dir = opendir(base_path);
    if (!dir)
    {
        ESP_LOGE("LIST_FILES", "Lỗi, không thể mở thư mục: %s", base_path);
        return;
    }

    while ((entry = readdir(dir)) != NULL)
    {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
        {
            continue;
        }
        snprintf(full_path, sizeof(full_path), "%s/%s", base_path, entry->d_name);
        for (int i = 0; i < depth; i++)
        {
            printf("    ");
        }

        if (entry->d_type == DT_DIR)
        {
            printf("📁 %s/\n", entry->d_name);
            SDcard_list(full_path, depth + 1);
        }
        else
        {
            printf("📄 %s\n", entry->d_name);
        }
    }
    closedir(dir);
}