/* Settings: KEY=value lines in a text file, in the form of a .env file.
 *
 *   # a comment
 *   OPENROUTER_API_KEY=sk-or-...
 *   E200_MODEL=openai/gpt-6-luna
 *   E200_WIFI_SSID=home
 *
 * The file is kept apart from the notes, because it holds the API key and
 * the vault is synced to other machines. The key must never be logged or
 * drawn in full. */
#ifndef E200_SETTINGS_H
#define E200_SETTINGS_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define E200_SETTING_MAX 256

/* Wi-Fi networks a device may join, in order of preference. */
#define E200_WIFI_MAX 4

/* The widest right margin the settings and the Margins dialog take. */
#define E200_WRAP_COLUMN_MAX 250

/* The lock's password: printable ASCII, 1 to 63 characters. */
#define E200_PASSWORD_MAX 64

/* The owner's card: a name, a way to reach them and a note. */
#define E200_OWNER_LINES 3
#define E200_OWNER_MAX 64

#define E200_DEFAULT_MODEL   "openai/gpt-6-luna"
#define E200_DEFAULT_TTS_URL   "https://openrouter.ai/api/v1/audio/speech"
#define E200_DEFAULT_TTS_MODEL "google/gemini-3.8-flash-lite-tts"
#define E200_DEFAULT_TTS_VOICE "Kore"
#define E200_DEFAULT_API_URL "https://openrouter.ai/api/v1/chat/completions"

typedef struct {
    char api_key[E200_SETTING_MAX];  /* OPENROUTER_API_KEY; empty when not set */
    char model[E200_SETTING_MAX];    /* E200_MODEL */
    char tts_url[E200_SETTING_MAX];  /* E200_TTS_URL: reading aloud (speech.h) */
    char tts_model[E200_SETTING_MAX]; /* E200_TTS_MODEL */
    char tts_voice[64];              /* E200_TTS_VOICE, one of the model's */
    char api_url[E200_SETTING_MAX];  /* E200_API_URL: the chat completions endpoint */
    char fx_url[E200_SETTING_MAX];   /* E200_FX_URL: currency rates (fx.h); "off" for none */
    char reasoning[16];              /* E200_REASONING: effort asked of the model,
                                        or "off" to leave the field out */
    bool complete;                   /* E200_COMPLETE=on|off */
    bool complete_links;             /* E200_COMPLETE_LINKS=on|off: linked notes in the request */
    int complete_delay_ms;           /* E200_COMPLETE_DELAY_MS: pause before asking */
    int wrap_column;                 /* E200_WRAP_COLUMN: the editor's right margin in
                                        cells, 0 for the window's width */
    char ssh_host[E200_SETTING_MAX]; /* E200_SSH_HOST: user@host[:port] offered first */
    char ssh_key[E200_SETTING_MAX];  /* E200_SSH_KEY: private key file to log in with */
    char tz[64];                     /* E200_TZ: the time zone, as POSIX's TZ */
    /* The Wi-Fi networks a device may join, the first preferred: wifi[0]
     * is E200_WIFI_SSID and E200_WIFI_PASSWORD, wifi[1] E200_WIFI_SSID_2
     * and E200_WIFI_PASSWORD_2, and so on to _4. A network with an empty
     * SSID is not set. The core does not use them; a target with Wi-Fi
     * reads them from the same file. Passwords must never be logged or
     * drawn, and SSIDs are kept out of logs too. */
    struct {
        char ssid[33];               /* 1 to 32 bytes */
        char password[65];           /* empty for an open network, else 8 to 63
                                        characters or 64 hex digits */
    } wifi[E200_WIFI_MAX];
    /* The layout of a USB or Bluetooth keyboard ("us" or "jis"), for a
     * target that reads such keyboards (see hidkbd.h). */
    char keyboard[8];                /* E200_KEYBOARD */
    /* Which keyboard a target starts: "i2c" (a keyboard controller), "ble"
     * (a Bluetooth keyboard), "any" (every source it has, for whichever
     * keyboard is there) or "none" (the serial console only); empty when
     * not set, for the target's own default. */
    char keyboard_source[8];         /* E200_KEYBOARD_SOURCE */
    /* Joining the tailnet, for a target that can (the CoreS3-SE port with
     * CONFIG_ESP200_TAILNET, step 13i). Off unless set. With no auth key
     * the target asks for an interactive login and logs its URL; once
     * joined, the device keeps its own keys and needs neither again. The
     * key must never be logged or drawn. */
    bool tailnet;                    /* E200_TAILNET=on|off */
    char tailnet_auth_key[E200_SETTING_MAX]; /* E200_TAILNET_AUTH_KEY: tskey-auth-... */
    char tailnet_name[64];           /* E200_TAILNET_NAME: the device's name there */
    /* A tailnet service the target checks it can reach, as host:port
     * (a peer's name or 100.x.y.z address); empty for none. */
    char tailnet_test[E200_SETTING_MAX]; /* E200_TAILNET_TEST */
    int tailnet_test_every;          /* E200_TAILNET_TEST_EVERY: seconds between checks */
    /* For bench checks of the relay: the target uses DERP only, never a
     * direct path, so peers reached directly otherwise go through it. */
    bool tailnet_test_relay;         /* E200_TAILNET_TEST_RELAY=on|off */
    /* The Hub that takes captures (capture.h, upload.h): its base URL,
     * such as http://hub.example:8200 (plain http inside the tailnet), and
     * the device's key for it. No Hub when the URL is empty: captures then
     * wait on the card. The key must never be logged or drawn. */
    char hub_url[E200_SETTING_MAX];  /* E200_HUB_URL */
    char hub_key[E200_SETTING_MAX];  /* E200_HUB_KEY */
    /* The device's name in what it records; the tailnet name by default. */
    char device[64];                 /* E200_DEVICE */
    /* How dates and times are shown and typed (datefmt.h). */
    char date_format[16];            /* E200_DATE_FORMAT: YYYY-MM-DD (the default),
                                        YYYY/MM/DD, DD/MM/YYYY, MM/DD/YYYY,
                                        DD.MM.YYYY or DD-MMM-YYYY */
    bool clock_12h;                  /* E200_TIME_FORMAT=24h|12h */
    /* Power, for a target that has these states (port/.../power.c): the
     * screen goes dark after screen_off_s seconds without a key, and the
     * device into deep standby after standby_min minutes; 0 for never. */
    int screen_off_s;                /* E200_SCREEN_OFF: 60 by default */
    int standby_min;                 /* E200_STANDBY: 15 by default */
    /* An e-paper panel's changes (hal.h, e200_hal_ink_style): crisp, the
     * default, or soft. Others ignore it. */
    bool ink_soft;                   /* E200_INK=crisp|soft */
    bool font_smooth;                /* E200_FONT_SMOOTH=on|off: the smoothed 16-dot font */
    /* The picture turned on the panel (hal.h, e200_hal_display_rotation),
     * in degrees: 0, the default, or 180. */
    int rotation;                    /* E200_ROTATION=0|180 */
    /* The lock (lock.h): with a password, it is asked for at every start
     * and after lock_after_min minutes without a key (0: only at start).
     * Kept in this file as it is, so it only keeps casual hands off. It
     * must never be logged or drawn. */
    char password[E200_PASSWORD_MAX]; /* E200_PASSWORD */
    int lock_after_min;              /* E200_LOCK_AFTER */
    /* The owner's card, after the 200LX's Topcard: shown on the lock
     * screen and in the launcher, for whoever finds the device. */
    char owner[E200_OWNER_LINES][E200_OWNER_MAX]; /* E200_OWNER_NAME, _CONTACT, _NOTE */
} e200_settings;

