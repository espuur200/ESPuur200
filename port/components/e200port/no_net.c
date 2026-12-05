/* Stands in for hal_net.c on a board whose Wi-Fi is not brought up
 * (CONFIG_ESP200_NETWORK off): no network is configured, the status row shows
 * none. */
#include <string.h>

#include "esp_err.h"

#include "port.h"

esp_err_t port_net_start(void)
{
    return ESP_ERR_NOT_FOUND;
}

void port_net_pause(bool pause)
{
    (void)pause;
}

e200_net_state e200_hal_net_state(void)
{
    return E200_NET_DOWN;
}

void e200_hal_net_status(e200_net_status *out)
{
    memset(out, 0, sizeof *out);
    out->wifi = E200_WIFI_NONE;
}
