/* Hardware layer. Everything in core/ is portable C and reaches the outside
 * world only through the functions declared here, the C standard library,
 * and (for files and sockets) the POSIX-style calls that both a desktop OS
 * and ESP-IDF provide.
 *
 * Each target supplies one implementation: sim/ for the desktop simulator,
 * and later a port for the device. */
#ifndef E200_HAL_H
#define E200_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/fb.h"
#include "e200/fs.h"
#include "e200/profile.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Display ---------------------------------------------------------- */

/* The panel this target drives. Constant for the life of the program. */
const e200_display_profile *e200_hal_display_profile(void);

/* Show the framebuffer. Only `dirty` has changed since the previous flush;
 * a driver may refresh more than that but never needs to. */
void e200_hal_display_flush(const e200_fb *fb, e200_rect dirty);

/* The next flush shows a new screen: another app, or the lock, in place of
 * the last. A panel that keeps traces of earlier images (e-paper) may
 * clear them with a full refresh then; others ignore it. */
void e200_hal_display_new_screen(void);

/* Clear what earlier images left on the glass now: a full refresh of the
 * screen as it is, on a panel that keeps such traces (e-paper); others
 * ignore it, and so does a panel in the middle of one. The run loop calls
 * it for Ctrl+Alt+R, which the keyboards send for Fn+Space. */
void e200_hal_display_refresh(void);

/* Step the display's brightness by `delta` levels (0 only reads it),
 * staying within the target's range, and keep the level for the next
 * start. Returns the level now, from 1 (the dimmest) up, or -1 when the
 * target cannot change it. The run loop calls it for Ctrl+Alt+'+' and
 * Ctrl+Alt+'-'. */
int e200_hal_brightness(int delta);

/* How an e-paper panel shows a change (Setup's Display, E200_INK):
 * crisp, each character black at once, or soft, appearing a little
 * sooner and turning black a moment later. A style below 0 only reads
 * it. Returns the style now, or -1 when the target has no such choice
 * (an LCD, the simulator), which Setup then does not offer. */
#define E200_INK_CRISP 0
#define E200_INK_SOFT  1
int e200_hal_ink_style(int style);

/* Turn the picture on the panel by `degrees` (E200_ROTATION, Setup's
 * Display): 0, as the board is built, or 180, upside down, for a board
 * held or mounted the other way up. The framebuffer and the screen dump
 * stay as the core draws them; only the panel (and a touch panel's
 * positions) turn. Below 0 only reads it. A turn the target cannot do is
 * left as it was. Returns the turn now, or -1 when the target cannot turn
 * at all, which Setup then does not offer. After a change the driver no
 * longer trusts what it last sent, and the next flush of the whole
 * framebuffer puts all of it up turned. */
int e200_hal_display_rotation(int degrees);

/* ---- The firmware (Setup's Firmware rows) ------------------------------ */

typedef struct {
    const char *version; /* git describe's, so a release's tag: "v0.1.0" */
    const char *built;   /* the day, as __DATE__ has it ("Dec 29 2026"), or "" */
} e200_firmware;

/* The firmware running, or NULL on a target that is none (the simulator,
 * the web demo), where Setup leaves its part out. */
const e200_firmware *e200_hal_firmware(void);

/* ---- Bluetooth keyboard (Setup's Bluetooth row) ------------------------ */

typedef struct {
    int paired;     /* keyboards paired with the device (one, as a rule) */
    bool connected; /* one of them is connected and typing now */
    /* The keyboard connected, or else the one paired last; "" when its
     * name is not known (paired before the device kept names). */
    char name[40];
    int pairing_s;  /* seconds left to pair a new keyboard (Pair), 0 for none */
} e200_ble_kbd_state;

/* The Bluetooth LE keyboard's state. False when the target has none
 * running (left out of the build, or out of E200_KEYBOARD_SOURCE): Setup
 * then leaves its row out. */
bool e200_hal_ble_kbd_state(e200_ble_kbd_state *st);
/* Forget every keyboard paired, dropping the one connected. No keyboard
 * is paired again until Pair, or until the first two minutes after the
 * next start: a keyboard keeps its half of the pairing and may ask. */
