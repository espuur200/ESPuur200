/* The Setup app and the settings file it writes: changes go into the
 * file without disturbing its other lines, keys are never read back into
 * the app, and closing with changes asks first. Also the date and time
 * formats it sets, the clock, and the lock. The keys are made up. */
#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "check.h"
#include "e200/fb.h"
#include "e200/host.h"
#include "e200/datefmt.h"
#include "e200/dec.h"
#include "e200/lock.h"
#include "e200/font.h"
#include "e200/settings.h"
#include "e200/setup_app.h"
#include "e200/tzones.h"

#define CHECK_STR(a, b)                                                          \
    do {                                                                         \
        const char *check_s = (a), *check_t = (b);                               \
        check_count++;                                                           \
        if (strcmp(check_s, check_t) != 0) {                                     \
            check_failures++;                                                    \
            fprintf(stderr, "FAIL %s:%d: %s is \"%s\", not \"%s\"\n", __FILE__,  \
                    __LINE__, #a, check_s, check_t);                             \
        }                                                                        \
    } while (0)

#define FILE_NAME "ts_settings.env"
#define OLD_KEY "sk-test-OLDSECRET"

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

/* The whole file, the caller's to free. */
static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *buf = calloc(1, 8192);
    if (buf && fread(buf, 1, 8191, f) == 0) buf[0] = '\0';
    fclose(f);
    return buf;
}

static bool file_is(const char *path, const char *want)
{
    char *got = read_file(path);
    bool same = got && strcmp(got, want) == 0;
    if (!same) fprintf(stderr, "file holds:\n%s\n--- wanted:\n%s\n", got ? got : "(none)", want);
    free(got);
    return same;
}

/* ---- e200_settings_update -------------------------------------------------- */

static void test_update(void)
{
    write_file(FILE_NAME, "# a comment\n"
                          "\n"
                          "OPENROUTER_API_KEY=" OLD_KEY "\n"
                          "export E200_TZ=UTC0\n"
                          "UNKNOWN=kept as it is\n"
                          "E200_MODEL = a/b\n"
                          "E200_MODEL=c/d\n"
                          "E200_HUB_URL=http://x"); /* no final newline */
    const e200_setting_change ch[] = {
        {"OPENROUTER_API_KEY", "sk-test-NEW"},
        {"E200_TZ", "JST-9"},
        {"E200_MODEL", NULL},            /* out, both lines */
        {"E200_WIFI_SSID", " spaced "},  /* added, quoted */
        {"E200_WIFI_PASSWORD", "'quoted'"},
    };
    CHECK(e200_settings_update(FILE_NAME, ch, 5));
    CHECK(file_is(FILE_NAME, "# a comment\n"
                             "\n"
                             "OPENROUTER_API_KEY=sk-test-NEW\n"
                             "export E200_TZ=JST-9\n"
                             "UNKNOWN=kept as it is\n"
                             "E200_HUB_URL=http://x\n"
                             "E200_WIFI_SSID=\" spaced \"\n"
                             "E200_WIFI_PASSWORD=\"'quoted'\"\n"));
    /* And it reads back as written. */
    e200_settings s;
    e200_settings_defaults(&s);
    CHECK(e200_settings_load(&s, FILE_NAME));
    CHECK(strcmp(s.api_key, "sk-test-NEW") == 0);
    CHECK(strcmp(s.tz, "JST-9") == 0);
    CHECK(strcmp(s.model, E200_DEFAULT_MODEL) == 0);
    CHECK(strcmp(s.wifi[0].ssid, " spaced ") == 0);
    CHECK(strcmp(s.wifi[0].password, "'quoted'") == 0);
    struct stat st;
    CHECK(stat(FILE_NAME, &st) == 0 && (st.st_mode & 0777) == 0600);

    /* A line break in a value is refused, leaving the file as it was. */
    char *before = read_file(FILE_NAME);
    const e200_setting_change bad[] = {{"E200_TZ", "a\nOPENROUTER_API_KEY=evil"}};
    CHECK(!e200_settings_update(FILE_NAME, bad, 1));
    CHECK(before && file_is(FILE_NAME, before));
    free(before);

    /* A file that is not there yet is made. */
    remove(FILE_NAME);
    const e200_setting_change one[] = {{"E200_KEYBOARD", "jis"}};
    CHECK(e200_settings_update(FILE_NAME, one, 1));
    CHECK(file_is(FILE_NAME, "E200_KEYBOARD=jis\n"));
    remove(FILE_NAME);
}

/* ---- The app ------------------------------------------------------------------ */

static e200_host_result press(e200_setup_app *a, e200_key key)
{
    e200_key_event ev = {key, 0, 0};
    return e200_setup_host_app.key(a, &ev);
}

static void type(e200_setup_app *a, const char *text)
{
    for (const char *p = text; *p; p++) {
        e200_key_event ev = {E200_KEY_CHAR, (uint32_t)(unsigned char)*p, 0};
        e200_setup_host_app.key(a, &ev);
    }
}

static void down(e200_setup_app *a, int n)
{
    while (n-- > 0) press(a, E200_KEY_DOWN);
}

/* True if `needle` is anywhere in the n bytes at p. */
static bool holds(const void *p, size_t n, const char *needle)
{
    size_t k = strlen(needle);
    const char *c = p;
    for (size_t i = 0; i + k <= n; i++)
        if (memcmp(c + i, needle, k) == 0) return true;
    return false;
}

static void draw(e200_setup_app *a)
{
    static uint8_t storage[E200_FB_BYTES(320, 240)];
    e200_fb fb;
    CHECK(e200_fb_init(&fb, storage, sizeof storage, 320, 240) == 0);
    e200_setup_host_app.render(a, &fb);
}

static int restarts;
static void count_restart(void *ctx)
{
    (void)ctx;
    restarts++;
}

static void start(e200_setup_app *a, const e200_display_profile *p)
{
    e200_setup_app_init(a, p, FILE_NAME);
    e200_setup_host_app.shown(a);
    draw(a);
}

