#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/app.h"
#include "e200/demo.h"
#include "e200/font.h"
#include "e200/utf8.h"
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
           "  --keys SCRIPT        with --screenshot: press these keys first, then\n"
           "                       write the frame that results. SCRIPT is words\n"
           "                       separated by spaces:\n"
           "                         F4, Enter, PgDn...   a key, named as in --help\n"
           "                         Ctrl+S, Shift+Down   a key with modifiers\n"
           "                         a, Space             one character\n"
           "                         \"some text\"          a run of characters\n"
           "                         Down*5               the same key five times\n"
           "                       The keys act for real: saving writes the file.\n"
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

/* ---- Key scripts for --keys ------------------------------------------- */

typedef struct {
    e200_key_event *items;
    size_t count, cap;
} key_list;

static bool key_list_add(key_list *l, e200_key_event ev, long times)
{
    for (long i = 0; i < times; i++) {
        if (l->count == l->cap) {
            size_t cap = l->cap ? l->cap * 2 : 64;
            e200_key_event *items = realloc(l->items, cap * sizeof *items);
            if (!items) return false;
            l->items = items;
            l->cap = cap;
        }
        l->items[l->count++] = ev;
    }
    return true;
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* True if the n bytes at s are `word`, ignoring ASCII letter case. */
static bool word_is(const char *s, size_t n, const char *word)
{
    if (strlen(word) != n) return false;
    for (size_t i = 0; i < n; i++)
        if (lower(s[i]) != lower(word[i])) return false;
    return true;
}

static e200_key key_by_name(const char *s, size_t n)
{
    static const struct {
        const char *name;
        e200_key key;
    } aliases[] = {
        {"Return", E200_KEY_ENTER},      {"Escape", E200_KEY_ESC},
        {"Del", E200_KEY_DELETE},        {"Ins", E200_KEY_INSERT},
        {"PageUp", E200_KEY_PAGE_UP},    {"PageDown", E200_KEY_PAGE_DOWN},
    };
    for (int k = E200_KEY_ENTER; k <= E200_KEY_F10; k++)
        if (word_is(s, n, e200_key_name((e200_key)k))) return (e200_key)k;
    for (size_t i = 0; i < sizeof aliases / sizeof aliases[0]; i++)
        if (word_is(s, n, aliases[i].name)) return aliases[i].key;
    return E200_KEY_NONE;
}

/* Parse one word of a key script, such as "Ctrl+S", "F4" or "Down*5". */
static bool parse_key_word(const char *s, size_t n, key_list *out)
{
    static const struct {
        const char *name;
        uint8_t mod;
    } mods[] = {{"Shift", E200_MOD_SHIFT}, {"Ctrl", E200_MOD_CTRL},
                {"Alt", E200_MOD_ALT},     {"Fn", E200_MOD_FN}};

    /* A trailing *N repeats the key. A lone "*" is the character itself. */
    long times = 1;
    size_t digits = 0;
    while (digits < n && s[n - 1 - digits] >= '0' && s[n - 1 - digits] <= '9') digits++;
    if (digits > 0 && digits <= 4 && n >= digits + 2 && s[n - 1 - digits] == '*') {
        times = strtol(s + n - digits, NULL, 10);
        n -= digits + 1;
    }

    e200_key_event ev = {E200_KEY_NONE, 0, 0};
    for (bool found = true; found;) {
        found = false;
        for (size_t i = 0; i < sizeof mods / sizeof mods[0]; i++) {
            size_t len = strlen(mods[i].name);
            if (n > len + 1 && s[len] == '+' && word_is(s, len, mods[i].name)) {
                ev.mods |= mods[i].mod;
                s += len + 1;
                n -= len + 1;
                found = true;
                break;
            }
        }
    }

    ev.key = key_by_name(s, n);
    if (ev.key == E200_KEY_NONE) {
        const char *p = s;
        uint32_t cp = word_is(s, n, "Space") ? ' ' : e200_utf8_next(&p, s + n);
        if (cp == ' ') p = s + n;
        if (p != s + n || cp < 0x20 || cp == E200_REPLACEMENT_CHAR) return false;
        /* The simulator reports Ctrl and Alt chords in lower case. */
        if ((ev.mods & (E200_MOD_CTRL | E200_MOD_ALT)) && cp < 0x80) cp = (uint32_t)lower((char)cp);
        ev.key = E200_KEY_CHAR;
        ev.ch = cp;
    }
    return key_list_add(out, ev, times);
}

/* Parse a whole key script. Prints a message and returns false on error. */
static bool parse_keys(const char *script, key_list *out)
{
    const char *p = script;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\n') p++;
        if (!*p) return true;

        if (*p == '"') {
            const char *end = strchr(p + 1, '"');
            if (!end) {
                fprintf(stderr, "--keys: missing closing quote\n");
                return false;
            }
            for (const char *t = p + 1; t < end;) {
                uint32_t cp = e200_utf8_next(&t, end);
                if (cp < 0x20 || cp == E200_REPLACEMENT_CHAR) {
                    fprintf(stderr, "--keys: quoted text must be printable UTF-8\n");
                    return false;
                }
                if (!key_list_add(out, (e200_key_event){E200_KEY_CHAR, cp, 0}, 1)) return false;
            }
            p = end + 1;
            continue;
        }

        size_t n = strcspn(p, " \t\n");
        if (!parse_key_word(p, n, out)) {
            fprintf(stderr, "--keys: cannot understand '%.*s'\n", (int)n, p);
            return false;
        }
        p += n;
    }
}

static int screenshot(const sim_config *cfg, bool demo, const char *file, const char *out,
                      const key_list *keys)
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
        size_t done = 0;
        while (done < keys->count && e200_demo_handle_key(&st, &keys->items[done])) done++;
        if (done < keys->count)
            fprintf(stderr, "note: the demo quit at key %zu of %zu\n", done + 1, keys->count);
        e200_demo_render(&fb, &cfg->profile, &st);
    } else {
        if (!e200_app_open(&app, &cfg->profile, cfg->root, file)) {
            fprintf(stderr, "%s: %s\n", file, app.msg);
            free(storage);
            return 1;
        }
        size_t done = 0;
        while (done < keys->count && e200_app_handle_key(&app, &keys->items[done])) done++;
        if (done < keys->count)
            fprintf(stderr, "note: the editor quit at key %zu of %zu\n", done + 1, keys->count);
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
    const char *script = NULL;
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
        } else if (strcmp(a, "--keys") == 0 && v) {
            script = v;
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

    if (script && !shot) {
        fprintf(stderr, "--keys needs --screenshot\n");
        return 2;
    }
    if (shot) {
        key_list keys = {0};
        if (script && !parse_keys(script, &keys)) {
            free(keys.items);
            return 2;
        }
        int rc = screenshot(&cfg, demo, file, shot, &keys);
        free(keys.items);
        return rc;
    }

    if (!sim_init(&cfg)) {
        sim_shutdown();
        return 1;
    }
    int rc = demo ? e200_demo_run() : e200_app_run(file);
    sim_shutdown();
    return rc;
}