void e200_hal_ble_kbd_forget(void);
/* For two minutes, take a new keyboard in pairing mode, letting the one
 * connected go and passing over those paired. Once a new one is paired
 * the others are forgotten; if none is, the paired ones come back. */
void e200_hal_ble_kbd_pair(void);

/* ---- Keyboard --------------------------------------------------------- */

typedef enum {
    E200_KEY_NONE = 0,
    E200_KEY_CHAR, /* a printable character; see e200_key_event.ch */
    E200_KEY_ENTER,
    E200_KEY_ESC,
    E200_KEY_BACKSPACE,
    E200_KEY_TAB,
    E200_KEY_DELETE,
    E200_KEY_INSERT,
    E200_KEY_UP,
    E200_KEY_DOWN,
    E200_KEY_LEFT,
    E200_KEY_RIGHT,
    E200_KEY_HOME,
    E200_KEY_END,
    E200_KEY_PAGE_UP,
    E200_KEY_PAGE_DOWN,
    E200_KEY_MENU,
    E200_KEY_F1,
    E200_KEY_F2,
    E200_KEY_F3,
    E200_KEY_F4,
    E200_KEY_F5,
    E200_KEY_F6,
    E200_KEY_F7,
    E200_KEY_F8,
    E200_KEY_F9,
    E200_KEY_F10,
    /* The HP 200LX's "&..." key (the launcher) and its app keys, sent as
     * F20 and F13-F19 (HID usages 0x6F and 0x68-0x6E, xterm's \033[34~ and
     * \033[25~ to \033[33~): Sym+& on the Tab5 Keyboard, Fn+8 and Fn+1 to
     * Fn+7 on the ZMK keyboard. The app host keeps them (host.h). */
    E200_KEY_APPS,
    E200_KEY_APP1,
    E200_KEY_APP2,
    E200_KEY_APP3,
    E200_KEY_APP4,
    E200_KEY_APP5,
    E200_KEY_APP6,
    E200_KEY_APP7,
    /* Starts a capture from any app (capture_app.h), and in the capture
     * box ends it: F21 (HID usage 0x70, kitty's CSI 57384 u), Fn+9 on the
     * ZMK keyboard, Sym+C on the Tab5 Keyboard, Ctrl+Alt+9 on a desktop.
     * The app host keeps it (host.h). */
    E200_KEY_CAPTURE,
    /* Starts a voice memo from any app, and stops it at the next press
     * (capture_app.h): F22 (HID usage 0x71, kitty's CSI 57385 u), Fn+0 on
     * the ZMK keyboard, Sym+V on the Tab5 Keyboard, Ctrl+Alt+0 on a
     * desktop. A memo button sends it when pressed and again when let go,
     * which makes it push to talk. The app host keeps it (host.h). */
    E200_KEY_MEMO,
    /* A long recording starts and stops (capture_app.h): the slide switch
     * planned for the device sends RecOn when moved on and RecOff when
     * moved off. F23 and F24 (HID 0x72 and 0x73, kitty's CSI 57386 u and
     * 57387 u), Fn+- and Fn+= on the ZMK keyboard, Sym+R and Sym+T on the
     * Tab5 Keyboard, Ctrl+Alt+[ and Ctrl+Alt+] on a desktop. Kept by the
     * app host (host.h). */
    E200_KEY_REC_ON,
    E200_KEY_REC_OFF,
    E200_KEY_KANA, /* switches Japanese input on and off */
    /* The screen off now, as after E200_SCREEN_OFF without a key (short
     * idle); the next key brings it back. HID usage 0x66 (Keyboard Power),
     * Sym+Del on the Tab5 Keyboard. A board's key reader takes it and the
     * apps never see it (port/components/e200port/hal_keys.c). */
    E200_KEY_SCREEN_OFF,
    /* Deep standby now, as after E200_STANDBY without a key; where the
     * board has no deep standby (the Tab5), the screen off instead. HID
     * usage 0xA5, which the HID tables leave reserved, so that other
     * computers ignore it: the ESPuur200 keyboards' ON key sends it before
     * the keyboard turns itself off (keyboard/zmk-e200,
     * e200,behavior-standby). Taken by a board's key reader as the
     * screen-off key is. */
    E200_KEY_STANDBY,
    /* A touch: `ch` holds x in its low 16 bits and y in its high 16, in
     * framebuffer pixels. The host turns one on the top rows into Menu when
     * no menu bar is showing; the bar takes the rest (menu.h). */
    E200_KEY_POINTER,
    E200_KEY_QUIT /* the host asked the program to exit (simulator only) */
} e200_key;

