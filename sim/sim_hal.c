#include "sim.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <time.h>

#include "e200/hal.h"
#include "e200/speech.h"
#include "e200/utf8.h"

#define QUEUE_LEN  64

static sim_config cfg;
static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static int rotation; /* the window's picture turned, in degrees: 0 or 180 */

static e200_key_event queue[QUEUE_LEN];
static int q_head, q_count;

static void push(e200_key key, uint32_t ch, uint8_t mods)
{
    if (q_count == QUEUE_LEN) return; /* drop when full */
    queue[(q_head + q_count) % QUEUE_LEN] = (e200_key_event){key, ch, mods};
    q_count++;
}

static bool pop(e200_key_event *ev)
{
    if (q_count == 0) return false;
    *ev = queue[q_head];
    q_head = (q_head + 1) % QUEUE_LEN;
    q_count--;
    return true;
}

static void present(void)
{
    SDL_RenderClear(renderer);
    if (rotation == 180)
        SDL_RenderCopyEx(renderer, texture, NULL, NULL, 0.0, NULL,
                         (SDL_RendererFlip)(SDL_FLIP_HORIZONTAL | SDL_FLIP_VERTICAL));
    else
        SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

bool sim_init(const sim_config *config)
{
    cfg = *config;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0"); /* nearest neighbour */

    char title[96];
    snprintf(title, sizeof title, "ESPuur200 simulator - %ux%u", (unsigned)cfg.profile.width,
             (unsigned)cfg.profile.height);
    window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              cfg.profile.width * cfg.scale, cfg.profile.height * cfg.scale, 0);
    if (!window) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return false;
    }
    renderer = SDL_CreateRenderer(window, -1, 0);
    if (!renderer) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        return false;
    }
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                cfg.profile.width, cfg.profile.height);
    if (!texture) {
        fprintf(stderr, "SDL_CreateTexture failed: %s\n", SDL_GetError());
        return false;
    }
    SDL_StartTextInput();
    return true;
}

void sim_shutdown(void)
{
    if (texture) SDL_DestroyTexture(texture);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    texture = NULL;
    renderer = NULL;
    window = NULL;
    SDL_Quit();
}

/* ---- Display ---------------------------------------------------------- */

const e200_display_profile *e200_hal_display_profile(void)
{
    return &cfg.profile;
}

/* With E200_SIM_FLUSH_LOG set, each flush that changes pixels is logged
 * with the rows it changed: on e-paper each such flush is a visible
 * refresh, so a screen that changes with no key pressed costs one each
 * time (docs/dev/software/Dev-Architecture-Overview.md, "Display profiles"). */
static void log_flush(const e200_fb *fb, bool new_screen)
{
    static int on = -1;
    static uint8_t *last;
    static size_t last_size;
    if (on < 0) on = getenv("E200_SIM_FLUSH_LOG") != NULL;
    if (!on) return;
    /* A row of the framebuffer's storage: both planes, or the pixels. */
    size_t row_bytes = fb->format == E200_FB_FORMAT_GREY2 ? 2 * (size_t)fb->stride : fb->stride;
    size_t size = (size_t)fb->height * row_bytes;
    if (last_size != size) {
        free(last);
        last = calloc(1, size);
        last_size = last ? size : 0;
        if (!last) return;
    }
    int y0 = -1, y1 = -1;
    for (int y = 0; y < fb->height; y++) {
        uint8_t *was = last + (size_t)y * row_bytes;
        const uint8_t *now = fb->format == E200_FB_FORMAT_GREY2
                                 ? fb->hi + (size_t)y * fb->stride
                                 : (const uint8_t *)(fb->rgb + (size_t)y * fb->width);
        bool same = memcmp(was, now, fb->stride) == 0;
        if (fb->format == E200_FB_FORMAT_GREY2)
            same = same &&
                   memcmp(was + fb->stride, fb->lo + (size_t)y * fb->stride, fb->stride) == 0;
        if (same) continue;
        if (y0 < 0) y0 = y;
        y1 = y;
        memcpy(was, now, fb->stride);
        if (fb->format == E200_FB_FORMAT_GREY2)
            memcpy(was + fb->stride, fb->lo + (size_t)y * fb->stride, fb->stride);
    }
    if (y0 < 0) return;
    fprintf(stderr, "[flush] %llu ms: rows %d-%d%s\n", (unsigned long long)e200_hal_millis(), y0,
            y1, new_screen ? ", new screen" : "");
}