static void test_app(void)
{
    e200_display_profile p;
    CHECK(e200_profile_parse("320x240", &p));
    static const char base[] = "# mine\n"
                               "OPENROUTER_API_KEY=" OLD_KEY "\n"
                               "E200_WIFI_SSID=home\n"
                               "E200_WIFI_PASSWORD=wifipass-OLDSECRET\n";
    write_file(FILE_NAME, base);

    static e200_setup_app a;
    start(&a, &p);
    /* What is stored is known only as set: no key in the app's memory. */
    CHECK(a.slots != NULL);
    CHECK(!holds(&a, sizeof a, "OLDSECRET"));
    CHECK(!holds(a.slots, 4096, "OLDSECRET"));

    /* The API key: a new one typed replaces it; the box opens empty. */
    CHECK(e200_setup_app_choose(&a, "OPENROUTER_API_KEY"));
    press(&a, E200_KEY_ENTER);
    CHECK(strcmp(a.dlg.text[1], "") == 0);
    type(&a, "sk-test-NEW");
    press(&a, E200_KEY_F10);
    CHECK(e200_setup_app_changed(&a));
    CHECK(!e200_setup_host_app.asking(&a));
    /* Closing asks; Cancel stays, with the change. */
    CHECK_EQ(press(&a, E200_KEY_QUIT), E200_HOST_STAY);
    CHECK(e200_setup_host_app.asking(&a));
    press(&a, E200_KEY_ESC);
    CHECK(!e200_setup_host_app.asking(&a));
    CHECK(e200_setup_app_changed(&a));
    CHECK(file_is(FILE_NAME, base));
    /* Saving writes it; the key typed is wiped once saved. */
    press(&a, E200_KEY_F10);
    CHECK(!e200_setup_app_changed(&a));
    CHECK(!holds(a.slots, 4096, "sk-test-NEW"));
    CHECK(file_is(FILE_NAME, "# mine\n"
                             "OPENROUTER_API_KEY=sk-test-NEW\n"
                             "E200_WIFI_SSID=home\n"
                             "E200_WIFI_PASSWORD=wifipass-OLDSECRET\n"));

    /* Clear takes it out; Forget takes a network out. */
    press(&a, E200_KEY_ENTER);
    e200_key_event alt_l = {E200_KEY_CHAR, 'l', E200_MOD_ALT};
    e200_setup_host_app.key(&a, &alt_l);
    press(&a, E200_KEY_HOME);
    press(&a, E200_KEY_ENTER);
    e200_key_event alt_f = {E200_KEY_CHAR, 'f', E200_MOD_ALT};
    e200_setup_host_app.key(&a, &alt_f);
    /* Closing with changes, Yes saves them and closes. */
    CHECK_EQ(press(&a, E200_KEY_QUIT), E200_HOST_STAY);
    e200_key_event yes = {E200_KEY_CHAR, 'y', 0};
    CHECK_EQ(e200_setup_host_app.key(&a, &yes), E200_HOST_EXIT);
    CHECK(file_is(FILE_NAME, "# mine\n"));
    CHECK(a.slots == NULL);
    e200_setup_app_close(&a);

    /* A network: a password too short is refused and the box stays; an
     * empty password keeps the one stored. */
    write_file(FILE_NAME, base);
    start(&a, &p);
    press(&a, E200_KEY_ENTER);
    press(&a, E200_KEY_TAB);
    type(&a, "short");
    press(&a, E200_KEY_F10);
    CHECK(a.dlg_kind != 0);
    CHECK(a.msg[0] != '\0');
    press(&a, E200_KEY_ESC);
    press(&a, E200_KEY_ENTER);
    type(&a, "work"); /* the name, replacing "home"; the password left empty */
    press(&a, E200_KEY_F10);
    /* A new name with no password is an open network: its password goes. */
    e200_setup_app_set_restart(&a, count_restart, NULL);
    press(&a, E200_KEY_F10);
    CHECK(file_is(FILE_NAME, "# mine\n"
                             "OPENROUTER_API_KEY=" OLD_KEY "\n"
                             "E200_WIFI_SSID=work\n"));
    /* Saved: Restart is offered, and taken. */
    CHECK_EQ(restarts, 0);
    press(&a, E200_KEY_F10);
    CHECK_EQ(restarts, 1);

    /* A choice steps; Revert drops it. */
    CHECK(e200_setup_app_choose(&a, "E200_KEYBOARD"));
    press(&a, E200_KEY_ENTER);
    CHECK(e200_setup_app_changed(&a));
    press(&a, E200_KEY_F8);
    CHECK(!e200_setup_app_changed(&a));
    /* Closing with nothing changed closes at once. */
    CHECK_EQ(press(&a, E200_KEY_QUIT), E200_HOST_EXIT);
    e200_setup_app_close(&a);
    remove(FILE_NAME);

    /* Without a settings file there is nothing to change. */
    e200_setup_app_init(&a, &p, NULL);
    draw(&a);
    press(&a, E200_KEY_ENTER);
    CHECK_EQ(a.dlg_kind, 0);
    CHECK_EQ(press(&a, E200_KEY_QUIT), E200_HOST_EXIT);
}

/* ---- On the host --------------------------------------------------------------- */

static int app5_taken;

static e200_host_result dummy_key(void *self, const e200_key_event *ev)
{
    (void)self;
    (void)ev;
    return E200_HOST_STAY;
}
static void dummy_render(void *self, e200_fb *fb)
{
    (void)self;
    (void)fb;
}
static bool dummy_tick(void *self, uint64_t now, bool online)
{
    (void)self;
    (void)now;
    (void)online;
    return false;
}
static bool dummy_wants(const void *self)
{
    (void)self;
    return false;
}
static bool take_app5(void *self, int n)
{
    (void)self;
    if (n != 5) return false;
    app5_taken++;
    return true;
}

static const e200_host_app first = {
    .name = "Notes", .key = dummy_key, .render = dummy_render, .tick = dummy_tick,
    .wants_tick = dummy_wants, .app_key = take_app5};
static const e200_host_app other = {
    .name = "Other", .key = dummy_key, .render = dummy_render, .tick = dummy_tick,
    .wants_tick = dummy_wants};

/* Setup is listed fifth but takes no app key: Fn+5 still goes to the
 * app that takes it, and Fn+4 to the fourth app with a key. */
static void test_host(void)
{
    e200_display_profile p;
    CHECK(e200_profile_parse("320x240", &p));
    static e200_setup_app a;
    e200_setup_app_init(&a, &p, NULL);
    static e200_host h;
    e200_host_init(&h);
    int dummy;
    e200_host_add(&h, &first, &dummy);
    e200_host_add(&h, &other, &dummy);
    e200_host_add(&h, &other, &dummy);
    int fourth = e200_host_add(&h, &other, &dummy);
    int settings = e200_host_add(&h, &e200_setup_host_app, &a);
    int listed[E200_HOST_MAX_APPS];
    CHECK_EQ(e200_host_listed(&h, listed), 5);
    CHECK_EQ(listed[4], settings);
    e200_key_event app5 = {E200_KEY_APP5, 0, 0};
    CHECK(e200_host_handle_key(&h, &app5));
    CHECK_EQ(app5_taken, 1);
    CHECK_EQ(h.front, 0);
    e200_key_event app4 = {E200_KEY_APP4, 0, 0};
    CHECK(e200_host_handle_key(&h, &app4));
    CHECK_EQ(h.front, fourth);
}

/* ---- Dates and times (datefmt.h) ---------------------------------------------- */