#define E200_MOD_SHIFT 0x01u
#define E200_MOD_CTRL  0x02u
#define E200_MOD_ALT   0x04u
#define E200_MOD_FN    0x08u

typedef struct {
    e200_key key;
    uint32_t ch;  /* Unicode code point when key == E200_KEY_CHAR, else 0 */
    uint8_t mods; /* E200_MOD_* */
} e200_key_event;

/* Wait up to timeout_ms for a key press (negative waits forever). Returns
 * false on timeout. With 0 it returns a key only when one is already
 * waiting. Key repeat arrives as repeated presses. */
bool e200_hal_key_wait(e200_key_event *ev, int timeout_ms);

/* Short name of a key for display, such as "F2" or "Enter". */
const char *e200_key_name(e200_key key);

/* ---- Clock ------------------------------------------------------------ */

/* Milliseconds since an arbitrary start. Never goes backwards. */
uint64_t e200_hal_millis(void);

/* Seconds since 1970-01-01 UTC, or 0 if the time is not known yet. */
int64_t e200_hal_unix_time(void);

/* Set the clock to `unix_s` (seconds since 1970-01-01 UTC), and keep it
 * where the target has a clock that runs while it is off. The network's
 * time, where there is one, sets it again later. False if the target
 * cannot be set. */
bool e200_hal_set_time(int64_t unix_s);

/* Fill buf with n random bytes, good enough for identifiers that must not
 * collide between devices (capture IDs); not for keys. */
void e200_hal_random(void *buf, size_t n);

/* ---- Status ----------------------------------------------------------- */

/* The battery's charge in percent (0-100), with *charging set while it
 * charges; -1 when there is no battery or its charge is not known. */
int e200_hal_battery(bool *charging);

/* Free and total bytes of the memory the apps share (on the device, its
 * internal RAM, which runs short first). False when the target has no such
 * figure. */
bool e200_hal_memory(size_t *free_bytes, size_t *total_bytes);

/* ---- Power ------------------------------------------------------------ */

/* True when the target wants to power down (deep standby, or its power
 * button). The run loop asks after every wait for a key; it then writes
 * the session (e200_app_checkpoint) and calls e200_hal_power_down. A
 * target that never powers down returns false. */
bool e200_hal_power_down_due(void);

/* Power down now that the session has been written, or stay on if `saved`
 * is false, so that unsaved text is never lost to standby; the target
 * asks again later. On the device it does not return when it powers down:
 * the next start is a full one, which brings the session back. */
void e200_hal_power_down(bool saved);

/* True while the target is in short idle: the screen "off" after
 * E200_SCREEN_OFF, until the next key. On a panel that keeps its picture
 * (E200_DISPLAY_SLOW_REFRESH) the run loop shows it in the status row; the
 * target puts the panel to sleep at the next wait for a key, after that
 * screen has been drawn. A target without the state returns false. */
bool e200_hal_power_idle(void);

/* The settings' power timeouts (settings.h): the screen dark after
 * `screen_off_s` seconds without a key, deep standby after `standby_min`
 * minutes; 0 for never. The run loop gives them at its start. A target
 * without these states ignores them. */
void e200_hal_power_timeouts(int screen_off_s, int standby_min);

/* True if the target can restart itself (the Setup app offers it once
 * settings are saved, as they are read at start). */
bool e200_hal_can_restart(void);

/* Restart now, as a fresh start that reads the settings again. The caller
 * has checkpointed the apps first (the session comes back as after deep
 * standby). Does not return where the target can restart. */
void e200_hal_restart(void);

/* ---- Storage ---------------------------------------------------------- */

/* Directory that holds the user's files. Core code opens files beneath it
 * with the C standard library. */
const char *e200_hal_storage_root(void);

/* Room left for files on the storage that holds `path`, in bytes. False
 * when it cannot be told. It may take a while on a large card the first
 * time, so callers keep the answer rather than ask on every draw. */
bool e200_hal_storage_free(const char *path, uint64_t *out);

