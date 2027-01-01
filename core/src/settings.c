#define _POSIX_C_SOURCE 200809L /* fileno, fchmod */
#include "e200/settings.h"
#include "e200/fx.h"
#include "e200/datefmt.h"
#include "e200/tzones.h"

#include "e200/hidkbd.h"
#include "e200/safefile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef ESP_PLATFORM
#include <sys/stat.h>
#endif

#define LINE_MAX_LEN 1024

void e200_settings_defaults(e200_settings *s)
{
    memset(s, 0, sizeof *s);
    strcpy(s->model, E200_DEFAULT_MODEL);
    strcpy(s->tts_url, E200_DEFAULT_TTS_URL);
    strcpy(s->tts_model, E200_DEFAULT_TTS_MODEL);
    strcpy(s->tts_voice, E200_DEFAULT_TTS_VOICE);
    strcpy(s->api_url, E200_DEFAULT_API_URL);
    snprintf(s->fx_url, sizeof s->fx_url, "%s", E200_FX_DEFAULT_URL);
    strcpy(s->reasoning, "none");
    s->complete = true;
    s->complete_links = true;
    s->complete_delay_ms = 400;
    strcpy(s->keyboard, "us");
    strcpy(s->tailnet_name, "esp200");
    s->tailnet_test_every = 10;
    strcpy(s->date_format, "YYYY-MM-DD");
    s->screen_off_s = 60;
    s->standby_min = 15;
}

/* A whole number from lo to hi. */
static bool set_int(int *out, const char *value, long lo, long hi)
{
    char *end = NULL;
    long v = strtol(value, &end, 10);
    if (end == value || *end != '\0' || v < lo || v > hi) return false;
    *out = (int)v;
    return true;
}

/* Which owner's line a key names, or -1. */
static int owner_index(const char *key)
{
    static const char *const names[E200_OWNER_LINES] = {"E200_OWNER_NAME", "E200_OWNER_CONTACT",
                                                       "E200_OWNER_NOTE"};
    for (int i = 0; i < E200_OWNER_LINES; i++)
        if (strcmp(key, names[i]) == 0) return i;
    return -1;
}

/* A host name or address and a port, "host:port". */
static bool is_host_port(const char *value)
{
    const char *colon = strrchr(value, ':');
    if (!colon || colon == value || strchr(value, ' ')) return false;
    char *end = NULL;
    long port = strtol(colon + 1, &end, 10);
    return end != colon + 1 && *end == '\0' && port > 0 && port < 65536;
}

/* on, 1 or true sets *b, off, 0 or false clears it. */
static bool set_switch(bool *b, const char *value)
{
    if (strcmp(value, "on") == 0 || strcmp(value, "1") == 0 || strcmp(value, "true") == 0)
        *b = true;
    else if (strcmp(value, "off") == 0 || strcmp(value, "0") == 0 || strcmp(value, "false") == 0)
        *b = false;
    else
        return false;
    return true;
}

static bool set_text(char *dst, size_t cap, const char *value)
{
    size_t n = strlen(value);
    if (n >= cap) return false;
    memcpy(dst, value, n + 1);
    return true;
}

static bool is_word(const char *value, const char *a, const char *b, const char *c)
{
    return strcmp(value, a) == 0 || strcmp(value, b) == 0 || strcmp(value, c) == 0;
}

/* Which Wi-Fi network a key names: `base` is the first (0), `base`_2 the
 * second and so on; -1 for any other key. */
static int wifi_index(const char *key, const char *base)
{
    size_t n = strlen(base);
    if (strncmp(key, base, n) != 0) return -1;
    if (key[n] == '\0') return 0;
    if (key[n] == '_' && key[n + 1] >= '2' && key[n + 1] < '1' + E200_WIFI_MAX &&
        key[n + 2] == '\0')
        return key[n + 1] - '1';
    return -1;
}