static bool new_screen_asked;

void e200_hal_display_flush(const e200_fb *fb, e200_rect dirty)
{
    (void)dirty; /* the simulator redraws the whole window */
    log_flush(fb, new_screen_asked);
    new_screen_asked = false;
    void *pixels;
    int pitch;
    if (SDL_LockTexture(texture, NULL, &pixels, &pitch) != 0) return;
    for (int y = 0; y < fb->height; y++) {
        uint32_t *dst = (uint32_t *)((uint8_t *)pixels + (size_t)y * (size_t)pitch);
        /* The colours as they are: the shades in the LCD boards' greys
         * (ADR-0006), or full colour with --colour. */
        for (int x = 0; x < fb->width; x++) dst[x] = 0xFF000000u | e200_fb_get_pixel(fb, x, y);
    }
    SDL_UnlockTexture(texture);
    present();
}

/* The window shows every flush whole: nothing to clear. Only the flush
 * log notes it. */
void e200_hal_display_new_screen(void)
{
    new_screen_asked = true;
}

void e200_hal_display_refresh(void)
{
    if (getenv("E200_SIM_FLUSH_LOG"))
        fprintf(stderr, "[flush] %llu ms: full refresh asked for\n",
                (unsigned long long)e200_hal_millis());
}

/* ---- Keyboard --------------------------------------------------------- */

static uint8_t mods_from_sdl(Uint16 m)
{
    uint8_t out = 0;
    if (m & KMOD_SHIFT) out |= E200_MOD_SHIFT;
    if (m & KMOD_CTRL) out |= E200_MOD_CTRL;
    if (m & KMOD_ALT) out |= E200_MOD_ALT;
    return out;
}

static e200_key special_from_sdl(SDL_Keycode sym)
{
    switch (sym) {
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return E200_KEY_ENTER;
    case SDLK_ESCAPE: return E200_KEY_ESC;
    case SDLK_BACKSPACE: return E200_KEY_BACKSPACE;
    case SDLK_TAB: return E200_KEY_TAB;
    case SDLK_DELETE: return E200_KEY_DELETE;
    case SDLK_INSERT: return E200_KEY_INSERT;
    case SDLK_UP: return E200_KEY_UP;
    case SDLK_DOWN: return E200_KEY_DOWN;
    case SDLK_LEFT: return E200_KEY_LEFT;
    case SDLK_RIGHT: return E200_KEY_RIGHT;
    case SDLK_HOME: return E200_KEY_HOME;
    case SDLK_END: return E200_KEY_END;
    case SDLK_PAGEUP: return E200_KEY_PAGE_UP;
    case SDLK_PAGEDOWN: return E200_KEY_PAGE_DOWN;
    case SDLK_APPLICATION:
    case SDLK_MENU: return E200_KEY_MENU;
    case SDLK_F1: return E200_KEY_F1;
    case SDLK_F2: return E200_KEY_F2;
    case SDLK_F3: return E200_KEY_F3;
    case SDLK_F4: return E200_KEY_F4;
    case SDLK_F5: return E200_KEY_F5;
    case SDLK_F6: return E200_KEY_F6;
    case SDLK_F7: return E200_KEY_F7;
    case SDLK_F8: return E200_KEY_F8;
    case SDLK_F9: return E200_KEY_F9;
    case SDLK_F10: return E200_KEY_F10;
    case SDLK_F13: return E200_KEY_APP1;
    case SDLK_F14: return E200_KEY_APP2;
    case SDLK_F15: return E200_KEY_APP3;
    case SDLK_F16: return E200_KEY_APP4;
    case SDLK_F17: return E200_KEY_APP5;
    case SDLK_F18: return E200_KEY_APP6;
    case SDLK_F19: return E200_KEY_APP7;
    case SDLK_F20: return E200_KEY_APPS;
    case SDLK_F21: return E200_KEY_CAPTURE;
    case SDLK_F22: return E200_KEY_MEMO;
    case SDLK_F23: return E200_KEY_REC_ON;
    case SDLK_F24: return E200_KEY_REC_OFF;
    default: return E200_KEY_NONE;
    }
}