/* The settings file (see settings.h), or NULL if the target has none. It is
 * kept apart from the storage root: it holds the API key, and the notes are
 * synced to other machines. */
const char *e200_hal_settings_file(void);

/* The conversion dictionary for Japanese input (see dict.h), or NULL if the
 * target has none. It is only read, so it may sit on read-only storage. */
const char *e200_hal_dict_file(void);

/* How much of the dictionary to keep in memory: `blocks` of its entries
 * (4 KB each at most) and `rows` of its connection table (2.6 KB each with
 * Mozc's ids). What a conversion needs and is not kept is read again from
 * storage, which on an SD card takes most of a conversion's time. */
void e200_hal_dict_cache(unsigned *blocks, unsigned *rows);

/* The file that keeps the conversions the user chose (see kkc.h), or NULL
 * to keep them only until power-off. It is written now and then, and like
 * the settings it is kept apart from the storage root. */
const char *e200_hal_learn_file(void);

/* The file that keeps the editor's session (see session.h): the open note,
 * the cursor and a recovery copy of unsaved text, so that they come back
 * after a restart or a power cut. NULL for none. It is written after
 * pauses in typing, and like the settings it is kept apart from the
 * storage root. */
const char *e200_hal_session_file(void);

/* The file that keeps the name of the app in front (see host.h), so that
 * the device comes back to it; NULL for none. Written when another app
 * comes to the front, and kept beside the session file. */
const char *e200_hal_front_file(void);

/* The file that keeps the calculator's stack, registers and format (see
 * calc.h); NULL for none. Written after a pause in its use, and kept
 * beside the session file. */
const char *e200_hal_calc_file(void);

/* ---- Audio in ---------------------------------------------------------- */

/* The microphone: mono 16-bit samples, at most one user at a time. The
 * device holds full speed and stays out of standby while it runs. */
typedef struct {
    /* Start capturing at `rate` samples a second. False if there is no
     * microphone or it cannot start. */
    bool (*start)(int rate);
    /* Up to n samples into buf, waiting at most timeout_ms for them.
     * Returns how many (0 when none came in time), or -1 if the input
     * failed. */
    int (*read)(int16_t *buf, size_t n, int timeout_ms);
    void (*stop)(void);
} e200_audio_ops;

/* The target's microphone, or NULL if it has none. */
const e200_audio_ops *e200_hal_audio(void);

/* ---- Sound out --------------------------------------------------------- */

/* A speaker: mono 16-bit samples. One user at a time, and the microphone
 * comes first: starting it ends what plays, as the two share their wiring
 * on the boards. */
typedef struct {
    /* Start playing at `rate` samples a second. False while the speaker or
     * the microphone is in use, or if it cannot start. */
    bool (*start)(int rate);
    /* Up to n samples to play, waiting at most timeout_ms for room.
     * Returns how many were taken, or -1 when the speaker was taken away
     * (then only stop is left to call). */
    int (*write)(const int16_t *buf, size_t n, int timeout_ms);
    /* End; with `drain`, after what was written has been heard. */
    void (*stop)(bool drain);
} e200_speaker_ops;

/* The target's speaker, or NULL if it has none. */
const e200_speaker_ops *e200_hal_speaker(void);

/* Step the volume by `delta` levels (0 only reads it), staying within
 * 0 (silent) to E200_VOLUME_MAX, and keep the level for the next start.
 * While nothing plays, a step sounds a short tone at the new level. Returns
 * the level now, or -1 when the target has no speaker. The run loop calls
 * it for Ctrl+Alt+Up and Ctrl+Alt+Down. */
#define E200_VOLUME_MAX 10
#define E200_VOLUME_DB  4 /* a step; the highest is 0 dB */
int e200_hal_volume(int delta);

/* Threads the calling thread makes from now on get their stacks in the
 * target's slower, larger memory (true; PSRAM on the device), or back in
 * the usual place (false). Only for threads that never write internal
 * flash, which cannot be done from a stack in PSRAM. */
void e200_hal_slow_stacks(bool slow);

/* ---- Network ---------------------------------------------------------- */

typedef enum {
    E200_NET_DOWN = 0,
    E200_NET_CONNECTING,
    E200_NET_UP
} e200_net_state;

/* Link state. Core code talks to servers with BSD sockets when it is UP. */
e200_net_state e200_hal_net_state(void);