bool e200_settings_set(e200_settings *s, const char *key, const char *value)
{
    if (strcmp(key, "OPENROUTER_API_KEY") == 0)
        return set_text(s->api_key, sizeof s->api_key, value);
    if (strcmp(key, "E200_TTS_URL") == 0)
        return value[0] && set_text(s->tts_url, sizeof s->tts_url, value);
    if (strcmp(key, "E200_TTS_MODEL") == 0)
        return value[0] && set_text(s->tts_model, sizeof s->tts_model, value);
    if (strcmp(key, "E200_TTS_VOICE") == 0)
        return value[0] && set_text(s->tts_voice, sizeof s->tts_voice, value);
    if (strcmp(key, "E200_MODEL") == 0)
        return value[0] && set_text(s->model, sizeof s->model, value);
    if (strcmp(key, "E200_API_URL") == 0)
        return value[0] && set_text(s->api_url, sizeof s->api_url, value);
    if (strcmp(key, "E200_FX_URL") == 0)
        return value[0] && set_text(s->fx_url, sizeof s->fx_url, value);
    if (strcmp(key, "E200_REASONING") == 0)
        return value[0] && set_text(s->reasoning, sizeof s->reasoning, value);
    if (strcmp(key, "E200_SSH_HOST") == 0) return set_text(s->ssh_host, sizeof s->ssh_host, value);
    if (strcmp(key, "E200_SSH_KEY") == 0) return set_text(s->ssh_key, sizeof s->ssh_key, value);
    if (strcmp(key, "E200_TZ") == 0)
        return (!value[0] || e200_tz_valid(value)) && set_text(s->tz, sizeof s->tz, value);
    if (strcmp(key, "E200_HUB_URL") == 0) return set_text(s->hub_url, sizeof s->hub_url, value);
    if (strcmp(key, "E200_HUB_KEY") == 0) return set_text(s->hub_key, sizeof s->hub_key, value);
    if (strcmp(key, "E200_DEVICE") == 0)
        return value[0] && set_text(s->device, sizeof s->device, value);
    int net = wifi_index(key, "E200_WIFI_SSID");
    if (net >= 0)
        return value[0] && set_text(s->wifi[net].ssid, sizeof s->wifi[net].ssid, value);
    net = wifi_index(key, "E200_WIFI_PASSWORD");
    if (net >= 0) {
        size_t n = strlen(value);
        /* WPA takes a passphrase of 8 to 63 characters, or the key itself
         * as 64 hex digits. */
        if (n == 64) {
            for (size_t i = 0; i < n; i++)
                if (!strchr("0123456789abcdefABCDEF", value[i])) return false;
        } else if (n != 0 && (n < 8 || n > 63)) {
            return false;
        }
        return set_text(s->wifi[net].password, sizeof s->wifi[net].password, value);
    }
    if (strcmp(key, "E200_KEYBOARD") == 0) {
        e200_hid_layout layout;
        return e200_hid_layout_parse(value, &layout) &&
               set_text(s->keyboard, sizeof s->keyboard, value);
    }
    if (strcmp(key, "E200_KEYBOARD_SOURCE") == 0) {
        if (value[0] && !is_word(value, "i2c", "ble", "none") && strcmp(value, "any") != 0)
            return false;
        return set_text(s->keyboard_source, sizeof s->keyboard_source, value);
    }
    if (strcmp(key, "E200_COMPLETE") == 0) return set_switch(&s->complete, value);
    if (strcmp(key, "E200_COMPLETE_LINKS") == 0) return set_switch(&s->complete_links, value);
    if (strcmp(key, "E200_TAILNET") == 0) return set_switch(&s->tailnet, value);
    if (strcmp(key, "E200_TAILNET_AUTH_KEY") == 0)
        return set_text(s->tailnet_auth_key, sizeof s->tailnet_auth_key, value);
    if (strcmp(key, "E200_TAILNET_NAME") == 0) {
        /* A DNS label: letters, digits and hyphens. */
        if (!value[0] || value[0] == '-') return false;
        for (const char *p = value; *p; p++)
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                  (*p >= '0' && *p <= '9') || *p == '-'))
                return false;
        return set_text(s->tailnet_name, sizeof s->tailnet_name, value);
    }
    if (strcmp(key, "E200_TAILNET_TEST") == 0) {
        if (value[0] && !is_host_port(value)) return false;
        return set_text(s->tailnet_test, sizeof s->tailnet_test, value);
    }
    if (strcmp(key, "E200_TAILNET_TEST_EVERY") == 0) {
        char *end = NULL;
        long v = strtol(value, &end, 10);
        if (end == value || *end != '\0' || v < 1 || v > 3600) return false;
        s->tailnet_test_every = (int)v;
        return true;
    }
    if (strcmp(key, "E200_TAILNET_TEST_RELAY") == 0)
        return set_switch(&s->tailnet_test_relay, value);
    if (strcmp(key, "E200_COMPLETE_DELAY_MS") == 0) {
        char *end = NULL;
        long v = strtol(value, &end, 10);
        if (end == value || *end != '\0' || v < 0 || v > 60000) return false;
        s->complete_delay_ms = (int)v;
        return true;
    }
    if (strcmp(key, "E200_DATE_FORMAT") == 0) {
        e200_date_style style;
        if (!e200_datefmt_parse_style(value, &style)) return false;
        return set_text(s->date_format, sizeof s->date_format, e200_datefmt_name(style));
    }
    if (strcmp(key, "E200_TIME_FORMAT") == 0) {
        if (strcmp(value, "24h") == 0 || strcmp(value, "24") == 0)
            s->clock_12h = false;
        else if (strcmp(value, "12h") == 0 || strcmp(value, "12") == 0)
            s->clock_12h = true;
        else
            return false;
        return true;
    }
    if (strcmp(key, "E200_SCREEN_OFF") == 0) return set_int(&s->screen_off_s, value, 0, 3600);
    if (strcmp(key, "E200_FONT_SMOOTH") == 0) return set_switch(&s->font_smooth, value);
    if (strcmp(key, "E200_INK") == 0) {
        if (strcmp(value, "crisp") == 0) s->ink_soft = false;
        else if (strcmp(value, "soft") == 0) s->ink_soft = true;
        else return false;
        return true;
    }
    if (strcmp(key, "E200_ROTATION") == 0) {
        if (strcmp(value, "0") == 0) s->rotation = 0;
        else if (strcmp(value, "180") == 0) s->rotation = 180;
        else return false;
        return true;
    }
    if (strcmp(key, "E200_STANDBY") == 0) return set_int(&s->standby_min, value, 0, 1440);
    if (strcmp(key, "E200_LOCK_AFTER") == 0) return set_int(&s->lock_after_min, value, 0, 1440);
    if (strcmp(key, "E200_PASSWORD") == 0) {
        /* What any keyboard types the same in either layout: printable
         * ASCII, no blanks at the ends (the loader trims them). */
        for (const char *p = value; *p; p++)
            if ((unsigned char)*p < 0x20 || (unsigned char)*p > 0x7E) return false;
        return set_text(s->password, sizeof s->password, value);
    }
    int owner = owner_index(key);
    if (owner >= 0) return set_text(s->owner[owner], sizeof s->owner[owner], value);
    if (strcmp(key, "E200_WRAP_COLUMN") == 0) {
        char *end = NULL;
        long v = strtol(value, &end, 10);
        if (end == value || *end != '\0' || v < 0 || v > E200_WRAP_COLUMN_MAX) return false;
        s->wrap_column = (int)v;
        return true;
    }
    return false;
}

