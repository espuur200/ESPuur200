/* Storage: the microSD card is on SDMMC slot 0 (DAT0-3 G39-G42, CLK G43,
 * CMD G44, the chip's own pins), its supply the on-chip LDO channel 4 at
 * 3.3 V (as in Espressif's BSP). e200port's storage_sd.c mounts through
 * port_sd_sdmmc; port_sd_slot (the SPI way) is not used here. */
#include "esp_err.h"
#include "esp_log.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"

#include "port.h"

static sd_pwr_ctrl_handle_t ldo;

esp_err_t port_sd_sdmmc(sdmmc_host_t *host, sdmmc_slot_config_t *slot)
{
    if (!ldo) {
        const sd_pwr_ctrl_ldo_config_t cfg = {.ldo_chan_id = 4};
        esp_err_t err = sd_pwr_ctrl_new_on_chip_ldo(&cfg, &ldo);
        if (err != ESP_OK) {
            ESP_LOGW("storage", "SD supply: %s", esp_err_to_name(err));
            return err;
        }
    }
    *host = (sdmmc_host_t)SDMMC_HOST_DEFAULT();
    host->slot = SDMMC_HOST_SLOT_0;
    host->max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    host->pwr_ctrl_handle = ldo;
    *slot = (sdmmc_slot_config_t){0};
    slot->cd = SDMMC_SLOT_NO_CD;
    slot->wp = SDMMC_SLOT_NO_WP;
    slot->cmd = GPIO_NUM_44;
    slot->clk = GPIO_NUM_43;
    slot->d0 = GPIO_NUM_39;
    slot->d1 = GPIO_NUM_40;
    slot->d2 = GPIO_NUM_41;
    slot->d3 = GPIO_NUM_42;
    slot->width = 4;
    return ESP_OK;
}

esp_err_t port_sd_slot(int *host_id, int *gpio_cs, int *max_khz)
{
    (void)host_id;
    (void)gpio_cs;
    (void)max_khz;
    return ESP_ERR_NOT_SUPPORTED;
}

void port_sd_mount_failed(void)
{
}