/* Alt is down, and no other key has been since it went down. */
static bool alt_alone;

static void handle_event(const SDL_Event *e)
{
    switch (e->type) {
    case SDL_QUIT:
        push(E200_KEY_QUIT, 0, 0);
        break;
    case SDL_WINDOWEVENT:
        if (e->window.event == SDL_WINDOWEVENT_EXPOSED) present();
        break;
    case SDL_TEXTINPUT: {
        /* Plain typing arrives here, already translated by the host layout. */
        const char *p = e->text.text, *end = p + strlen(p);
        while (p < end) {
            uint32_t cp = e200_utf8_next(&p, end);
            if (cp >= 0x20 && cp != E200_REPLACEMENT_CHAR) push(E200_KEY_CHAR, cp, 0);
        }
        break;
    }
    case SDL_KEYUP:
        /* Alt pressed and let go with nothing else: the menu key. */
        if ((e->key.keysym.sym == SDLK_LALT || e->key.keysym.sym == SDLK_RALT) && alt_alone)
            push(E200_KEY_MENU, 0, 0);
        alt_alone = false;
        break;
    case SDL_KEYDOWN: {
        uint8_t mods = mods_from_sdl(e->key.keysym.mod);
        SDL_Keycode sym = e->key.keysym.sym;
        if (!e->key.repeat)
            alt_alone = (sym == SDLK_LALT || sym == SDLK_RALT) &&
                        !(e->key.keysym.mod & (KMOD_SHIFT | KMOD_CTRL | KMOD_GUI));
        e200_key special = special_from_sdl(sym);
        /* The keys a Japanese keyboard has for switching input: Hankaku/
         * Zenkaku, Katakana/Hiragana, and Kana on a Mac. */
        SDL_Scancode scan = e->key.keysym.scancode;
        if (scan == SDL_SCANCODE_LANG5 || scan == SDL_SCANCODE_INTERNATIONAL2 ||
            scan == SDL_SCANCODE_LANG1)
            special = E200_KEY_KANA;
        /* A desktop keyboard has no F13-F22: Ctrl+Alt+1 to 7 are the app
         * keys, Ctrl+Alt+8 the launcher, Ctrl+Alt+9 the capture key and
         * Ctrl+Alt+0 the memo key, as Fn and a digit on the device's
         * keyboard. */
        if ((mods & (E200_MOD_CTRL | E200_MOD_ALT)) == (E200_MOD_CTRL | E200_MOD_ALT) &&
            sym >= SDLK_0 && sym <= SDLK_9) {
            special = sym == SDLK_0   ? E200_KEY_MEMO
                      : sym == SDLK_9 ? E200_KEY_CAPTURE
                      : sym == SDLK_8 ? E200_KEY_APPS
                                      : (e200_key)(E200_KEY_APP1 + (sym - SDLK_1));
            mods = 0;
        }
        /* And Ctrl+Alt+[ and ] a long recording on and off (F23, F24). */
        if ((mods & (E200_MOD_CTRL | E200_MOD_ALT)) == (E200_MOD_CTRL | E200_MOD_ALT) &&
            (sym == SDLK_LEFTBRACKET || sym == SDLK_RIGHTBRACKET)) {
            special = sym == SDLK_LEFTBRACKET ? E200_KEY_REC_ON : E200_KEY_REC_OFF;
            mods = 0;
        }
        if (special != E200_KEY_NONE) {
            push(special, 0, mods);
        } else if ((mods & (E200_MOD_CTRL | E200_MOD_ALT)) && sym >= 0x20 && sym <= 0x7E) {
            /* Ctrl and Alt chords produce no text input, so report them here. */
            push(E200_KEY_CHAR, (uint32_t)sym, mods);
        }
        break;
    }
    default:
        break;
    }
}

/* The key script of the window's run (sim.h): due keys into the queue. */
static size_t script_at;
static Uint64 script_next;

static void feed_script(void)
{
    Uint64 now = SDL_GetTicks64();
    while (script_at < cfg.script_count && now >= script_next) {
        e200_key_event k = cfg.script[script_at++];
        if (k.key == E200_KEY_NONE) {
            script_next = now + 1000;
            return;
        }
        push(k.key, k.ch, k.mods);
        script_next = now + 30;
    }
}