static void test_datefmt(void)
{
    char buf[48];
    static const struct {
        e200_date_style style;
        const char *date, *short_date;
    } shows[] = {
        {E200_DF_ISO, "2026-12-01", "26-12-01"},
        {E200_DF_YMD_SLASH, "2026/12/01", "26/12/01"},
        {E200_DF_DMY_SLASH, "01/12/2026", "01/12/26"},
        {E200_DF_MDY_SLASH, "12/01/2026", "12/01/26"},
        {E200_DF_DMY_DOT, "01.12.2026", "01.12.26"},
        {E200_DF_DMY_MON, "01-Dec-2026", "01-Dec-26"},
    };
    for (size_t i = 0; i < sizeof shows / sizeof shows[0]; i++) {
        e200_datefmt_set(shows[i].style, false);
        e200_datefmt_date(buf, sizeof buf, 2026, 12, 1);
        CHECK_STR(buf, shows[i].date);
        e200_datefmt_date_short(buf, sizeof buf, 2026, 12, 1);
        CHECK_STR(buf, shows[i].short_date);
        CHECK_EQ(e200_datefmt_date_short_cells(), (int)strlen(shows[i].short_date));
        /* What is shown reads back. */
        int y = 0, m = 0, d = 0;
        CHECK(e200_datefmt_parse_date(shows[i].date, &y, &m, &d));
        CHECK(y == 2026 && m == 12 && d == 1);
        e200_date_style back;
        CHECK(e200_datefmt_parse_style(e200_datefmt_name(shows[i].style), &back));
        CHECK_EQ(back, shows[i].style);
    }
    /* Typed in the style's order, any separators, a two-digit year; a year
     * of four digits first is always year, month, day. */
    int y, m, d;
    e200_datefmt_set(E200_DF_DMY_SLASH, false);
    CHECK(e200_datefmt_parse_date("4 7 96", &y, &m, &d) && y == 2096 && m == 7 && d == 4);
    CHECK(e200_datefmt_parse_date("4/7/2026", &y, &m, &d) && y == 2026 && m == 7 && d == 4);
    CHECK(e200_datefmt_parse_date("2026-07-04", &y, &m, &d) && m == 7 && d == 4);
    CHECK(e200_datefmt_parse_date("4 jul 2026", &y, &m, &d) && m == 7 && d == 4);
    CHECK(!e200_datefmt_parse_date("30/2/2026", &y, &m, &d));
    CHECK(!e200_datefmt_parse_date("4/7", &y, &m, &d));
    CHECK(!e200_datefmt_parse_date("4/7/123", &y, &m, &d));
    CHECK(!e200_datefmt_parse_date("4 jux 2026", &y, &m, &d));
    e200_datefmt_set(E200_DF_MDY_SLASH, false);
    CHECK(e200_datefmt_parse_date("7/4/2026", &y, &m, &d) && m == 7 && d == 4);
    CHECK(e200_datefmt_parse_date("Jul 4 2026", &y, &m, &d) && m == 7 && d == 4);
    CHECK(!e200_datefmt_parse_date("13/4/2026", &y, &m, &d));

    /* Times on either clock. */
    e200_datefmt_set(E200_DF_ISO, false);
    e200_datefmt_time(buf, sizeof buf, 14, 3);
    CHECK_STR(buf, "14:03");
    e200_datefmt_time_short(buf, sizeof buf, 9, 5);
    CHECK_STR(buf, "09:05");
    e200_datefmt_set(E200_DF_ISO, true);
    e200_datefmt_time(buf, sizeof buf, 14, 3);
    CHECK_STR(buf, "2:03 pm");
    e200_datefmt_time(buf, sizeof buf, 0, 30);
    CHECK_STR(buf, "12:30 am");
    e200_datefmt_time(buf, sizeof buf, 12, 0);
    CHECK_STR(buf, "12:00 pm");
    e200_datefmt_time_short(buf, sizeof buf, 9, 5);
    CHECK_STR(buf, " 9:05a");
    CHECK_EQ(e200_datefmt_time_short_cells(), 6);
    int h, mi;
    CHECK(e200_datefmt_parse_time("2:03 pm", &h, &mi) && h == 14 && mi == 3);
    CHECK(e200_datefmt_parse_time("12:30am", &h, &mi) && h == 0 && mi == 30);
    CHECK(e200_datefmt_parse_time("12.00 p", &h, &mi) && h == 12 && mi == 0);
    CHECK(e200_datefmt_parse_time("23:59:10", &h, &mi) && h == 23 && mi == 59);
    CHECK(!e200_datefmt_parse_time("13:00 pm", &h, &mi));
    CHECK(!e200_datefmt_parse_time("24:00", &h, &mi));
    CHECK(!e200_datefmt_parse_time("7", &h, &mi));
    CHECK(!e200_datefmt_parse_time("7:60", &h, &mi));
    CHECK(!e200_datefmt_parse_time("7:00 xm", &h, &mi));
    e200_datefmt_when(buf, sizeof buf, 0);
    CHECK_STR(buf, "--");

    /* Calc's dates follow the order. */
    e200_datefmt_set(E200_DF_DMY_MON, false);
    CHECK_EQ(e200_dec_date_order(), E200_DATE_DMY);
    e200_datefmt_set(E200_DF_MDY_SLASH, false);
    CHECK_EQ(e200_dec_date_order(), E200_DATE_MDY);
    e200_datefmt_set(E200_DF_ISO, false);
    CHECK_EQ(e200_dec_date_order(), E200_DATE_YMD);
}

/* The new settings: what the parser takes and refuses. */
static void test_new_settings(void)
{
    static e200_settings s;
    e200_settings_defaults(&s);
    CHECK_STR(s.date_format, "YYYY-MM-DD");
    CHECK(!s.clock_12h);
    CHECK_EQ(s.screen_off_s, 60);
    CHECK_EQ(s.standby_min, 15);
    CHECK_EQ(s.lock_after_min, 0);
    CHECK(e200_settings_set(&s, "E200_DATE_FORMAT", "dd-mmm-yyyy"));
    CHECK_STR(s.date_format, "DD-MMM-YYYY");
    CHECK(!e200_settings_set(&s, "E200_DATE_FORMAT", "YY/MM/DD"));
    CHECK(e200_settings_set(&s, "E200_TIME_FORMAT", "12h") && s.clock_12h);
    CHECK(!e200_settings_set(&s, "E200_TIME_FORMAT", "13h"));
    CHECK(e200_settings_set(&s, "E200_SCREEN_OFF", "0") && s.screen_off_s == 0);
    CHECK(!e200_settings_set(&s, "E200_SCREEN_OFF", "-1"));
    CHECK(!e200_settings_set(&s, "E200_STANDBY", "2000"));
    CHECK(e200_settings_set(&s, "E200_LOCK_AFTER", "5") && s.lock_after_min == 5);
    CHECK(e200_settings_set(&s, "E200_PASSWORD", "open sesame!"));
    CHECK(!e200_settings_set(&s, "E200_PASSWORD", "caf\xC3\xA9"));
    CHECK(!e200_settings_set(&s, "E200_PASSWORD", "tab\there"));
    CHECK(e200_settings_set(&s, "E200_OWNER_NAME", "A. Owner"));
    CHECK(e200_settings_set(&s, "E200_OWNER_CONTACT", "owner@example.org"));
    CHECK(e200_settings_set(&s, "E200_OWNER_NOTE", "Reward if found"));
    CHECK_STR(s.owner[2], "Reward if found");
    CHECK(!s.ink_soft);
    CHECK(e200_settings_set(&s, "E200_INK", "soft") && s.ink_soft);
    CHECK(e200_settings_set(&s, "E200_INK", "crisp") && !s.ink_soft);
    CHECK(!e200_settings_set(&s, "E200_INK", "fast"));
    CHECK(!s.font_smooth);
    CHECK(e200_settings_set(&s, "E200_FONT_SMOOTH", "on") && s.font_smooth);
    CHECK(e200_settings_set(&s, "E200_FONT_SMOOTH", "off") && !s.font_smooth);
    CHECK(!e200_settings_set(&s, "E200_FONT_SMOOTH", "yes"));
    CHECK_EQ(s.rotation, 0);
    CHECK(e200_settings_set(&s, "E200_ROTATION", "180") && s.rotation == 180);
    CHECK(e200_settings_set(&s, "E200_ROTATION", "0") && s.rotation == 0);
    CHECK(!e200_settings_set(&s, "E200_ROTATION", "90"));
    CHECK(!e200_settings_set(&s, "E200_ROTATION", "upside"));
    CHECK_EQ(s.rotation, 0);
}

