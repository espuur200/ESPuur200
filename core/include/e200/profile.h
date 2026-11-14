/* Display profiles. One profile describes one panel; the UI derives its
 * cell grid from the profile and the chosen font. */
#ifndef E200_PROFILE_H
#define E200_PROFILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The panel refreshes slowly (e-paper). Drivers may batch updates and the
 * UI should avoid blinking or animation. */
#define E200_DISPLAY_SLOW_REFRESH 0x01u

typedef struct {
    const char *name;
    uint16_t width, height; /* pixels */
    uint8_t default_font_px; /* 8, 10, 12, 14 or 16 */
    uint32_t flags;
} e200_display_profile;

size_t e200_profile_count(void);
const e200_display_profile *e200_profile_at(size_t index);

/* Look up a built-in profile by name, or NULL. */
const e200_display_profile *e200_profile_find(const char *name);

/* Resolve a profile from a built-in name or a "WIDTHxHEIGHT" string. A
 * custom size gets a 16-pixel default font and no flags. Returns false if
 * the string is neither, or if the size is out of range. */
bool e200_profile_parse(const char *spec, e200_display_profile *out);

#ifdef __cplusplus
}
#endif

#endif
