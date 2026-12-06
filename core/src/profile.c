#include "e200/profile.h"

#include <stdlib.h>
#include <string.h>

#include "e200/fb.h"

/* Panels considered for the device, plus the development boards used to
 * try layouts. See docs/dev/software/Dev-Architecture-Overview.md. */
static const e200_display_profile profiles[] = {
    {"640x200", 640, 200, 16, 0},                        /* HP 200LX screen shape */
    {"640x480", 640, 480, 16, 0},                        /* reflective memory LCD */
    {"792x272", 792, 272, 16, E200_DISPLAY_SLOW_REFRESH}, /* wide e-paper strip */
    {"640x172", 640, 172, 14, 0},                        /* wide development board */
    {"400x300", 400, 300, 16, 0},                        /* reflective development board */
    {"800x480", 800, 480, 16, 0},                        /* 5 inch LCD board */
    {"320x240", 320, 240, 16, 0},                        /* CoreS3-SE, first port target */
    {"640x360", 640, 360, 16, 0},                        /* Tab5: 1280x720 drawn with doubled pixels */
};

size_t e200_profile_count(void)
{
    return sizeof profiles / sizeof profiles[0];
}

const e200_display_profile *e200_profile_at(size_t index)
{
    return index < e200_profile_count() ? &profiles[index] : NULL;
}

const e200_display_profile *e200_profile_find(const char *name)
{
    if (!name) return NULL;
    for (size_t i = 0; i < e200_profile_count(); i++)
        if (strcmp(profiles[i].name, name) == 0) return &profiles[i];
    return NULL;
}

bool e200_profile_parse(const char *spec, e200_display_profile *out)
{
    if (!spec || !out) return false;
    const e200_display_profile *known = e200_profile_find(spec);
    if (known) {
        *out = *known;
        return true;
    }
    char *end = NULL;
    long w = strtol(spec, &end, 10);
    if (end == spec || (*end != 'x' && *end != 'X')) return false;
    const char *hs = end + 1;
    long h = strtol(hs, &end, 10);
    if (end == hs || *end != '\0') return false;
    if (w < 1 || h < 1 || w > E200_FB_MAX_DIM || h > E200_FB_MAX_DIM) return false;
    out->name = "custom";
    out->width = (uint16_t)w;
    out->height = (uint16_t)h;
    out->default_font_px = 16;
    out->flags = 0;
    return true;
}
