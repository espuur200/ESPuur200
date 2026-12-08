#include "png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* stb's code, with the desktop warnings it was not written for left out. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"
#pragma GCC diagnostic pop

void e200_png_fb_rgb(const e200_fb *fb, uint8_t *rgb)
{
    for (int y = 0; y < fb->height; y++)
        for (int x = 0; x < fb->width; x++) {
            e200_color c = e200_fb_get_pixel(fb, x, y);
            uint8_t *p = rgb + ((size_t)y * fb->width + (size_t)x) * 3;
            p[0] = (uint8_t)(c >> 16);
            p[1] = (uint8_t)(c >> 8);
            p[2] = (uint8_t)c;
        }
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* One chunk: length, type, data and the CRC of type and data. */
static int put_chunk(FILE *f, const char *type, const uint8_t *data, size_t len)
{
    uint8_t *buf = malloc(len + 12);
    if (!buf) return -1;
    put32(buf, (uint32_t)len);
    memcpy(buf + 4, type, 4);
    if (len) memcpy(buf + 8, data, len);
    put32(buf + 8 + len, stbiw__crc32(buf + 4, (int)len + 4));
    int ok = fwrite(buf, 1, len + 12, f) == len + 12;
    free(buf);
    return ok ? 0 : -1;
}

/* A palette PNG of 2 bits a pixel, which stb does not write: its pixels
 * are the shades, the palette their colours. */
static int write_grey2(const e200_fb *fb, FILE *f)
{
    size_t row = 1 + ((size_t)fb->width * 2 + 7) / 8; /* the filter byte (none), then pixels */
    size_t len = row * fb->height;
    uint8_t *raw = calloc(1, len);
    if (!raw) return -1;
    for (int y = 0; y < fb->height; y++) {
        uint8_t *r = raw + (size_t)y * row + 1;
        for (int x = 0; x < fb->width; x++)
            r[x >> 2] |= (uint8_t)(e200_fb_get_shade(fb, x, y) << (6 - 2 * (x & 3)));
    }
    int zlen = 0;
    uint8_t *z = stbi_zlib_compress(raw, (int)len, &zlen, 8);
    free(raw);
    if (!z) return -1;

    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    uint8_t ihdr[13];
    put32(ihdr, fb->width);
    put32(ihdr + 4, fb->height);
    ihdr[8] = 2;  /* bits a pixel */
    ihdr[9] = 3;  /* palette */
    ihdr[10] = ihdr[11] = ihdr[12] = 0;
    uint8_t plte[12];
    for (int s = 0; s < 4; s++) {
        e200_color c = e200_shade_color(s);
        plte[3 * s] = (uint8_t)(c >> 16);
        plte[3 * s + 1] = (uint8_t)(c >> 8);
        plte[3 * s + 2] = (uint8_t)c;
    }
    int rc = fwrite(sig, 1, sizeof sig, f) == sizeof sig ? 0 : -1;
    if (rc == 0) rc = put_chunk(f, "IHDR", ihdr, sizeof ihdr);
    if (rc == 0) rc = put_chunk(f, "PLTE", plte, sizeof plte);
    if (rc == 0) rc = put_chunk(f, "IDAT", z, (size_t)zlen);
    if (rc == 0) rc = put_chunk(f, "IEND", NULL, 0);
    STBIW_FREE(z);
    return rc;
}

static void write_to_file(void *ctx, void *data, int size)
{
    FILE *f = ctx;
    if (fwrite(data, 1, (size_t)size, f) != (size_t)size) {
        /* ferror(f) reports it when the file is closed */
    }
}

int e200_png_write(const e200_fb *fb, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int rc = -1;
    if (fb->format == E200_FB_FORMAT_GREY2) {
        rc = write_grey2(fb, f);
    } else {
        uint8_t *rgb = malloc((size_t)fb->width * fb->height * 3);
        if (rgb) {
            e200_png_fb_rgb(fb, rgb);
            rc = stbi_write_png_to_func(write_to_file, f, fb->width, fb->height, 3, rgb,
                                        fb->width * 3)
                     ? 0
                     : -1;
            free(rgb);
        }
    }
    if (ferror(f)) rc = -1;
    if (fclose(f) != 0) rc = -1;
    return rc;
}

int e200_png_read_rgb(const char *path, int *width, int *height, uint8_t **rgb)
{
    int n = 0;
    uint8_t *p = stbi_load(path, width, height, &n, 3);
    if (!p) return -1;
    /* Handed back to be freed with free(): stb allocates with malloc. */
    *rgb = p;
    return 0;
}
