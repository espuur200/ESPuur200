/* PNG files of the framebuffer, for the desktop build only: the
 * simulator's screenshots and the render tests' golden images (stb, in
 * third_party/stb; ADR-0006, decision 4). */
#ifndef E200_SIM_PNG_H
#define E200_SIM_PNG_H

#include <stdint.h>

#include "e200/fb.h"

/* Write the framebuffer to path: a 2-bit framebuffer as a PNG of 2 bits a
 * pixel whose palette is the four shades' colours, an RGB565 one as 8-bit
 * RGB. Returns 0 on success. */
int e200_png_write(const e200_fb *fb, const char *path);

/* The framebuffer as 8-bit RGB, width * height * 3 bytes, as its PNG
 * decodes. */
void e200_png_fb_rgb(const e200_fb *fb, uint8_t *rgb);

/* Decode a PNG to 8-bit RGB. On success *rgb is malloc'd (width * height *
 * 3 bytes, the caller frees it) and 0 is returned. */
int e200_png_read_rgb(const char *path, int *width, int *height, uint8_t **rgb);

#endif