bool e200_hal_key_wait(e200_key_event *ev, int timeout_ms)
{
    Uint64 start = SDL_GetTicks64();
    if (timeout_ms == 0) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) handle_event(&e);
    }
    for (;;) {
        feed_script();
        if (pop(ev)) return true;
        if (cfg.exit_after_ms > 0 && SDL_GetTicks64() >= (Uint64)cfg.exit_after_ms) {
            cfg.exit_after_ms = 0; /* ask once, like closing the window */
            *ev = (e200_key_event){E200_KEY_QUIT, 0, 0};
            return true;
        }
        int wait = script_at < cfg.script_count ? 10 : 50;
        if (timeout_ms >= 0) {
            Uint64 elapsed = SDL_GetTicks64() - start;
            if (elapsed >= (Uint64)timeout_ms) return false;
            Uint64 left = (Uint64)timeout_ms - elapsed;
            if (left < (Uint64)wait) wait = (int)left;
        }
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, wait)) {
            handle_event(&e);
            while (SDL_PollEvent(&e)) handle_event(&e);
        }
    }
}

/* ---- Clock, storage, network ------------------------------------------ */

uint64_t e200_hal_millis(void)
{
    return SDL_GetTicks64();
}

/* Setup's clock moves the simulator's own time, never the desktop's. */
static int64_t clock_offset;

int64_t e200_hal_unix_time(void)
{
    return (int64_t)time(NULL) + clock_offset;
}

bool e200_hal_set_time(int64_t unix_s)
{
    clock_offset = unix_s - (int64_t)time(NULL);
    return true;
}

/* ---- Audio in: the desktop's default microphone through SDL ------------- */

static SDL_AudioDeviceID mic_dev;

/* E200_SIM_MIC=FILE.wav: the microphone plays that file (16-bit mono at the
 * rate asked, after a 44-byte header) in real time, then silence; for
 * checking memos and dictation with speech known beforehand. */
static FILE *mic_file;
static Uint64 mic_t0;
static uint64_t mic_given;
static int mic_rate;

/* ---- Sound out ---- */

static SDL_AudioDeviceID spk_dev, tone_dev;
static SDL_atomic_t spk_on, mic_on, spk_taken;
static SDL_atomic_t volume = {6};
static int spk_rate;
/* E200_SIM_SPEAKER=FILE: what plays goes to that file instead, as raw
 * 16-bit samples before the volume, in real time; for checks without
 * anyone listening. */
static FILE *spk_file;
static Uint64 spk_t0;
static uint64_t spk_given;

static SDL_AudioDeviceID open_out(int rate)
{
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return 0;
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = rate;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 512;
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (dev) SDL_PauseAudioDevice(dev, 0);
    else fprintf(stderr, "no speaker: %s\n", SDL_GetError());
    return dev;
}

static bool spk_start(int rate)
{
    if (SDL_AtomicGet(&mic_on) || !SDL_AtomicCAS(&spk_on, 0, 1)) return false;
    SDL_AtomicSet(&spk_taken, 0);
    const char *path = getenv("E200_SIM_SPEAKER");
    spk_file = path && *path ? fopen(path, "wb") : NULL;
    spk_rate = rate;
    spk_t0 = SDL_GetTicks64();
    spk_given = 0;
    if (!spk_file) spk_dev = open_out(rate);
    if (spk_file || spk_dev) return true;
    SDL_AtomicSet(&spk_on, 0);
    return false;
}

/* The samples not heard yet. */
static uint64_t spk_waiting(void)
{
    if (!spk_file) return SDL_GetQueuedAudioSize(spk_dev) / 2;
    uint64_t heard = (SDL_GetTicks64() - spk_t0) * (uint64_t)spk_rate / 1000u;
    if (heard > spk_given) { /* it ran dry */
        spk_t0 = SDL_GetTicks64();
        spk_given = 0;
        return 0;
    }
    return spk_given - heard;
}