/* What the status row shows of the network (indicator.h). */
typedef enum {
    E200_WIFI_NONE = 0,   /* no network in the settings, or no Wi-Fi at all */
    E200_WIFI_OFF,        /* stopped on purpose (short idle) */
    E200_WIFI_CONNECTING, /* joining, before any failure */
    E200_WIFI_LOST,       /* the link dropped or a join failed; still trying */
    E200_WIFI_UP
} e200_wifi_state;

typedef enum {
    E200_TAILNET_NONE = 0, /* not in the build, or off in the settings */
    E200_TAILNET_JOINING,  /* waiting for Wi-Fi, or joining */
    E200_TAILNET_UP,
    E200_TAILNET_FAILED    /* it could not start, or needs a login */
} e200_tailnet_state;

typedef struct {
    e200_wifi_state wifi;
    int rssi; /* dBm of the access point while UP, else 0 */
    e200_tailnet_state tailnet;
} e200_net_status;

/* Fill `out`. Called from the main loop several times a second, so it
 * must be cheap: the target keeps the values, it does not ask the radio
 * each time. */
void e200_hal_net_status(e200_net_status *out);

/* TLS over a socket that the core has already connected. Sockets and the C
 * library do not provide it, so the target does: OpenSSL on the simulator,
 * mbedTLS on the device. The functions are called from a worker thread and
 * must not touch the display or the keyboard. */
typedef struct {
    /* Do the handshake on the connected, non-blocking socket `fd`, checking
     * the server's certificate against `host`. Returns a session, or NULL
     * on failure. The socket stays the caller's to close. */
    void *(*start)(int fd, const char *host, int timeout_ms);
    /* Returns the number of bytes read, 0 if nothing arrived in time, or
     * -1 if the session is closed or broken. */
    int (*read)(void *session, void *buf, size_t cap, int timeout_ms);
    /* Write all n bytes. Returns false if the session broke. */
    bool (*write)(void *session, const void *buf, size_t n, int timeout_ms);
    void (*stop)(void *session);
} e200_tls_ops;

/* The target's TLS implementation, or NULL if it has none. */
const e200_tls_ops *e200_hal_tls(void);

/* SSH over a socket that the core has already connected: the protocol and
 * its cryptography come from the target (libssh2 on the simulator), like
 * TLS. The core checks host keys, asks for passwords and runs the session
 * on a worker thread; these functions are called from that thread only
 * and must not touch the display or the keyboard. Each blocks for at most
 * timeout_ms. */
typedef enum {
    E200_SSH_AUTH_OK = 0,
    E200_SSH_AUTH_DENIED,     /* the server said no */
    E200_SSH_AUTH_PASSPHRASE, /* the key file needs a (different) passphrase */
    E200_SSH_AUTH_ERROR       /* the key file cannot be used, or the session broke */
} e200_ssh_auth;