static bool is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Cut blanks from both ends in place and return the new start. */
static char *trim(char *s)
{
    while (is_blank(*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && is_blank(s[n - 1])) n--;
    s[n] = '\0';
    return s;
}

bool e200_settings_load(e200_settings *s, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[LINE_MAX_LEN];
    while (fgets(line, sizeof line, f)) {
        if (!strchr(line, '\n') && !feof(f)) {
            /* Too long to be a setting: skip the rest of the line. */
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {}
            continue;
        }
        char *key = trim(line);
        if (*key == '\0' || *key == '#') continue;
        if (strncmp(key, "export ", 7) == 0) key = trim(key + 7);
        char *eq = strchr(key, '=');
        if (!eq) continue;
        *eq = '\0';
        key = trim(key);
        char *value = trim(eq + 1);
        size_t n = strlen(value);
        if (n >= 2 && (value[0] == '"' || value[0] == '\'') && value[n - 1] == value[0]) {
            value[n - 1] = '\0';
            value++;
        }
        e200_settings_set(s, key, value);
    }
    fclose(f);
    return true;
}

void e200_settings_read(e200_settings *s, const char *path)
{
    e200_settings_defaults(s);
    if (path) e200_settings_load(s, path);
    const char *key = getenv("OPENROUTER_API_KEY");
    if (key && *key) e200_settings_set(s, "OPENROUTER_API_KEY", key);
}

/* ---- Writing changes ------------------------------------------------------ */

/* Clear memory that held keys, in a way the compiler keeps. */
static void wipe(void *p, size_t n)
{
    volatile unsigned char *v = p;
    while (n--) *v++ = 0;
}

/* The whole file in a buffer of its own (empty when it does not exist), or
 * NULL when it cannot be read or is too big. */
static char *read_all(const char *path, size_t *len)
{
    char *buf = malloc(E200_SETTINGS_FILE_MAX + 1);
    if (!buf) return NULL;
    *len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        buf[0] = '\0';
        return buf;
    }
    *len = fread(buf, 1, E200_SETTINGS_FILE_MAX + 1, f);
    bool bad = ferror(f) || *len > E200_SETTINGS_FILE_MAX;
    fclose(f);
    if (bad) {
        wipe(buf, E200_SETTINGS_FILE_MAX + 1);
        free(buf);
        return NULL;
    }
    buf[*len] = '\0';
    return buf;
}