static int spk_write(const int16_t *buf, size_t n, int timeout_ms)
{
    Uint64 end = SDL_GetTicks64() + (Uint64)timeout_ms;
    while (spk_waiting() > (uint64_t)spk_rate / 8) {
        if (SDL_AtomicGet(&spk_taken)) return -1;
        if (SDL_GetTicks64() >= end) return 0;
        SDL_Delay(5);
    }
    if (SDL_AtomicGet(&spk_taken)) return -1;
    if (spk_file) {
        spk_given += n;
        fwrite(buf, 2, n, spk_file);
        return (int)n;
    }
    int16_t out[256];
    if (n > SDL_arraysize(out)) n = SDL_arraysize(out);
    int gain = e200_volume_gain(SDL_AtomicGet(&volume));
    for (size_t i = 0; i < n; i++) out[i] = (int16_t)(buf[i] * gain / 32768);
    return SDL_QueueAudio(spk_dev, out, (Uint32)(n * 2)) == 0 ? (int)n : -1;
}

static void spk_stop(bool drain)
{
    while (drain && spk_waiting() > 0 && !SDL_AtomicGet(&spk_taken)) SDL_Delay(5);
    if (spk_file) fclose(spk_file);
    spk_file = NULL;
    if (spk_dev) SDL_CloseAudioDevice(spk_dev);
    spk_dev = 0;
    SDL_AtomicSet(&spk_on, 0);
}

const e200_speaker_ops *e200_hal_speaker(void)
{
    static const e200_speaker_ops ops = {spk_start, spk_write, spk_stop};
    return &ops;
}

/* The level lasts as long as the run. */
int e200_hal_volume(int delta)
{
    int level = SDL_AtomicGet(&volume);
    if (delta == 0) return level;
    level += delta;
    if (level < 0) level = 0;
    if (level > E200_VOLUME_MAX) level = E200_VOLUME_MAX;
    SDL_AtomicSet(&volume, level);
    if (level > 0 && !SDL_AtomicGet(&spk_on) && !SDL_AtomicGet(&mic_on)) {
        static int16_t tone[24000 / 10];
        if (!tone_dev) tone_dev = open_out(24000);
        e200_volume_tone(tone, SDL_arraysize(tone), 24000, level);
        if (tone_dev) {
            SDL_ClearQueuedAudio(tone_dev);
            SDL_QueueAudio(tone_dev, tone, sizeof tone);
        }
    }
    return level;
}

static bool mic_open(int rate)
{
    const char *path = getenv("E200_SIM_MIC");
    if (path && *path) {
        mic_file = fopen(path, "rb");
        if (!mic_file || fseek(mic_file, 44, SEEK_SET) != 0) {
            fprintf(stderr, "E200_SIM_MIC: cannot read %s\n", path);
            if (mic_file) fclose(mic_file);
            mic_file = NULL;
            return false;
        }
        mic_t0 = SDL_GetTicks64();
        mic_given = 0;
        mic_rate = rate;
        return true;
    }
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = rate;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 512;
    mic_dev = SDL_OpenAudioDevice(NULL, 1, &want, &have, 0);
    if (!mic_dev) {
        fprintf(stderr, "no microphone: %s\n", SDL_GetError());
        return false;
    }
    SDL_PauseAudioDevice(mic_dev, 0);
    return true;
}

/* What plays gives way, as on the boards. */
static bool mic_start(int rate)
{
    SDL_AtomicSet(&mic_on, 1);
    SDL_AtomicSet(&spk_taken, 1);
    for (int i = 0; i < 100 && SDL_AtomicGet(&spk_on); i++) SDL_Delay(5);
    if (mic_open(rate)) return true;
    SDL_AtomicSet(&mic_on, 0);
    return false;
}

/* From the recorder's thread; SDL's queue is locked by SDL. */
static int mic_read(int16_t *buf, size_t n, int timeout_ms)
{
    Uint64 end = SDL_GetTicks64() + (Uint64)timeout_ms;
    if (mic_file) {
        for (;;) {
            uint64_t due = (SDL_GetTicks64() - mic_t0) * (uint64_t)mic_rate / 1000u;
            if (due > mic_given) {
                size_t k = due - mic_given < n ? (size_t)(due - mic_given) : n;
                size_t got = fread(buf, sizeof *buf, k, mic_file);
                for (size_t i = got; i < k; i++) buf[i] = 0; /* after the end: silence */
                mic_given += k;
                return (int)k;
            }
            if (SDL_GetTicks64() >= end) return 0;
            SDL_Delay(5);
        }
    }
    for (;;) {
        Uint32 queued = SDL_GetQueuedAudioSize(mic_dev);
        if (queued >= 2) {
            Uint32 want = (Uint32)(n * 2);
            if (want > queued) want = queued & ~1u;
            return (int)(SDL_DequeueAudio(mic_dev, buf, want) / 2);
        }
        if (SDL_GetTicks64() >= end) return 0;
        SDL_Delay(5);
    }
}

