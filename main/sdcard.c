#include "sdcard.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "board.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static const char *TAG = "sdcard";
static sdcard_status_t s_status;
static sdmmc_card_t *s_card;

const sdcard_status_t *sdcard_get_status(void)
{
    return &s_status;
}

esp_err_t sdcard_init(sdcard_status_t *out)
{
    memset(&s_status, 0, sizeof(s_status));
    snprintf(s_status.status, sizeof(s_status.status), "SD: none");

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 5,
        .allocation_unit_size = 16 * 1024,
    };

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = BOARD_SD_SPI_HOST;

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = BOARD_SD_MOSI_GPIO,
        .miso_io_num = BOARD_SD_MISO_GPIO,
        .sclk_io_num = BOARD_SD_SCLK_GPIO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };

    esp_err_t ret = spi_bus_initialize(host.slot, &bus_cfg, SDSPI_DEFAULT_DMA);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SPI bus init failed: %s", esp_err_to_name(ret));
        snprintf(s_status.status, sizeof(s_status.status), "SD: SPI fail");
        if (out) {
            *out = s_status;
        }
        return ret;
    }

    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = BOARD_SD_CS_GPIO;
    slot_config.host_id = host.slot;

    ret = esp_vfs_fat_sdspi_mount(BOARD_SD_MOUNT_POINT, &host, &slot_config, &mount_config, &s_card);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Mount failed (%s) — insert a FAT-formatted card", esp_err_to_name(ret));
        snprintf(s_status.status, sizeof(s_status.status), "SD: no card");
        if (out) {
            *out = s_status;
        }
        return ret;
    }

    s_status.mounted = true;
    sdmmc_card_print_info(stdout, s_card);

    const char *path = BOARD_SD_MOUNT_POINT "/bringup.txt";
    FILE *f = fopen(path, "w");
    if (!f) {
        ESP_LOGE(TAG, "open for write failed");
        snprintf(s_status.status, sizeof(s_status.status), "SD: write fail");
        if (out) {
            *out = s_status;
        }
        return ESP_FAIL;
    }
    fprintf(f, "xiao-expansion ok\n");
    fclose(f);

    char line[64] = {0};
    f = fopen(path, "r");
    if (!f) {
        ESP_LOGE(TAG, "open for read failed");
        snprintf(s_status.status, sizeof(s_status.status), "SD: read fail");
        if (out) {
            *out = s_status;
        }
        return ESP_FAIL;
    }
    if (fgets(line, sizeof(line), f) == NULL) {
        fclose(f);
        snprintf(s_status.status, sizeof(s_status.status), "SD: empty");
        if (out) {
            *out = s_status;
        }
        return ESP_FAIL;
    }
    fclose(f);

    s_status.smoke_ok = (strstr(line, "xiao-expansion ok") != NULL);
    if (s_status.smoke_ok) {
        snprintf(s_status.status, sizeof(s_status.status), "SD: OK");
        ESP_LOGI(TAG, "smoke test passed");
    } else {
        snprintf(s_status.status, sizeof(s_status.status), "SD: mismatch");
        ESP_LOGW(TAG, "unexpected content: '%s'", line);
    }

    if (out) {
        *out = s_status;
    }
    return s_status.smoke_ok ? ESP_OK : ESP_FAIL;
}