/* ---- The lock ------------------------------------------------------------------ */

static bool lock_type(e200_lock *l, const char *text, uint64_t now)
{
    bool all = true;
    for (const char *p = text; *p; p++) {
        e200_key_event ev = {E200_KEY_CHAR, (uint32_t)(unsigned char)*p, 0};
        all &= e200_lock_key(l, &ev, now);
    }
    return all;
}

static bool lock_press(e200_lock *l, e200_key key, uint8_t mods, uint64_t now)
{
    e200_key_event ev = {key, 0, mods};
    return e200_lock_key(l, &ev, now);
}

static void test_lock(void)
{
    e200_display_profile p;
    CHECK(e200_profile_parse("320x240", &p));
    static e200_settings s;
    e200_settings_defaults(&s);
    static e200_lock l;
    static uint8_t storage[E200_FB_BYTES(320, 240)];
    e200_fb fb;
    CHECK(e200_fb_init(&fb, storage, sizeof storage, 320, 240) == 0);

    /* No password: never locked, every key goes on. */
    e200_lock_init(&l, &p, &s, NULL, 0);
    CHECK(!e200_lock_enabled(&l) && !e200_lock_locked(&l));
    CHECK(!lock_press(&l, E200_KEY_ENTER, E200_MOD_CTRL | E200_MOD_ALT, 10));
    CHECK(!e200_lock_tick(&l, 1000000000));

    /* A password: locked from the start. */
    strcpy(s.password, "Secret 1");
    s.lock_after_min = 5;
    strcpy(s.owner[0], "A. Owner");
    e200_lock_init(&l, &p, &s, NULL, 0);
    CHECK(e200_lock_locked(&l));
    e200_lock_render(&l, &fb, 0);
    /* The program's Quit and a recording's stop pass through. */
    CHECK(!lock_press(&l, E200_KEY_QUIT, 0, 0));
    CHECK(!lock_press(&l, E200_KEY_REC_OFF, 0, 0));
    /* Wrong, wrong (Backspace and Esc edit what is typed), wrong: then a wait. */
    uint64_t t = 1000;
    CHECK(lock_type(&l, "secret 1", t));
    CHECK(lock_press(&l, E200_KEY_ENTER, 0, t));
    CHECK(e200_lock_locked(&l));
    CHECK_EQ(l.typed_len, 0);
    lock_type(&l, "Secret 12", t);
    lock_press(&l, E200_KEY_ESC, 0, t);
    CHECK_EQ(l.typed_len, 0);
    lock_type(&l, "Secret 12", t);
    lock_press(&l, E200_KEY_BACKSPACE, 0, t);
    lock_press(&l, E200_KEY_BACKSPACE, 0, t);
    lock_press(&l, E200_KEY_ENTER, 0, t); /* "Secret " */
    lock_type(&l, "x", t);
    lock_press(&l, E200_KEY_ENTER, 0, t);
    CHECK_EQ(l.fails, 3);
    CHECK(l.wait_until_ms == t + 5000);
    /* Keys are dropped while it waits, even the right password. */
    CHECK(lock_type(&l, "Secret 1", t + 1000));
    CHECK(lock_press(&l, E200_KEY_ENTER, 0, t + 1000));
    CHECK(e200_lock_locked(&l));
    e200_lock_render(&l, &fb, t + 1000);
    CHECK(e200_lock_tick(&l, t + 2000)); /* the countdown moves */
    /* The fourth wrong one waits twice as long. */
    t += 6000;
    lock_type(&l, "no", t);
    lock_press(&l, E200_KEY_ENTER, 0, t);
    CHECK(l.wait_until_ms == t + 10000);
    t += 11000;
    lock_type(&l, "Secret 1", t);
    lock_press(&l, E200_KEY_ENTER, 0, t);
    CHECK(!e200_lock_locked(&l));
    CHECK_EQ(l.fails, 0);
    CHECK(!holds(l.typed, sizeof l.typed, "Secret"));
    /* Keys go on now; five minutes without one locks again. */
    CHECK(!lock_type(&l, "a", t + 1000));
    CHECK(!e200_lock_tick(&l, t + 1000 + 299999));
    CHECK(e200_lock_tick(&l, t + 1000 + 300000));
    CHECK(e200_lock_locked(&l));
    lock_type(&l, "Secret 1", t + 400000);
    lock_press(&l, E200_KEY_ENTER, 0, t + 400000);
    CHECK(!e200_lock_locked(&l));
    /* Ctrl+Alt+Enter locks at once, and is taken. */
    CHECK(lock_press(&l, E200_KEY_ENTER, E200_MOD_CTRL | E200_MOD_ALT, t + 400001));
    CHECK(e200_lock_locked(&l));
    e200_lock_wipe(&l);
    CHECK(!holds(&l, sizeof l, "Secret"));
}

/* ---- Setup's new rows ---------------------------------------------------------- */

static int64_t fake_now = 1764590400; /* 2025-12-01 12:00 UTC */
static int64_t set_to;

static int64_t clock_now(void)
{
    return fake_now;
}

static bool clock_set(int64_t t)
{
    set_to = t;
    fake_now = t;
    return true;
}