static void mic_stop(void)
{
    if (mic_file) fclose(mic_file);
    mic_file = NULL;
    if (mic_dev) SDL_CloseAudioDevice(mic_dev);
    mic_dev = 0;
    SDL_AtomicSet(&mic_on, 0);
}

static const e200_audio_ops sim_mic = {mic_start, mic_read, mic_stop};

/* The desktop's stacks are all alike. */
void e200_hal_slow_stacks(bool slow)
{
    (void)slow;
}

const e200_audio_ops *e200_hal_audio(void)
{
    return &sim_mic;
}

void e200_hal_random(void *buf, size_t n)
{
    FILE *f = fopen("/dev/urandom", "rb");
    size_t got = f ? fread(buf, 1, n, f) : 0;
    if (f) fclose(f);
    /* No /dev/urandom: the time and the C library's generator, which is
     * still enough for an ID that only has to differ from the others. */
    static bool seeded;
    if (got < n && !seeded) {
        srand((unsigned)time(NULL) ^ (unsigned)SDL_GetTicks());
        seeded = true;
    }
    for (unsigned char *p = buf; got < n; got++) p[got] = (unsigned char)(rand() >> 7);
}

/* The desktop never powers down. */
bool e200_hal_power_down_due(void)
{
    return false;
}

void e200_hal_power_down(bool saved)
{
    (void)saved;
}

/* The simulator does not restart itself: settings saved are read when it
 * is started again. */
bool e200_hal_can_restart(void)
{
    return false;
}

void e200_hal_restart(void) {}

/* The simulator has no power states. */
void e200_hal_power_timeouts(int screen_off_s, int standby_min)
{
    (void)screen_off_s;
    (void)standby_min;
}

const char *e200_hal_storage_root(void)
{
    return cfg.root ? cfg.root : ".";
}

bool e200_hal_storage_free(const char *path, uint64_t *out)
{
    struct statvfs st;
    if (statvfs(path, &st) != 0) return false;
    *out = (uint64_t)st.f_bavail * (uint64_t)st.f_frsize;
    return true;
}

const char *e200_hal_settings_file(void)
{
    return cfg.settings;
}

const char *e200_hal_dict_file(void)
{
    return cfg.dict;
}

void e200_hal_dict_cache(unsigned *blocks, unsigned *rows)
{
    /* As on the CoreS3-SE, so that the simulator reads the same. */
    *blocks = 384;
    *rows = 640;
}

const char *e200_hal_learn_file(void)
{
    return cfg.learn;
}

const char *e200_hal_session_file(void)
{
    return cfg.session;
}

/* Beside the session file: session-1234abcd.txt keeps its front app in
 * session-1234abcd-front.txt. */
const char *e200_hal_front_file(void)
{
    static char path[1100];
    if (!cfg.session) return NULL;
    size_t n = strlen(cfg.session);
    if (n >= 4 && strcmp(cfg.session + n - 4, ".txt") == 0)
        snprintf(path, sizeof path, "%.*s-front.txt", (int)(n - 4), cfg.session);
    else
        snprintf(path, sizeof path, "%s-front", cfg.session);
    return path;
}

/* Beside the session file too: session-1234abcd-calc.txt. */
const char *e200_hal_calc_file(void)
{
    static char path[1100];
    if (!cfg.session) return NULL;
    size_t n = strlen(cfg.session);
    if (n >= 4 && strcmp(cfg.session + n - 4, ".txt") == 0)
        snprintf(path, sizeof path, "%.*s-calc.txt", (int)(n - 4), cfg.session);
    else
        snprintf(path, sizeof path, "%s-calc", cfg.session);
    return path;
}

int e200_hal_brightness(int delta)
{
    (void)delta;
    return -1; /* the desktop's screen is the desktop's to set */
}

