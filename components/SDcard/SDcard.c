#include "SDcard.h"
#include <string.h> // Để dùng strcmp, strerror
#include <errno.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "SDcard";

static SemaphoreHandle_t sd_mutex = NULL;

void SDCard_Lock()
{
    if (sd_mutex != NULL)
    {
        xSemaphoreTake(sd_mutex, portMAX_DELAY);
    }
}

void SDcard_Unlock()
{
    if (sd_mutex != NULL)
    {
        xSemaphoreGive(sd_mutex);
    }
}

esp_err_t SDcard_Init()
{
    if (sd_mutex == NULL)
    {
        sd_mutex = xSemaphoreCreateMutex();
    }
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
    err = esp_vfs_fat_sdspi_mount(SD_path, &host, &slot_config, &mount_config, &card);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to mount filesystem.");
        return err;
    }
    else
    {
        ESP_LOGI(TAG, "SD card mounted at %s\n", SD_path);
    }
    sdmmc_card_print_info(stdout, card);
    const char *sheets_dir = "/sdcard/sheets";
    struct stat st = {0};
    if (stat(sheets_dir, &st) == -1)
    {
        ESP_LOGI(TAG, "Creating directory: %s", sheets_dir);
        if (mkdir(sheets_dir, 0755) != 0)
        {
            ESP_LOGE(TAG, "Failed to create directory %s. Error: %s", sheets_dir, strerror(errno));
            // Không trả về lỗi ở đây để các chức năng khác vẫn có thể chạy
        }
    }
    return err;
}

bool SDcard_file_exists(const char *path)
{
    struct stat st;
    SDCard_Lock();
    bool exists = (stat(path, &st) == 0); // Đọc thẻ SD TRONG LÚC đang khóa
    SDcard_Unlock();                      // Mở khóa sau khi xong
    return exists;
}

long SDcard_GetSize(const char *path)
{
    SDCard_Lock();
    struct stat st;
    if (stat(path, &st) == 0)
    {
        SDcard_Unlock();
        return st.st_size;
    }
    ESP_LOGE(TAG, "Failed to get file size: %s", path);
    SDcard_Unlock();
    return -1;
}

esp_err_t SDcard_Read(const char *path, uint8_t *chunk_buffer, uint32_t offset, size_t chunk_size)
{
    SDCard_Lock();
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        ESP_LOGE(TAG, " open file failed: %s", path);
        SDcard_Unlock();
        return ESP_FAIL;
    }
    fseek(f, offset, SEEK_SET);
    fread(chunk_buffer, 1, chunk_size, f);
    fclose(f);
    SDcard_Unlock();
    return ESP_OK;
}

esp_err_t SDcard_Delete(const char *path)
{
    if (path == NULL)
        return ESP_ERR_INVALID_ARG;

    SDCard_Lock();
    int res = remove(path);
    if (res != 0)
    {
        ESP_LOGE(TAG, "Xoa file %s THAT BAI. Ma loi: %d - %s", path, errno, strerror(errno));
        SDcard_Unlock();
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Da xoa file: %s", path);
    SDcard_Unlock();
    return ESP_OK;
}

static esp_err_t SDcard_list_internal(const char *base_path, int depth)
{
    char full_path[128];
    struct dirent *entry;
    DIR *dir = opendir(base_path);

    if (!dir)
        return ESP_FAIL;

    while ((entry = readdir(dir)) != NULL)
    {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;

        snprintf(full_path, sizeof(full_path), "%s/%.32s", base_path, entry->d_name);

        // In ra màn hình
        for (int i = 0; i < depth; i++)
            printf("  ");
        if (entry->d_type == DT_DIR)
        {
            printf("📁 %s/\n", entry->d_name);
            SDcard_list_internal(full_path, depth + 1);
        }
        else
        {
            printf("📄 %s\n", entry->d_name);
        }
    }
    closedir(dir);
    return ESP_OK;
}

esp_err_t SDcard_list(const char *base_path)
{
    SDCard_Lock();
    esp_err_t res = SDcard_list_internal(base_path, 0);
    SDcard_Unlock();
    return res;
}

esp_err_t SDcard_RotateLogIfNeeded(const char *file_path, const char *backup_path, long max_size)
{
    struct stat st;
    esp_err_t err = ESP_OK;

    SDCard_Lock();

    if (stat(file_path, &st) == 0)
    {
        if (st.st_size >= max_size)
        {
            ESP_LOGW(TAG, "File %s dat %ld bytes (Max: %ld). Tien hanh Rotate...", file_path, st.st_size, max_size);

            remove(backup_path);

            if (rename(file_path, backup_path) == 0)
            {
                ESP_LOGI(TAG, "Rotate log thanh cong: %s -> %s", file_path, backup_path);
            }
            else
            {
                ESP_LOGE(TAG, "Loi doi ten file! Ma loi: %d - %s", errno, strerror(errno));
                err = ESP_FAIL;
            }
        }
    }

    SDcard_Unlock();
    return err;
}

long SDcard_GetOffsetOfLastLines(const char *path, int line_count)
{
    SDCard_Lock();
    FILE *f = fopen(path, "r");
    if (!f)
    {
        SDcard_Unlock();
        return 0;
    }

    fseek(f, 0, SEEK_END);
    long pos = ftell(f);
    int count = 0;

    while (pos > 0 && count <= line_count)
    {
        fseek(f, --pos, SEEK_SET);
        if (fgetc(f) == '\n')
        {
            count++;
        }
    }
    fclose(f);
    SDcard_Unlock();
    return pos;
}

esp_err_t SDcard_Rename(const char *old_path, const char *new_path)
{
    if (old_path == NULL || new_path == NULL)
        return ESP_ERR_INVALID_ARG;

    SDCard_Lock();
    int res = rename(old_path, new_path);
    if (res != 0)
    {
        ESP_LOGE(TAG, "Doi ten tu %s sang %s THAT BAI. Ma loi: %d - %s",
                 old_path, new_path, errno, strerror(errno));
        SDcard_Unlock();
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Doi ten thanh cong: %s -> %s", old_path, new_path);
    SDcard_Unlock();
    return ESP_OK;
}