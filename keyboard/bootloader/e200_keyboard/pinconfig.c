/* What the bootloader says of itself in flash (CF2), in the form all its
 * boards have. */
#include "boards.h"
#include "uf2/configkeys.h"

__attribute__((used, section(".bootloaderConfig")))
const uint32_t bootloaderConfig[] = {
  CFG_MAGIC0, CFG_MAGIC1,
  5, 100,                                       /* entries used, and room for */
  204, 0x100000,                                /* FLASH_BYTES */
  205, 0x40000,                                 /* RAM_BYTES */
  208, (USB_DESC_VID << 16) | USB_DESC_UF2_PID, /* BOOTLOADER_BOARD_ID */
  209, 0xada52840,                              /* UF2_FAMILY */
  210, 0x20,                                    /* PINS_PORT_SIZE */
  0, 0, 0, 0, 0, 0, 0, 0
};