/* The simulator never idles. */
bool e200_hal_power_idle(void)
{
    return false;
}

int e200_hal_ink_style(int style)
{
    (void)style;
    return -1; /* the window is no e-paper */
}

/* The window turns as a board's panel would; --screenshot saves the
 * framebuffer as the core drew it, as a board's screen dump does. */
int e200_hal_display_rotation(int degrees)
{
    if (degrees == 0 || degrees == 180) {
        rotation = degrees;
        if (renderer) present();
    }
    return rotation;
}

/* E200_SIM_FIRMWARE=VERSION: Setup shows that version and the day the
 * simulator was built, as a board shows its firmware's. Without it Setup
 * leaves the part out. */
const e200_firmware *e200_hal_firmware(void)
{
    static e200_firmware fw = {NULL, __DATE__};
    fw.version = getenv("E200_SIM_FIRMWARE");
    return fw.version ? &fw : NULL;
}

/* E200_SIM_BLE=NAME: a Bluetooth keyboard of that name, paired and
 * connected, for Setup's Bluetooth row. Pair opens the window that no
 * keyboard comes into (the one there is let go meanwhile and back after
 * it), Forget forgets it. Without it the simulator has no Bluetooth
 * keyboard, and Setup leaves the row out. */
static struct {
    int read; /* 0 not yet, 1 none, 2 there */
    char name[40];
    bool paired;
    uint64_t pair_until;
} sim_ble;

bool e200_hal_ble_kbd_state(e200_ble_kbd_state *st)
{
    memset(st, 0, sizeof *st);
    if (!sim_ble.read) {
        const char *name = getenv("E200_SIM_BLE");
        sim_ble.read = name ? 2 : 1;
        if (name) {
            snprintf(sim_ble.name, sizeof sim_ble.name, "%s", name);
            sim_ble.paired = true;
        }
    }
    if (sim_ble.read != 2) return false;
    uint64_t now = e200_hal_millis();
    if (sim_ble.pair_until > now) st->pairing_s = (int)((sim_ble.pair_until - now + 999) / 1000);
    st->paired = sim_ble.paired ? 1 : 0;
    st->connected = sim_ble.paired && !st->pairing_s;
    if (sim_ble.paired) snprintf(st->name, sizeof st->name, "%s", sim_ble.name);
    return true;
}

void e200_hal_ble_kbd_forget(void)
{
    sim_ble.paired = false;
    sim_ble.pair_until = 0;
}

void e200_hal_ble_kbd_pair(void)
{
    if (sim_ble.read == 2) sim_ble.pair_until = e200_hal_millis() + 2 * 60 * 1000;
}

int e200_hal_battery(bool *charging)
{
    *charging = false;
    return -1; /* a desktop: no battery to show */
}

bool e200_hal_memory(size_t *free_bytes, size_t *total_bytes)
{
    (void)free_bytes;
    (void)total_bytes;
    return false; /* the desktop's memory says nothing about the device's */
}

/* The simulator uses the host's network whatever --net says; --net only
 * changes what the status row shows, and whether the editor thinks it is
 * online. */
static e200_net_status net = {E200_WIFI_UP, -50, E200_TAILNET_NONE};

void sim_set_net(const e200_net_status *status)
{
    net = *status;
}

e200_net_state e200_hal_net_state(void)
{
    switch (net.wifi) {
    case E200_WIFI_UP: return E200_NET_UP;
    case E200_WIFI_CONNECTING: return E200_NET_CONNECTING;
    default: return E200_NET_DOWN;
    }
}

void e200_hal_net_status(e200_net_status *out)
{
    *out = net;
    if (out->wifi != E200_WIFI_UP) out->rssi = 0;
}

const e200_tls_ops *e200_hal_tls(void)
{
#ifdef E200_SIM_TLS
    return sim_tls();
#else
    return NULL;
#endif
}

const e200_ssh_ops *e200_hal_ssh(void)
{
#ifdef E200_SIM_SSH
    return sim_ssh();
#else
    return NULL;
#endif
}

const char *e200_hal_known_hosts_file(void)
{
    return cfg.known_hosts;
}

const char *e200_hal_ssh_config_file(void)
{
    return cfg.ssh_config;
}