void e200_settings_defaults(e200_settings *s);

/* Set one value by its name in the file. Returns false, changing nothing,
 * for a name that is not known or a value that does not fit. */
bool e200_settings_set(e200_settings *s, const char *key, const char *value);

/* Apply the lines of a settings file on top of what `s` holds. Lines that
 * cannot be understood are skipped. Returns false if the file cannot be
 * opened. */
bool e200_settings_load(e200_settings *s, const char *path);

/* What a running device uses: the defaults, then the file (path may be
 * NULL), then OPENROUTER_API_KEY from the environment where there is one. */
void e200_settings_read(e200_settings *s, const char *path);

/* One value to change in a settings file: `value` NULL takes the name out
 * of the file, so that its default applies. */
typedef struct {
    const char *key;
    const char *value;
} e200_setting_change;

/* Largest settings file e200_settings_update rewrites. */
#define E200_SETTINGS_FILE_MAX 65536

/* Change `n` values in the settings file at `path` (made if missing): the
 * first line naming a key takes its new value, keeping an `export ` prefix,
 * and later lines naming it are dropped; a key not in the file is added at
 * its end. Comments, blank lines and every other line stay as they were.
 * A value with blanks at either end, or quotes at both, is written in
 * double quotes, which loading takes off again. The file is replaced in
 * one step (safefile.h), readable by the user only where the target has
 * modes. False, with the file as it was, when it cannot be read or
 * written, is too big, or a value holds a line break. What was read is
 * wiped from memory, as it holds the keys. */
bool e200_settings_update(const char *path, const e200_setting_change *changes, int n);

#ifdef __cplusplus
}
#endif

#endif