static void test_setup_rows(void)
{
    e200_display_profile p;
    CHECK(e200_profile_parse("320x240", &p));
    setenv("TZ", "UTC0", 1);
    tzset();
    e200_datefmt_set(E200_DF_DMY_SLASH, true);
    write_file(FILE_NAME, "# mine\n");
    static e200_setup_app a;
    start(&a, &p);
    e200_setup_app_set_clock(&a, clock_now, clock_set);
    draw(&a);
    CHECK_STR(a.clock_text, "01/12/2025 12:00 pm UTC");

    /* The clock: the box opens on now, in the formats; set at once. */
    CHECK(e200_setup_app_choose(&a, "Date, time"));
    press(&a, E200_KEY_ENTER);
    CHECK_STR(e200_dialog_text(&a.dlg, 0), "01/12/2025");
    CHECK_STR(e200_dialog_text(&a.dlg, 1), "12:00 pm");
    e200_dialog_set_text(&a.dlg, 0, "2/1/26");
    e200_dialog_set_text(&a.dlg, 1, "9:30 am");
    press(&a, E200_KEY_F10);
    CHECK_EQ(a.dlg_kind, 0);
    CHECK(set_to == 1767346200); /* 2026-01-02 09:30 UTC */
    CHECK(!e200_setup_app_changed(&a)); /* not a change to the file */
    /* A date not in the format keeps the box open. */
    press(&a, E200_KEY_ENTER);
    e200_dialog_set_text(&a.dlg, 0, "31/2/2026");
    press(&a, E200_KEY_F10);
    CHECK(a.dlg_kind != 0);
    CHECK(a.msg[0] != '\0');
    press(&a, E200_KEY_ESC);

    /* Choices: the date format, the screen, the lock's wait. */
    CHECK(e200_setup_app_choose(&a, "E200_DATE_FORMAT"));
    press(&a, E200_KEY_ENTER); /* YYYY-MM-DD to YYYY/MM/DD */
    CHECK(e200_setup_app_choose(&a, "E200_SCREEN_OFF"));
    press(&a, E200_KEY_LEFT); /* 1 min to 30 s */
    CHECK(e200_setup_app_choose(&a, "E200_LOCK_AFTER"));
    down(&a, 0);
    press(&a, E200_KEY_RIGHT); /* at start only to 1 min */
    /* The password: a secret, refused outside printable ASCII. */
    CHECK(e200_setup_app_choose(&a, "E200_PASSWORD"));
    press(&a, E200_KEY_ENTER);
    CHECK(strstr(a.dlg_line[1], "No password") != NULL);
    e200_dialog_set_text(&a.dlg, 1, "caf\xC3\xA9");
    press(&a, E200_KEY_F10);
    CHECK(a.dlg_kind != 0);
    e200_dialog_set_text(&a.dlg, 1, "open sesame");
    press(&a, E200_KEY_F10);
    CHECK_EQ(a.dlg_kind, 0);
    /* The owner's name. */
    CHECK(e200_setup_app_choose(&a, "E200_OWNER_NAME"));
    press(&a, E200_KEY_ENTER);
    type(&a, "A. Owner");
    press(&a, E200_KEY_F10);
    press(&a, E200_KEY_F10); /* save */
    CHECK(file_is(FILE_NAME, "# mine\n"
                             "E200_DATE_FORMAT=YYYY/MM/DD\n"
                             "E200_SCREEN_OFF=30\n"
                             "E200_PASSWORD=open sesame\n"
                             "E200_LOCK_AFTER=1\n"
                             "E200_OWNER_NAME=A. Owner\n"));
    CHECK(!holds(a.slots, 4096, "open sesame"));
    /* Read back: the password only as set. */
    e200_setup_app_close(&a);
    start(&a, &p);
    CHECK(!holds(a.slots, 4096, "open sesame"));
    CHECK(e200_setup_app_choose(&a, "E200_PASSWORD"));
    press(&a, E200_KEY_ENTER);
    CHECK(strstr(a.dlg_line[1], "A password is set") != NULL);
    press(&a, E200_KEY_ESC);
    CHECK(!e200_setup_app_choose(&a, "NO_SUCH_NAME"));
    e200_setup_app_close(&a);
    remove(FILE_NAME);
    e200_datefmt_set(E200_DF_ISO, false);
}

/* The e-paper style: listed only where the target has it, used at once
 * when saved. */
static int ink_now = E200_INK_CRISP, ink_sets;
static int fake_ink(int style)
{
    if (style >= 0) {
        ink_now = style;
        ink_sets++;
    }
    return ink_now;
}
static int no_ink(int style)
{
    (void)style;
    return -1;
}

static void test_setup_ink(void)
{
    e200_display_profile p;
    CHECK(e200_profile_parse("320x240", &p));
    write_file(FILE_NAME, "# mine\n");
    static e200_setup_app a;
    /* An LCD (or none given): Display has only the 16-dot font, which is
     * where End stops; it is saved and used at once. */
    start(&a, &p);
    CHECK(!e200_setup_app_choose(&a, "E200_INK"));
    e200_setup_app_set_ink(&a, no_ink);
    CHECK(!e200_setup_app_choose(&a, "E200_INK"));
    press(&a, E200_KEY_END);
    draw(&a);
    int end = a.sel;
    CHECK(e200_setup_app_choose(&a, "E200_FONT_SMOOTH"));
    CHECK_EQ(a.sel, end);
    e200_font_set_smooth16(false);
    press(&a, E200_KEY_ENTER); /* off to on */
    CHECK(!e200_font_smooth16());
    press(&a, E200_KEY_F10);
    CHECK(file_is(FILE_NAME, "# mine\n"
                             "E200_FONT_SMOOTH=on\n"));
    CHECK(e200_font_smooth16());
    e200_setup_app_close(&a);
    start(&a, &p);
    CHECK(e200_setup_app_choose(&a, "E200_FONT_SMOOTH"));
    press(&a, E200_KEY_ENTER); /* on to off */
    press(&a, E200_KEY_F10);
    CHECK(!e200_font_smooth16());
    CHECK(file_is(FILE_NAME, "# mine\n"
                             "E200_FONT_SMOOTH=off\n"));
    e200_setup_app_close(&a);
    write_file(FILE_NAME, "# mine\n");
    /* E-paper: listed last, crisp first; soft saved and used at once. */
    start(&a, &p);
    e200_setup_app_set_ink(&a, fake_ink);
    press(&a, E200_KEY_END);
    draw(&a);
    CHECK(e200_setup_app_choose(&a, "E200_INK"));
    press(&a, E200_KEY_ENTER);
    CHECK_EQ(ink_sets, 0);
    press(&a, E200_KEY_F10);
    CHECK(file_is(FILE_NAME, "# mine\n"
                             "E200_INK=soft\n"));
    CHECK_EQ(ink_sets, 1);
    CHECK_EQ(ink_now, E200_INK_SOFT);
    e200_setup_app_close(&a);
    /* Read back as soft. */
    start(&a, &p);
    e200_setup_app_set_ink(&a, fake_ink);
    CHECK(e200_setup_app_choose(&a, "E200_INK"));
    press(&a, E200_KEY_ENTER); /* soft to crisp */
    press(&a, E200_KEY_F10);
    CHECK(file_is(FILE_NAME, "# mine\n"
                             "E200_INK=crisp\n"));
    CHECK_EQ(ink_now, E200_INK_CRISP);
    e200_setup_app_close(&a);
    remove(FILE_NAME);
}