/* The key a line sets, as loading reads it: its start and length, after
 * blanks and an `export ` prefix. False for a comment, a blank line or a
 * line without '='. *exported tells whether the prefix was there. */
static bool line_key(const char *line, size_t n, size_t *at, size_t *klen, bool *exported)
{
    size_t i = 0;
    while (i < n && is_blank(line[i])) i++;
    if (i == n || line[i] == '#') return false;
    *exported = n - i > 7 && strncmp(line + i, "export ", 7) == 0;
    if (*exported) {
        i += 7;
        while (i < n && is_blank(line[i])) i++;
    }
    const char *eq = memchr(line + i, '=', n - i);
    if (!eq) return false;
    size_t end = (size_t)(eq - line);
    while (end > i && is_blank(line[end - 1])) end--;
    *at = i;
    *klen = end - i;
    return true;
}

static int find_change(const e200_setting_change *ch, int n, const char *key, size_t klen)
{
    for (int k = 0; k < n; k++)
        if (strlen(ch[k].key) == klen && strncmp(ch[k].key, key, klen) == 0) return k;
    return -1;
}

/* A line setting `key` to `value`, quoted where loading would otherwise
 * change it. */
static bool put_setting(FILE *f, const char *key, const char *value, bool exported)
{
    size_t n = strlen(value);
    bool quote = n > 0 && (is_blank(value[0]) || is_blank(value[n - 1]));
    if (n >= 2 && (value[0] == '"' || value[0] == '\'') && value[n - 1] == value[0]) quote = true;
    return fprintf(f, "%s%s=%s%s%s\n", exported ? "export " : "", key, quote ? "\"" : "", value,
                   quote ? "\"" : "") > 0;
}

bool e200_settings_update(const char *path, const e200_setting_change *changes, int n)
{
    if (!path || n < 0) return false;
    for (int k = 0; k < n; k++)
        if (!changes[k].key[0] || strpbrk(changes[k].key, "=\r\n \t") ||
            (changes[k].value && strpbrk(changes[k].value, "\r\n")))
            return false;
    e200_safe_recover(path);
    size_t len;
    char *buf = read_all(path, &len);
    if (!buf) return false;
    unsigned char done[64] = {0};
    if (n > (int)sizeof done) {
        free(buf);
        return false;
    }

    FILE *f = e200_safe_begin(path);
    bool ok = f != NULL;
#ifndef ESP_PLATFORM
    /* The keys are in it: the user's alone, before anything is written. */
    if (ok && fchmod(fileno(f), S_IRUSR | S_IWUSR) != 0) ok = false;
#endif
    for (size_t pos = 0; ok && pos < len;) {
        const char *line = buf + pos;
        const char *nl = memchr(line, '\n', len - pos);
        size_t n_line = nl ? (size_t)(nl - line) : len - pos;
        size_t whole = nl ? n_line + 1 : n_line;
        size_t at, klen;
        bool exported;
        int k = line_key(line, n_line, &at, &klen, &exported) ? find_change(changes, n, line + at, klen)
                                                             : -1;
        if (k < 0) {
            if (fwrite(line, 1, whole, f) != whole) ok = false;
            if (ok && !nl && fputc('\n', f) == EOF) ok = false;
        } else if (!done[k]) {
            done[k] = 1;
            if (changes[k].value && !put_setting(f, changes[k].key, changes[k].value, exported))
                ok = false;
        }
        pos += whole;
    }
    for (int k = 0; ok && k < n; k++)
        if (!done[k] && changes[k].value && !put_setting(f, changes[k].key, changes[k].value, false))
            ok = false;
    wipe(buf, len);
    free(buf);
    return f ? e200_safe_finish(f, path, ok) : false;
}
