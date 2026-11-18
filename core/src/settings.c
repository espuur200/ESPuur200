#include "e200/settings.h"

#include "e200/hidkbd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_MAX_LEN 1024

void e200_settings_defaults(e200_settings *s)
{
    memset(s, 0, sizeof *s);
    strcpy(s->model, E200_DEFAULT_MODEL);
    strcpy(s->api_url, E200_DEFAULT_API_URL);
    strcpy(s->reasoning, "none");
    s->complete = true;
    s->complete_delay_ms = 400;
    strcpy(s->keyboard, "us");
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
    if (strcmp(key, "E200_MODEL") == 0)
        return value[0] && set_text(s->model, sizeof s->model, value);
    if (strcmp(key, "E200_API_URL") == 0)
        return value[0] && set_text(s->api_url, sizeof s->api_url, value);
    if (strcmp(key, "E200_REASONING") == 0)
        return value[0] && set_text(s->reasoning, sizeof s->reasoning, value);
    if (strcmp(key, "E200_SSH_HOST") == 0) return set_text(s->ssh_host, sizeof s->ssh_host, value);
    if (strcmp(key, "E200_SSH_KEY") == 0) return set_text(s->ssh_key, sizeof s->ssh_key, value);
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
    if (strcmp(key, "E200_COMPLETE") == 0) {
        if (is_word(value, "on", "1", "true"))
            s->complete = true;
        else if (is_word(value, "off", "0", "false"))
            s->complete = false;
        else
            return false;
        return true;
    }
    if (strcmp(key, "E200_COMPLETE_DELAY_MS") == 0) {
        char *end = NULL;
        long v = strtol(value, &end, 10);
        if (end == value || *end != '\0' || v < 0 || v > 60000) return false;
        s->complete_delay_ms = (int)v;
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