typedef struct {
    /* Do the key exchange on the connected, non-blocking socket `fd`.
     * Returns a session, or NULL on failure. The socket stays the caller's
     * to close, after stop. */
    void *(*start)(int fd, int timeout_ms);
    /* The server's host key: its type (such as "ssh-ed25519") and its
     * SHA-256 fingerprint as OpenSSH prints it ("SHA256:" and unpadded
     * base64). Returns false if it is not known. */
    bool (*host_key)(void *session, char *type, size_t type_cap, char *fp, size_t fp_cap);
    /* The ways the server lets `user` in, comma-separated (such as
     * "publickey,password"). Returns false if the session broke. Sets
     * *done if the server let the user in without any. */
    bool (*auth_methods)(void *session, const char *user, char *out, size_t cap, bool *done,
                         int timeout_ms);
    /* Log in with a private key file, unlocked by passphrase (may be ""). */
    e200_ssh_auth (*auth_key)(void *session, const char *user, const char *key_file,
                              const char *passphrase, int timeout_ms);
    /* Log in with a password, by the password method or, when the server
     * offers only that, keyboard-interactive answering each prompt with it. */
    e200_ssh_auth (*auth_password)(void *session, const char *user, const char *password,
                                   int timeout_ms);
    /* Open a channel with a terminal of the given type and size, and start
     * the user's shell in it. */
    bool (*open_shell)(void *session, const char *term, int cols, int rows, int timeout_ms);
    /* Returns the number of bytes read, 0 if nothing arrived in time, -1
     * if the shell has ended, or -2 if the session broke. */
    int (*read)(void *session, void *buf, size_t cap, int timeout_ms);
    /* Write all n bytes. Returns false if the session broke. */
    bool (*write)(void *session, const void *buf, size_t n, int timeout_ms);
    /* Tell the remote side the terminal's new size. */
    bool (*resize)(void *session, int cols, int rows, int timeout_ms);
    /* Close the shell's channel, leaving the session (and SFTP) open. */
    void (*close_shell)(void *session, int timeout_ms);
    /* Close everything still open and end the session. */
    void (*stop)(void *session);

    /* ---- SFTP, on a channel of its own beside the shell's ----
     *
     * Paths are the server's. Each call returns E200_FS_LOST when the
     * session broke or the call did not finish in time (the SFTP channel
     * is then unusable and is stopped), and otherwise the server's answer
     * as an e200_fs_err. A handle is a directory or a file. */
    /* Open the SFTP subsystem. */
    bool (*sftp_start)(void *session, int timeout_ms);
    /* Close the SFTP channel; handles still open are closed by then. */
    void (*sftp_stop)(void *session, int timeout_ms);
    /* follow: stat, or lstat for the link itself. */
    e200_fs_err (*sftp_stat)(void *session, const char *path, bool follow, e200_fs_info *out,
                             int timeout_ms);
    /* The canonical absolute path ("." is the user's home directory). */
    e200_fs_err (*sftp_realpath)(void *session, const char *path, char *out, size_t cap,
                                 int timeout_ms);
    void *(*sftp_opendir)(void *session, const char *path, e200_fs_err *err, int timeout_ms);
    /* The next entry, as the server lists it (links not followed, "." and
     * ".." included); *end when there are no more. */
    e200_fs_err (*sftp_readdir)(void *session, void *dir, char *name, size_t cap,
                                e200_fs_info *info, bool *end, int timeout_ms);
    /* For reading, or for writing a new file (an existing one is emptied). */
    void *(*sftp_open)(void *session, const char *path, bool write, e200_fs_err *err,
                       int timeout_ms);
    /* Up to cap bytes into buf; *got is 0 at the end of the file. */
    e200_fs_err (*sftp_read)(void *session, void *file, void *buf, size_t cap, size_t *got,
                             int timeout_ms);
    /* All n bytes, acknowledged by the server. */
    e200_fs_err (*sftp_write)(void *session, void *file, const void *buf, size_t n,
                              int timeout_ms);
    e200_fs_err (*sftp_close)(void *session, void *handle, int timeout_ms);
    /* Set the modification time (and the access time with it). */
    e200_fs_err (*sftp_set_mtime)(void *session, const char *path, int64_t mtime,
                                  int timeout_ms);
    /* Rename. With overwrite, an existing `to` is replaced, atomically
     * where the server offers posix-rename@openssh.com; without, a
     * server refuses an existing `to` (OpenSSH as a plain failure). */
    e200_fs_err (*sftp_rename)(void *session, const char *from, const char *to, bool overwrite,
                               int timeout_ms);
    e200_fs_err (*sftp_remove)(void *session, const char *path, int timeout_ms);
    e200_fs_err (*sftp_mkdir)(void *session, const char *path, int timeout_ms);
    e200_fs_err (*sftp_rmdir)(void *session, const char *path, int timeout_ms);
    /* Files are moving (true) or have stopped (false), from the worker;
     * the device holds full speed and stays out of standby meanwhile.
     * May be NULL. */
    void (*sftp_busy)(void *session, bool busy);
} e200_ssh_ops;

/* The target's SSH implementation, or NULL if it has none. */
const e200_ssh_ops *e200_hal_ssh(void);

/* The file of SSH host aliases (see ssh.h), or NULL for none. Like the
 * settings, it is kept apart from the storage root. */
const char *e200_hal_ssh_config_file(void);

/* The file of SSH host keys the user has accepted (see ssh.h), or NULL to
 * keep them only until power-off. Kept apart from the storage root. */
const char *e200_hal_known_hosts_file(void);

#ifdef __cplusplus
}
#endif

#endif