/* Brightness and volume: listed only where the target has them, stepped at
 * once and not in the file; the voice comes with the volume. */
static int bright_now = 7, volume_now = 1;

static int fake_bright(int delta)
{
    bright_now += delta;
    return bright_now;
}

static int fake_volume(int delta)
{
    volume_now += delta;
    if (volume_now < 0) volume_now = 0;
    return volume_now;
}

static int no_level(int delta)
{
    (void)delta;
    return -1;
}

static void test_setup_levels(void)
{
    e200_display_profile p;
    CHECK(e200_profile_parse("640x200", &p));
    write_file(FILE_NAME, "# mine\n");
    static e200_setup_app a;
    start(&a, &p);
    CHECK(!e200_setup_app_choose(&a, "Brightness"));
    CHECK(!e200_setup_app_choose(&a, "Volume"));
    CHECK(!e200_setup_app_choose(&a, "E200_TTS_VOICE"));
    e200_setup_app_set_levels(&a, fake_bright, no_level);
    CHECK(e200_setup_app_choose(&a, "Brightness"));
    CHECK(!e200_setup_app_choose(&a, "Volume"));
    CHECK(!e200_setup_app_choose(&a, "E200_TTS_MODEL"));
    e200_setup_app_set_levels(&a, fake_bright, fake_volume);
    CHECK(e200_setup_app_choose(&a, "Brightness"));
    press(&a, E200_KEY_RIGHT);
    CHECK_EQ(bright_now, 8);
    press(&a, E200_KEY_LEFT);
    press(&a, E200_KEY_LEFT);
    CHECK_EQ(bright_now, 6);
    CHECK(e200_setup_app_choose(&a, "Volume"));
    press(&a, E200_KEY_ENTER);
    CHECK_EQ(volume_now, 2);
    draw(&a);
    CHECK(strcmp(a.level_text[0], "6") == 0);
    CHECK(strcmp(a.level_text[1], "2") == 0);
    press(&a, E200_KEY_LEFT);
    press(&a, E200_KEY_LEFT);
    draw(&a);
    CHECK(strcmp(a.level_text[1], "Off") == 0);
    CHECK(!e200_setup_app_changed(&a));
    CHECK(e200_setup_app_choose(&a, "E200_TTS_VOICE"));
    press(&a, E200_KEY_ENTER);
    type(&a, "Puck");
    press(&a, E200_KEY_F10);
    press(&a, E200_KEY_F10);
    CHECK(file_is(FILE_NAME, "# mine\n"
                             "E200_TTS_VOICE=Puck\n"));
    e200_setup_app_close(&a);
    e200_settings s;
    e200_settings_defaults(&s);
    CHECK(strcmp(s.tts_voice, E200_DEFAULT_TTS_VOICE) == 0);
    CHECK(strcmp(s.tts_model, E200_DEFAULT_TTS_MODEL) == 0);
    CHECK(!e200_settings_set(&s, "E200_TTS_VOICE", ""));
    CHECK(e200_settings_set(&s, "E200_TTS_URL", "https://x.example/a"));
    remove(FILE_NAME);
}

/* The rotation: listed only where the target can turn, used at once when
 * saved. */
static int rotation_now, rotation_sets;
static int fake_rotation(int degrees)
{
    if (degrees == 0 || degrees == 180) {
        rotation_now = degrees;
        rotation_sets++;
    }
    return rotation_now;
}
static int no_rotation(int degrees)
{
    (void)degrees;
    return -1;
}

static void test_setup_rotation(void)
{
    e200_display_profile p;
    CHECK(e200_profile_parse("320x240", &p));
    write_file(FILE_NAME, "# mine\n");
    static e200_setup_app a;
    start(&a, &p);
    CHECK(!e200_setup_app_choose(&a, "E200_ROTATION"));
    e200_setup_app_set_rotation(&a, no_rotation);
    CHECK(!e200_setup_app_choose(&a, "E200_ROTATION"));
    e200_setup_app_close(&a);
    /* Listed after the 16-dot font; upside down saved and used at once. */
    start(&a, &p);
    e200_setup_app_set_rotation(&a, fake_rotation);
    CHECK(e200_setup_app_choose(&a, "E200_FONT_SMOOTH"));
    press(&a, E200_KEY_DOWN);
    int below = a.sel;
    CHECK(e200_setup_app_choose(&a, "E200_ROTATION"));
    CHECK_EQ(a.sel, below);
    draw(&a);
    press(&a, E200_KEY_ENTER); /* normal to upside down */
    CHECK_EQ(rotation_sets, 0);
    press(&a, E200_KEY_F10);
    CHECK(file_is(FILE_NAME, "# mine\n"
                             "E200_ROTATION=180\n"));
    CHECK_EQ(rotation_sets, 1);
    CHECK_EQ(rotation_now, 180);
    e200_setup_app_close(&a);
    /* Read back as upside down, and turned back. */
    start(&a, &p);
    e200_setup_app_set_rotation(&a, fake_rotation);
    CHECK(e200_setup_app_choose(&a, "E200_ROTATION"));
    press(&a, E200_KEY_ENTER);
    press(&a, E200_KEY_F10);
    CHECK(file_is(FILE_NAME, "# mine\n"
                             "E200_ROTATION=0\n"));
    CHECK_EQ(rotation_now, 0);
    e200_setup_app_close(&a);
    remove(FILE_NAME);
}

/* The firmware's version and day: at the end of the list, only where there
 * is one, and only shown. */
static void test_setup_firmware(void)
{
    e200_display_profile p;
    CHECK(e200_profile_parse("320x240", &p));
    write_file(FILE_NAME, "# mine\n");
    static e200_setup_app a;
    start(&a, &p);
    CHECK(!e200_setup_app_choose(&a, "Version"));
    CHECK(!e200_setup_app_choose(&a, "Built"));
    e200_firmware fw = {"v0.1.0-3-gabc1234", "Dec  9 2026"};
    e200_setup_app_set_firmware(&a, &fw);
    e200_datefmt_set(E200_DF_DMY_SLASH, false);
    press(&a, E200_KEY_END);
    draw(&a);
    CHECK_STR(a.built_text, "09/12/2026");
    int end = a.sel;
    CHECK(e200_setup_app_choose(&a, "Built"));
    CHECK_EQ(a.sel, end);
    press(&a, E200_KEY_UP);
    int above = a.sel;
    CHECK(e200_setup_app_choose(&a, "Version"));
    CHECK_EQ(a.sel, above);
    /* Nothing to edit, and nothing to save. */
    press(&a, E200_KEY_ENTER);
    CHECK_EQ(a.dlg_kind, 0);
    CHECK(a.msg[0] != '\0');
    press(&a, E200_KEY_RIGHT);
    CHECK(!e200_setup_app_changed(&a));
    CHECK(file_is(FILE_NAME, "# mine\n"));
    /* A build without its date. */
    fw.built = "";
    draw(&a);
    CHECK_STR(a.built_text, "Not known");
    e200_setup_app_close(&a);
    remove(FILE_NAME);
    e200_datefmt_set(E200_DF_ISO, false);
}

