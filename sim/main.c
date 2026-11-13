#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/app.h"
#include "e200/demo.h"
#include "e200/font.h"
#include "sim.h"

static void usage(const char *argv0)
{
    printf("Usage: %s [options] [FILE]\n"
           "\n"
           "Opens FILE in the editor. Without FILE, opens untitled.md in the\n"
           "storage root. A file that does not exist is created on first save.\n"
           "\n"
           "  --display NAME|WxH   panel to simulate (default 640x200)\n"
           "  --font 12|14|16      font size, overriding the panel's default\n"
           "  --scale N            window pixels per panel pixel, 1-8 (default 2)\n"
           "  --root DIR           vault folder: links, the file browser and the\n"
           "                       quick switcher work inside it (default .)\n"
           "  --demo               show the display demo instead of the editor\n"
           "  --screenshot OUT     write the first frame as a PBM image and exit;\n"
           "                       opens no window\n"
           "  --exit-after-ms N    quit after N milliseconds (for automated tests)\n"
           "  --list               list the built-in panels\n"
           "  --help               show this help\n"
           "\n"
           "Editor keys:\n"
           "  Arrows, PgUp, PgDn   move; hold Shift to select\n"
           "  Home, End            start and end of the paragraph\n"
           "  Ctrl+Home, Ctrl+End  start and end of the document\n"
           "  Ctrl+S or F2         save\n"
           "  Ctrl+Z, Ctrl+Y       undo, redo\n"
           "  Ctrl+X, C, V, A      cut, copy, paste, select all\n"
           "  F3                   change the font size\n"
           "  F4                   file browser (N or F2 there makes a new note)\n"
           "  Ctrl+O or F5         quick switcher: type part of a note's name\n"
           "  Ctrl+Enter or F6     follow the link under the cursor\n"
           "  Alt+Left or F7       back; Alt+Right goes forward again\n"
           "  Ctrl+Q or F8         quit\n"
           "\n"
           "Moving to another note saves the current one first.\n",
           argv0);
}

static void list_profiles(void)
{
    for (size_t i = 0; i < e200_profile_count(); i++) {
        const e200_display_profile *p = e200_profile_at(i);
        printf("%-10s %4ux%-4u  default font %u%s\n", p->name, (unsigned)p->width,
               (unsigned)p->height, (unsigned)p->default_font_px,
               (p->flags & E200_DISPLAY_SLOW_REFRESH) ? "  slow refresh" : "");
    }
}

static int screenshot(const sim_config *cfg, bool demo, const char *file, const char *out)
{
    static e200_app app;
    size_t need = e200_fb_storage_size(cfg->profile.width, cfg->profile.height);
    uint8_t *storage = malloc(need ? need : 1);
    e200_fb fb;
    if (!storage || e200_fb_init(&fb, storage, need, cfg->profile.width, cfg->profile.height)) {
        fprintf(stderr, "cannot create a %ux%u framebuffer\n", (unsigned)cfg->profile.width,
                (unsigned)cfg->profile.height);
        free(storage);
        return 1;
    }

    if (demo) {
        e200_demo_state st;
        e200_demo_state_init(&st, &cfg->profile);
        e200_demo_render(&fb, &cfg->profile, &st);
    } else {
        if (!e200_app_open(&app, &cfg->profile, cfg->root, file)) {
            fprintf(stderr, "%s: %s\n", file, app.msg);
            free(storage);
            return 1;
        }
        e200_app_render(&app, &fb);
        e200_app_close(&app);
    }

    FILE *f = fopen(out, "wb");
    int rc = 1;
    if (!f) {
        perror(out);
    } else {
        rc = e200_fb_write_pbm(&fb, f) == 0 ? 0 : 1;
        if (fclose(f) != 0) rc = 1;
        if (rc) fprintf(stderr, "failed to write %s\n", out);
    }
    free(storage);
    return rc;
}

/* Parse a whole decimal number. Returns false on anything else. */
static bool parse_int(const char *s, int *out)
{
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || v < -1000000 || v > 1000000) return false;
    *out = (int)v;
    return true;
}

int main(int argc, char **argv)
{
    sim_config cfg = {.scale = 2, .root = ".", .exit_after_ms = 0};
    const char *display = "640x200";
    const char *shot = NULL;
    const char *file = NULL;
    bool demo = false;
    int font_px = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else if (strcmp(a, "--list") == 0) {
            list_profiles();
            return 0;
        } else if (strcmp(a, "--demo") == 0) {
            demo = true;
        } else if (strcmp(a, "--display") == 0 && v) {
            display = v;
            i++;
        } else if (strcmp(a, "--font") == 0 && v) {
            if (!parse_int(v, &font_px) || !e200_font_by_px(font_px)) {
                fprintf(stderr, "--font must be 12, 14 or 16\n");
                return 2;
            }
            i++;
        } else if (strcmp(a, "--scale") == 0 && v) {
            if (!parse_int(v, &cfg.scale) || cfg.scale < 1 || cfg.scale > 8) {
                fprintf(stderr, "--scale must be between 1 and 8\n");
                return 2;
            }
            i++;
        } else if (strcmp(a, "--root") == 0 && v) {
            cfg.root = v;
            i++;
        } else if (strcmp(a, "--screenshot") == 0 && v) {
            shot = v;
            i++;
        } else if (strcmp(a, "--exit-after-ms") == 0 && v) {
            if (!parse_int(v, &cfg.exit_after_ms) || cfg.exit_after_ms < 1) {
                fprintf(stderr, "--exit-after-ms must be a positive number\n");
                return 2;
            }
            i++;
        } else if (a[0] != '-' && !file) {
            file = a;
        } else {
            fprintf(stderr, "unknown or incomplete option: %s\n\n", a);
            usage(argv[0]);
            return 2;
        }
    }

    if (!e200_profile_parse(display, &cfg.profile)) {
        fprintf(stderr, "unknown display '%s'; use --list or WIDTHxHEIGHT\n", display);
        return 2;
    }
    if (cfg.profile.width > 1024 || cfg.profile.height > 768) {
        fprintf(stderr, "display is larger than the supported 1024x768\n");
        return 2;
    }
    if (font_px) cfg.profile.default_font_px = (uint8_t)font_px;
    if (demo && file) {
        fprintf(stderr, "--demo does not take a file\n");
        return 2;
    }

    char fallback[1024];
    if (!demo && !file) {
        int n = snprintf(fallback, sizeof fallback, "%s/untitled.md", cfg.root);
        if (n < 0 || (size_t)n >= sizeof fallback) {
            fprintf(stderr, "--root is too long\n");
            return 2;
        }
        file = fallback;
    }

    if (shot) return screenshot(&cfg, demo, file, shot);

    if (!sim_init(&cfg)) {
        sim_shutdown();
        return 1;
    }
    int rc = demo ? e200_demo_run() : e200_app_run(file);
    sim_shutdown();
    return rc;
}
