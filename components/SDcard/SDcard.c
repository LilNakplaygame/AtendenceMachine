#include "SDcard.h"
#include <string.h> // Để dùng strcmp, strerror
#include <errno.h>

static const char *TAG = "SDcard";
static sdmmc_card_t *s_card = NULL;

esp_err_t SDcard_Init()
{
    if (s_card != NULL)
        return ESP_OK;
    esp_err_t err = ESP_FAIL;
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 5,
        .allocation_unit_size = 16 * 1024};

    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = SDCARD_CS;
    slot_config.host_id = SPI2_HOST;

    sdmmc_card_t *card;
    const char *SD_path = "/sdcard";
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.max_freq_khz = 12000;
    host.slot = SPI2_HOST;
    err = esp_vfs_fat_sdspi_mount(SD_path, &host, &slot_config, &mount_config, &s_card);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to mount filesystem.");
        return err;
    }
    else
    {
        ESP_LOGI(TAG, "SD card mounted at %s\n", SD_path);
    }
    if (err == ESP_OK)
    {
        sdmmc_card_print_info(stdout, s_card);
    }
    else
    {
        s_card = NULL;
    }
    return err;
}

bool SDcard_file_exists(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0);
}

long SDcard_GetSize(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0)
    {
        return st.st_size;
    }
    ESP_LOGE(TAG, "Failed to get file size: %s", path);
    return -1;
}

esp_err_t SDcard_Read(const char *path, uint8_t *chunk_buffer, uint32_t offset, size_t chunk_size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        ESP_LOGE(TAG, " open file failed: %s", path);
        return ESP_FAIL;
    }
    fseek(f, offset, SEEK_SET);
    fread(chunk_buffer, 1, chunk_size, f);
    fclose(f);
    return ESP_OK;
}

esp_err_t SDcard_Delete(const char *path)
{
    int res = remove(path);
    if (res != 0)
    {
        ESP_LOGE(TAG, "Xoa file %s khong thanh cong, ma loi: %d - %s", path, errno, strerror(errno));
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t SDcard_list(const char *base_path, int depth)
{
    char full_path[128];
    struct dirent *entry;

    DIR *dir = opendir(base_path);
    if (!dir)
    {
        ESP_LOGE("LIST_FILES", "Lỗi, không thể mở thư mục: %s", base_path);
        return ESP_FAIL;
    }

    while ((entry = readdir(dir)) != NULL)
    {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
        {
            continue;
        }
        snprintf(full_path, sizeof(full_path), "%s/%.32s", base_path, entry->d_name);
        for (int i = 0; i < depth; i++)
        {
            printf("  ");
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
    return ESP_OK;
}

esp_err_t SDcard_Unmount(void)
{
    if (s_card == NULL)
        return ESP_OK;

    // Tháo driver thẻ nhớ ra
    esp_err_t err = esp_vfs_fat_sdcard_unmount("/sdcard", s_card);

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "SD Card Unmounted successfully");
        s_card = NULL; // Reset biến về NULL
    }
    return err;
}