/* ---- The Bluetooth keyboard ----------------------------------------------------- */

static e200_ble_kbd_state fake_ble;
static bool fake_ble_on;
static int ble_forgets, ble_pairs;
static bool fake_ble_state(e200_ble_kbd_state *st)
{
    *st = fake_ble;
    return fake_ble_on;
}
static void fake_ble_forget(void)
{
    ble_forgets++;
    fake_ble.paired = 0;
    fake_ble.connected = false;
    fake_ble.name[0] = '\0';
}
static void fake_ble_pair(void)
{
    ble_pairs++;
    fake_ble.connected = false;
    fake_ble.pairing_s = 120;
}

static e200_host_result alt(e200_setup_app *a, char c)
{
    e200_key_event ev = {E200_KEY_CHAR, (uint32_t)c, E200_MOD_ALT};
    return e200_setup_host_app.key(a, &ev);
}

static void test_setup_ble(void)
{
    e200_display_profile p;
    CHECK(e200_profile_parse("320x240", &p));
    write_file(FILE_NAME, "# mine\n");
    static e200_setup_app a;

    /* No hooks, or none running: the row is not listed; Down from Source
     * goes on to Power. */
    start(&a, &p);
    CHECK(!e200_setup_app_choose(&a, "Bluetooth"));
    fake_ble_on = false;
    e200_setup_app_set_ble(&a, fake_ble_state, fake_ble_forget, fake_ble_pair);
    CHECK(!e200_setup_app_choose(&a, "Bluetooth"));
    CHECK(e200_setup_app_choose(&a, "E200_KEYBOARD_SOURCE"));
    press(&a, E200_KEY_DOWN);
    CHECK(e200_setup_app_choose(&a, "E200_SCREEN_OFF"));
    int screen_off = a.sel;
    CHECK(e200_setup_app_choose(&a, "E200_KEYBOARD_SOURCE"));
    press(&a, E200_KEY_DOWN);
    CHECK_EQ(a.sel, screen_off);
    e200_setup_app_close(&a);

    /* Running, one keyboard connected: listed after Source. */
    memset(&fake_ble, 0, sizeof fake_ble);
    fake_ble_on = true;
    fake_ble.paired = 1;
    fake_ble.connected = true;
    snprintf(fake_ble.name, sizeof fake_ble.name, "ZMK Keyboard");
    start(&a, &p);
    e200_setup_app_set_ble(&a, fake_ble_state, fake_ble_forget, fake_ble_pair);
    CHECK(e200_setup_app_choose(&a, "E200_KEYBOARD_SOURCE"));
    press(&a, E200_KEY_DOWN);
    CHECK(e200_setup_app_choose(&a, "Bluetooth"));
    int ble_row = a.sel;
    CHECK(e200_setup_app_choose(&a, "E200_KEYBOARD_SOURCE"));
    press(&a, E200_KEY_DOWN);
    CHECK_EQ(a.sel, ble_row);
    draw(&a);
    CHECK_STR(a.ble_text, "ZMK Keyboard");
    /* Its changes go to the target, never to the file. */
    CHECK(!e200_setup_host_app.tick(&a, 0, true));
    fake_ble.connected = false;
    CHECK(e200_setup_host_app.tick(&a, 0, true));
    draw(&a);
    CHECK_STR(a.ble_text, "Away: ZMK Keyboard");
    CHECK(!e200_setup_host_app.tick(&a, 0, true));
    fake_ble.paired = 2;
    fake_ble.connected = true;
    draw(&a);
    CHECK_STR(a.ble_text, "ZMK Keyboard +1");
    fake_ble.paired = 1;
    fake_ble.name[0] = '\0'; /* paired before names were kept */
    draw(&a);
    CHECK_STR(a.ble_text, "A keyboard");
    snprintf(fake_ble.name, sizeof fake_ble.name, "ZMK Keyboard");

    /* Enter: the box. Pair new pairs at once. */
    press(&a, E200_KEY_ENTER);
    CHECK_STR(a.dlg_title, "Bluetooth keyboard");
    CHECK_STR(a.dlg_line[0], "ZMK Keyboard, connected.");
    alt(&a, 'p');
    CHECK_EQ(ble_pairs, 1);
    CHECK_STR(a.msg, "Pairing: 2 min");
    draw(&a);
    CHECK_STR(a.ble_text, "Pairing...");
    press(&a, E200_KEY_ENTER);
    CHECK_STR(a.dlg_line[0], "Pairing: 2:00 left.");
    /* The open box follows the time left and the keyboard coming, the
     * focus staying on its button. */
    press(&a, E200_KEY_TAB);
    int focus = a.dlg_controls[a.dlg.focus].cmd;
    CHECK(focus != E200_DLG_CANCEL);
    CHECK(!e200_setup_host_app.tick(&a, 0, true));
    fake_ble.pairing_s = 119;
    CHECK(e200_setup_host_app.tick(&a, 0, true));
    CHECK_STR(a.dlg_line[0], "Pairing: 1:59 left.");
    CHECK_EQ(a.dlg_controls[a.dlg.focus].cmd, focus);
    fake_ble.pairing_s = 0;
    fake_ble.connected = true;
    CHECK(e200_setup_host_app.tick(&a, 0, true));
    CHECK_STR(a.dlg_line[0], "ZMK Keyboard, connected.");
    CHECK_STR(a.dlg_title, "Bluetooth keyboard");
    CHECK_EQ(a.dlg_controls[a.dlg.focus].cmd, focus);
    press(&a, E200_KEY_ESC);
    CHECK(a.dlg_title[0] && !e200_setup_host_app.asking(&a));

    /* Forget asks first; Cancel keeps it. */
    press(&a, E200_KEY_ENTER);
    alt(&a, 'f');
    CHECK_STR(a.dlg_title, "Forget");
    CHECK_STR(a.dlg_line[0], "Forget ZMK Keyboard?");
    press(&a, E200_KEY_ESC);
    CHECK_EQ(ble_forgets, 0);
    press(&a, E200_KEY_ENTER);
    alt(&a, 'f');
    alt(&a, 'f');
    CHECK_EQ(ble_forgets, 1);
    CHECK_STR(a.msg, "Forgotten");
    draw(&a);
    CHECK_STR(a.ble_text, "None paired");
    /* With none paired, Forget is not offered. */
    press(&a, E200_KEY_ENTER);
    CHECK_STR(a.dlg_line[0], "No keyboard is paired.");
    alt(&a, 'f');
    CHECK_EQ(ble_forgets, 1);
    CHECK_STR(a.dlg_title, "Bluetooth keyboard");
    press(&a, E200_KEY_ESC);

    CHECK(!e200_setup_app_changed(&a));
    CHECK(file_is(FILE_NAME, "# mine\n"));
    e200_setup_app_close(&a);
    remove(FILE_NAME);
}

