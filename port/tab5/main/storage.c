/* Storage: the microSD card is on SDMMC (DAT0-3 G39-G42, CLK G43, CMD G44) and
 * e200port's storage_sd.c mounts cards through an SPI slot, so for now this
 * board has no card: it answers "not supported" and the notes live in the
 * flash partition (storage_flash.c). The SDMMC mount is the next stage
 * (docs/tab5_port.md, stage 4). */
#include "esp_err.h"

#include "port.h"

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