/* ---- Time zones ------------------------------------------------------------------ */

static void use_tz(const char *rule)
{
    setenv("TZ", rule, 1);
    tzset();
}

static void test_zones(void)
{
    /* Rules: what the parser takes. */
    CHECK(e200_tz_valid("JST-9"));
    CHECK(e200_tz_valid("IST-5:30"));
    CHECK(e200_tz_valid("<+0545>-5:45"));
    CHECK(e200_tz_valid("EST5EDT"));
    CHECK(e200_tz_valid("CET-1CEST,M3.5.0,M10.5.0/3"));
    CHECK(e200_tz_valid("AAA3BBB2,J60/2,300/-1"));
    CHECK(!e200_tz_valid(""));
    CHECK(!e200_tz_valid("Asia/Tokyo"));
    CHECK(!e200_tz_valid("JS-9"));
    CHECK(!e200_tz_valid("JST"));
    CHECK(!e200_tz_valid("JST-25"));
    CHECK(!e200_tz_valid("CET-1CEST,M13.5.0,M10.5.0"));
    CHECK(!e200_tz_valid("CET-1CEST,M3.5.0"));
    CHECK(!e200_tz_valid("JST-9 "));
    static e200_settings st;
    e200_settings_defaults(&st);
    CHECK(e200_settings_set(&st, "E200_TZ", "JST-9"));
    CHECK(!e200_settings_set(&st, "E200_TZ", "Asia/Tokyo"));
    CHECK_STR(st.tz, "JST-9");
    CHECK(e200_settings_set(&st, "E200_TZ", ""));

    /* Every place's rule is one, found again by itself, and in effect as
     * its offset says in winter in the north (January). */
    for (int i = 0; i < e200_tzone_count; i++) {
        const e200_tzone *z = &e200_tzones[i];
        CHECK(e200_tz_valid(z->rule));
        CHECK(strcmp(e200_tzones[e200_tzone_find(z->rule)].rule, z->rule) == 0);
        CHECK(strncmp(z->offset, "UTC", 3) == 0);
    }
    CHECK_EQ(e200_tzone_find("XYZ1"), -1);

    /* Shown in the zone, daylight saving time included: 2026-01-15 and
     * 2026-07-15, 12:00 UTC. */
    char buf[48];
    e200_datefmt_set(E200_DF_ISO, false);
    use_tz("JST-9");
    e200_datefmt_when(buf, sizeof buf, 1768478400);
    CHECK_STR(buf, "2026-01-15 21:00");
    use_tz("GMT0BST,M3.5.0/1,M10.5.0");
    e200_datefmt_when(buf, sizeof buf, 1768478400);
    CHECK_STR(buf, "2026-01-15 12:00");
    e200_datefmt_when(buf, sizeof buf, 1784116800);
    CHECK_STR(buf, "2026-07-15 13:00");
    use_tz("AEST-10AEDT,M10.1.0,M4.1.0/3"); /* the south: summer in January */
    e200_datefmt_when(buf, sizeof buf, 1768478400);
    CHECK_STR(buf, "2026-01-15 23:00");
    e200_datefmt_when(buf, sizeof buf, 1784116800);
    CHECK_STR(buf, "2026-07-15 22:00");
    use_tz("IST-5:30");
    e200_datefmt_when(buf, sizeof buf, 1768478400);
    CHECK_STR(buf, "2026-01-15 17:30");

    /* Setup: the clock typed is local time in the zone, and the row says
     * which zone. */
    e200_display_profile p;
    CHECK(e200_profile_parse("320x240", &p));
    use_tz("JST-9");
    write_file(FILE_NAME, "E200_TZ=JST-9\n");
    static e200_setup_app a;
    start(&a, &p);
    e200_setup_app_set_clock(&a, clock_now, clock_set);
    draw(&a);
    CHECK(strstr(a.clock_text, " JST") != NULL);
    CHECK(e200_setup_app_choose(&a, "Date, time"));
    press(&a, E200_KEY_ENTER);
    CHECK(strstr(a.dlg_line[0], "JST") != NULL);
    e200_dialog_set_text(&a.dlg, 0, "2026-01-15");
    e200_dialog_set_text(&a.dlg, 1, "21:00");
    press(&a, E200_KEY_F10);
    CHECK(set_to == 1768478400); /* 12:00 UTC */

    /* The list: it opens on the zone set, a letter jumps, Enter takes it. */
    CHECK(e200_setup_app_choose(&a, "E200_TZ"));
    press(&a, E200_KEY_ENTER);
    CHECK(a.picking);
    CHECK_STR(e200_tzones[a.pick_sel].place, "Tokyo");
    draw(&a);
    type(&a, "p"); /* the next place with P after Tokyo, then round */
    CHECK_STR(e200_tzones[a.pick_sel].place, "Phoenix");
    type(&a, "p");
    CHECK_STR(e200_tzones[a.pick_sel].place, "Paris, Berlin, Rome");
    press(&a, E200_KEY_ESC); /* Esc keeps what was set */
    CHECK(!a.picking && !e200_setup_app_changed(&a));
    press(&a, E200_KEY_ENTER);
    type(&a, "pp");
    press(&a, E200_KEY_ENTER);
    CHECK(!a.picking && e200_setup_app_changed(&a));
    /* Other...: a rule typed, checked. */
    press(&a, E200_KEY_ENTER);
    press(&a, E200_KEY_END);
    press(&a, E200_KEY_ENTER);
    CHECK(!a.picking && a.dlg_kind != 0);
    CHECK_STR(e200_dialog_text(&a.dlg, 0), "CET-1CEST,M3.5.0,M10.5.0/3");
    e200_dialog_set_text(&a.dlg, 0, "Europe/Paris");
    press(&a, E200_KEY_F10);
    CHECK(a.dlg_kind != 0);
    e200_dialog_set_text(&a.dlg, 0, "<+0545>-5:45");
    press(&a, E200_KEY_F10);
    CHECK_EQ(a.dlg_kind, 0);
    press(&a, E200_KEY_F10);
    CHECK(file_is(FILE_NAME, "E200_TZ=<+0545>-5:45\n"));
    /* A rule not in the list opens the list on Other. */
    press(&a, E200_KEY_ENTER);
    CHECK_EQ(a.pick_sel, e200_tzone_count);
    press(&a, E200_KEY_ESC);
    e200_setup_app_close(&a);
    remove(FILE_NAME);
    use_tz("UTC0");
}

int main(void)
{
    test_update();
    test_app();
    test_host();
    test_datefmt();
    test_new_settings();
    test_lock();
    test_setup_rows();
    test_setup_ink();
    test_setup_levels();
    test_setup_rotation();
    test_setup_firmware();
    test_setup_ble();
    test_zones();
    return check_report("test_settings");
}
