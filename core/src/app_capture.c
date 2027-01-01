#define _POSIX_C_SOURCE 200809L /* fileno, fsync */
/* The capture box (capture_app.h). */
#include "e200/capture_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "e200/font.h"
#include "e200/grid.h"
#include "e200/host.h"
#include "e200/ime_ui.h"
#include "e200/layout.h"
#include "e200/oggopus.h"
#include "e200/safefile.h"
#include "e200/utf8.h"

#define DRAFT_MAGIC "esp200-capture-draft 1"
/* Between runs while captures wait, and before looking again when none do. */
#define SEND_AGAIN_MS 3000
#define LOOK_AGAIN_MS 30000
#define BACKOFF_FIRST_S 5
#define BACKOFF_MAX_S 300

static void set_msg(e200_capture_app *a, const char *m)
{
    snprintf(a->msg, sizeof a->msg, "%s", m);
}

static uint64_t now_ms(const e200_capture_app *a)
{
    return a->millis ? a->millis() : 0;
}

void e200_capture_app_init(e200_capture_app *a, const e200_display_profile *profile,
                           const char *root)
{
    memset(a, 0, sizeof *a);
    a->profile = profile;
    a->font_px = profile && e200_font_by_px(profile->default_font_px) ? profile->default_font_px
                                                                      : 16;
    e200_editor_init(&a->ed);
    e200_ime_init(&a->ime, NULL);
    a->have_store = e200_capture_store_init(&a->store, root);
    if (a->have_store &&
        snprintf(a->draft_file, sizeof a->draft_file, "%s%s/draft.txt", root, E200_CAPTURE_DIR) >=
            (int)sizeof a->draft_file)
        a->draft_file[0] = '\0';
    snprintf(a->device, sizeof a->device, "esp200");
    a->waiting = -1;
}

void e200_capture_app_set_env(e200_capture_app *a, int64_t (*unix_time)(void),
                              uint64_t (*millis)(void), void (*random)(void *, size_t),
                              const char *tz, const char *device)
{
    a->unix_time = unix_time;
    a->millis = millis;
    a->random = random;
    snprintf(a->tz, sizeof a->tz, "%s", tz ? tz : "");
    if (device && device[0]) snprintf(a->device, sizeof a->device, "%s", device);
}

void e200_capture_app_set_hub(e200_capture_app *a, const char *url, const char *key)
{
    snprintf(a->hub_url, sizeof a->hub_url, "%s", url ? url : "");
    snprintf(a->hub_key, sizeof a->hub_key, "%s", key ? key : "");
}

void e200_capture_app_set_japanese(e200_capture_app *a, e200_kkc *kkc)
{
    bool on = a->ime.on;
    e200_ime_init(&a->ime, kkc);
    a->ime.on = on && kkc;
}

int e200_capture_app_waiting(const e200_capture_app *a)
{
    return a->waiting;
}

/* ---- The draft -------------------------------------------------------------- */

static size_t text_len(const e200_capture_app *a)
{
    return e200_buf_len(&a->ed.buf);
}

/* The draft file holds the capture while the box has text: a line of what
 * it was opened over, then the text. Without text it is removed. */
static bool write_draft(e200_capture_app *a)
{
    if (!a->draft_file[0]) return false;
    size_t n = text_len(a);
    if (!a->open || n == 0) {
        remove(a->draft_file);
        a->draft_edits = a->ed.edits;
        return true;
    }
    if (!e200_capture_store_ready(&a->store)) return false;
    char *text = malloc(n + 1);
    if (!text) return false;
    e200_buf_copy(&a->ed.buf, 0, n, text);
    FILE *f = e200_safe_begin(a->draft_file);
    bool ok = f && fprintf(f, DRAFT_MAGIC "\n%lld\t%llu\t%s\t%s\n", (long long)a->started_ms,
                           (unsigned long long)a->started_up_ms, a->from_app, a->where) > 0 &&
              fwrite(text, 1, n, f) == n;
    free(text);
    ok = f && e200_safe_finish(f, a->draft_file, ok);
    if (ok) a->draft_edits = a->ed.edits;
    return ok;
}

static void recover_memos(e200_capture_app *a);
static void recover_recordings(e200_capture_app *a);

void e200_capture_app_resume(e200_capture_app *a)
{
    recover_recordings(a);
    recover_memos(a);
    if (!a->draft_file[0] || !e200_safe_recover(a->draft_file)) return;
    FILE *f = fopen(a->draft_file, "rb");
    if (!f) return;
    char line[E200_PATH_MAX + 128];
    bool ok = fgets(line, sizeof line, f) && strcmp(line, DRAFT_MAGIC "\n") == 0 &&
              fgets(line, sizeof line, f);
    if (ok) {
        line[strcspn(line, "\n")] = '\0';
        char *app = strchr(line, '\t');
        char *up = NULL, *where = NULL;
        if (app) {
            *app++ = '\0';
            up = app;
            app = strchr(up, '\t');
        }
        if (app) {
            *app++ = '\0';
            where = strchr(app, '\t');
        }
        if (where) *where++ = '\0';
        ok = where != NULL;
        if (ok) {
            a->started_ms = strtoll(line, NULL, 10);
            a->started_up_ms = 0; /* that start's clock means nothing now */
            snprintf(a->from_app, sizeof a->from_app, "%s", app);
            snprintf(a->where, sizeof a->where, "%s", where);
        }
    }
    char buf[1024];
    size_t r;
    while (ok && (r = fread(buf, 1, sizeof buf, f)) > 0)
        ok = e200_buf_insert(&a->ed.buf, e200_buf_len(&a->ed.buf), buf, r);
    fclose(f);
    if (!ok || text_len(a) == 0) {
        e200_buf_delete(&a->ed.buf, 0, text_len(a));
        return; /* a damaged draft is left for the next write to replace */
    }
    a->ed.cursor = text_len(a);
    a->open = true;
    a->draft_edits = a->ed.edits;
}

/* ---- Saving ------------------------------------------------------------------- */

static void clear(e200_capture_app *a)
{
    e200_ime_reset(&a->ime);
    bool on = a->ime.on;
    e200_editor_free(&a->ed);
    e200_editor_init(&a->ed);
    a->ime.on = on;
    a->open = false;
    a->mode = E200_CAPTURE_APP_EDIT;
    a->from_app[0] = a->where[0] = '\0';
    write_draft(a); /* no text: the draft goes */
}

/* Text being composed goes in as it stands, so nothing typed is lost. */
static void settle_ime(e200_capture_app *a)
{
    if (!e200_ime_active(&a->ime)) return;
    static const e200_key_event enter = {E200_KEY_ENTER, 0, 0};
    e200_ime_key(&a->ime, &enter);
    if (a->ime.out_len) e200_editor_insert(&a->ed, a->ime.out, a->ime.out_len);
    a->ime.out_len = 0;
    e200_ime_reset(&a->ime);
}

/* Store the capture in pending. True when it is there (or there was no
 * text, so nothing to keep). */
static bool save(e200_capture_app *a)
{
    settle_ime(a);
    size_t n = text_len(a);
    if (n == 0) {
        clear(a);
        return true;
    }
    if (!a->have_store) {
        set_msg(a, "No card");
        return false;
    }
    if (n > E200_CAPTURE_TEXT_MAX) {
        set_msg(a, "Too long");
        return false;
    }
    char *text = malloc(n + 1);
    if (!text) {
        set_msg(a, "No memory");
        return false;
    }
    e200_buf_copy(&a->ed.buf, 0, n, text);
    uint8_t rnd[10] = {0};
    if (a->random) a->random(rnd, sizeof rnd);
    e200_capture c = {
        .kind = "text",
        .unix_ms = a->started_ms,
        .uptime_ms = a->started_up_ms,
        .tz = a->tz,
        .device = a->device,
        .app = a->from_app,
        .where = a->where,
        .text = text,
        .text_len = n,
    };
    e200_capture_make_id(c.id, a->started_ms, rnd);
    bool ok = e200_capture_save(&a->store, &c);
    free(text);
    if (!ok) {
        set_msg(a, "Not saved");
        return false;
    }
    clear(a);
    if (a->waiting >= 0) a->waiting++;
    a->next_send_ms = 0; /* send it soon */
    return true;
}

/* ---- Sending ------------------------------------------------------------------- */

static void run_ended(e200_capture_app *a, const e200_upload_result *r, uint64_t now)
{
    if (r->stopped) {
        a->backoff_s = a->backoff_s ? a->backoff_s * 2 : BACKOFF_FIRST_S;
        if (a->backoff_s > BACKOFF_MAX_S) a->backoff_s = BACKOFF_MAX_S;
        a->next_send_ms = now + (uint64_t)a->backoff_s * 1000u;
        snprintf(a->hub_state, sizeof a->hub_state, "Hub: %s", r->why);
    } else {
        a->backoff_s = 0;
        a->next_send_ms = now + SEND_AGAIN_MS;
        a->hub_state[0] = '\0';
    }
    if (r->sent > 0) e200_capture_tidy(&a->store, E200_CAPTURE_KEEP_SENT);
    if (a->waiting >= 0) {
        a->waiting -= r->sent + r->rejected;
        if (a->waiting < 0) a->waiting = 0;
    }
}

/* Returns true if what the status row shows changed. */
static bool send_tick(e200_capture_app *a, uint64_t now, bool online)
{
    if (a->up) {
        e200_upload_result r;
        if (!e200_upload_poll(a->up, &r)) return false;
        e200_upload_free(a->up);
        a->up = NULL;
        run_ended(a, &r, now);
        return true;
    }
    if (!a->have_store || !a->hub_url[0] || !online || now < a->next_send_ms) return false;
    /* Only this thread lists pending (upload.h). */
    char ids[E200_UPLOAD_MAX][E200_CAPTURE_ID_SIZE];
    int was = a->waiting;
    int n = e200_capture_pending(&a->store, ids, E200_UPLOAD_MAX);
    a->waiting = n;
    if (n <= 0) {
        a->next_send_ms = now + LOOK_AGAIN_MS;
        return was != a->waiting;
    }
    a->up = e200_upload_start(&a->store, a->hub_url, a->hub_key, (const char(*)[E200_CAPTURE_ID_SIZE])ids,
                              n < E200_UPLOAD_MAX ? n : E200_UPLOAD_MAX);
    if (!a->up) {
        a->next_send_ms = now + LOOK_AGAIN_MS;
        snprintf(a->hub_state, sizeof a->hub_state, "Hub: cannot start");
    }
    return was != a->waiting;
}

/* ---- Keys ------------------------------------------------------------------------ */

static const e200_dlg_control discard_controls[] = {
    {E200_DLG_TEXT, "Throw away this capture?", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "&Yes", E200_KEY_NONE, 1},
    {E200_DLG_BUTTON, "&No", E200_KEY_NONE, E200_DLG_CANCEL},
};
static const e200_dlg_spec discard_spec = {"Capture", discard_controls, 3, 1, false};

static e200_edit_view view(const e200_capture_app *a)
{
    const e200_font *font = e200_font_by_px(a->font_px);
    if (!font) font = &e200_font_shinonome16;
    int cols = a->profile ? a->profile->width / font->cell_w : 40;
    int rows = a->profile ? a->profile->height / font->cell_h - 2 : 10;
    e200_edit_view v = {font, cols > 0 ? cols : 1, rows > 0 ? rows : 1};
    return v;
}

static bool is_save_key(const e200_key_event *ev)
{
    return ev->key == E200_KEY_CAPTURE || (ev->key == E200_KEY_F10 && !(ev->mods & E200_MOD_CTRL)) ||
           (ev->key == E200_KEY_ENTER && (ev->mods & E200_MOD_CTRL));
}

static bool edit_key(e200_capture_app *a, const e200_key_event *ev)
{
    e200_editor *ed = &a->ed;
    e200_edit_view v = view(a);
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0, ctrl = (ev->mods & E200_MOD_CTRL) != 0;
    switch (ev->key) {
    case E200_KEY_CHAR:
        if (ctrl) {
            if (ev->ch == 'z') return e200_editor_undo(ed), true;
            if (ev->ch == 'y') return e200_editor_redo(ed), true;
            if (ev->ch == 'a') return e200_editor_select_all(ed), true;
            return false;
        }
        if (ev->mods & E200_MOD_ALT) return false;
        {
            char enc[4];
            int n = e200_utf8_encode(ev->ch, enc);
            if (!e200_editor_insert(ed, enc, (size_t)n)) set_msg(a, "No memory");
        }
        return true;
    case E200_KEY_ENTER:
        if (!e200_editor_insert(ed, "\n", 1)) set_msg(a, "No memory");
        return true;
    case E200_KEY_TAB:
        if (!e200_editor_insert(ed, "\t", 1)) set_msg(a, "No memory");
        return true;
    case E200_KEY_BACKSPACE: e200_editor_backspace(ed); return true;
    case E200_KEY_DELETE: e200_editor_delete(ed); return true;
    case E200_KEY_LEFT:
        e200_editor_move(ed, &v, ctrl ? E200_MOVE_WORD_LEFT : E200_MOVE_LEFT, shift);
        return true;
    case E200_KEY_RIGHT:
        e200_editor_move(ed, &v, ctrl ? E200_MOVE_WORD_RIGHT : E200_MOVE_RIGHT, shift);
        return true;
    case E200_KEY_UP: e200_editor_move(ed, &v, E200_MOVE_UP, shift); return true;
    case E200_KEY_DOWN: e200_editor_move(ed, &v, E200_MOVE_DOWN, shift); return true;
    case E200_KEY_HOME:
        e200_editor_move(ed, &v, ctrl ? E200_MOVE_DOC_START : E200_MOVE_LINE_START, shift);
        return true;
    case E200_KEY_END:
        e200_editor_move(ed, &v, ctrl ? E200_MOVE_DOC_END : E200_MOVE_LINE_END, shift);
        return true;
    case E200_KEY_PAGE_UP: e200_editor_move(ed, &v, E200_MOVE_PAGE_UP, shift); return true;
    case E200_KEY_PAGE_DOWN: e200_editor_move(ed, &v, E200_MOVE_PAGE_DOWN, shift); return true;
    default: return false;
    }
}

static e200_host_result capture_key(void *self, const e200_key_event *ev)
{
    e200_capture_app *a = self;
    if (ev->key == E200_KEY_QUIT) {
        /* The program closes: the text waits in the draft. */
        settle_ime(a);
        write_draft(a);
        return E200_HOST_EXIT;
    }
    if (a->mode == E200_CAPTURE_APP_DISCARD) {
        int cmd = e200_dialog_key(&a->dlg, ev);
        if (cmd == 1) {
            clear(a);
            return E200_HOST_LEAVE;
        }
        if (cmd == E200_DLG_CANCEL) a->mode = E200_CAPTURE_APP_EDIT;
        return E200_HOST_STAY;
    }
    a->msg[0] = '\0';
    if (is_save_key(ev)) return save(a) ? E200_HOST_LEAVE : E200_HOST_STAY;

    unsigned long edits = a->ed.edits;
    if (a->ime.kkc) {
        const e200_edit_view v = view(a);
        bool used = e200_cand_key(&a->ime, ev, v.font, v.cols) || e200_ime_key(&a->ime, ev);
        if (a->ime.out_len) {
            if (!e200_editor_insert(&a->ed, a->ime.out, a->ime.out_len)) set_msg(a, "No memory");
            a->ime.out_len = 0;
        }
        if (used) {
            if (a->ed.edits != edits) a->typed_ms = now_ms(a);
            return E200_HOST_STAY;
        }
    } else if (e200_ime_is_toggle(ev)) {
        set_msg(a, "No kana input");
        return E200_HOST_STAY;
    }
    if (ev->key == E200_KEY_ESC || (ev->key == E200_KEY_F9 && !(ev->mods & E200_MOD_CTRL))) {
        if (text_len(a) == 0) {
            clear(a);
            return E200_HOST_LEAVE;
        }
        e200_dialog_open(&a->dlg, &discard_spec);
        a->dlg.focus = 2; /* No: a slip of Enter keeps the text */
        a->mode = E200_CAPTURE_APP_DISCARD;
        return E200_HOST_STAY;
    }
    edit_key(a, ev);
    if (a->ed.edits != edits) a->typed_ms = now_ms(a);
    return E200_HOST_STAY;
}

/* ---- The host's other calls --------------------------------------------------- */

static void capture_start(void *self, const char *app, const char *where)
{
    e200_capture_app *a = self;
    a->mode = E200_CAPTURE_APP_EDIT;
    a->msg[0] = '\0';
    if (a->open && text_len(a) > 0) return; /* a draft left open: go on with it */
    a->open = true;
    int64_t t = a->unix_time ? a->unix_time() : 0;
    a->started_ms = t > 0 ? t * 1000 : 0;
    a->started_up_ms = now_ms(a);
    snprintf(a->from_app, sizeof a->from_app, "%s", app ? app : "");
    snprintf(a->where, sizeof a->where, "%s", where ? where : "");
}

/* ---- Voice memos --------------------------------------------------------------- */

void e200_capture_app_set_audio(e200_capture_app *a, const e200_audio_ops *mic)
{
    a->mic = mic;
}

bool e200_capture_app_recording(const e200_capture_app *a)
{
    return a->rec != NULL;
}

static void set_badge(e200_capture_app *a, const char *text)
{
    snprintf(a->badge, sizeof a->badge, "%s", text);
    a->badge_until = now_ms(a) + E200_MEMO_BADGE_MS;
}

/* The milliseconds a capture ID carries (0: the time was not known). */
static int64_t id_ms(const char *id)
{
    int64_t ms = 0;
    for (int i = 0; i < 13; i++) {
        if (i == 8) continue;
        char c = id[i];
        ms = ms * 16 + (c >= 'a' ? c - 'a' + 10 : c - '0');
    }
    return ms;
}

/* The memo's JSON, once its audio is complete in pending. */
static bool save_memo(e200_capture_app *a, const char *id, int64_t ms, uint64_t up_ms,
                      const char *app, const char *where, uint32_t dur_ms, int rate,
                      bool interrupted, const char *use)
{
    char audio[E200_PATH_MAX];
    if (!e200_capture_audio_path(&a->store, id, audio, sizeof audio)) return false;
    FILE *f = fopen(audio, "rb");
    long size = f && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (f) fclose(f);
    if (size <= E200_WAV_HEADER) return false;
    e200_capture c = {
        .kind = "voice",
        .unix_ms = ms,
        .uptime_ms = up_ms,
        .tz = a->tz,
        .device = a->device,
        .app = app,
        .where = where,
        .text = "",
        .text_len = 0,
        .audio_bytes = (uint64_t)size,
        .duration_ms = dur_ms,
        .sample_rate = rate,
        .interrupted = interrupted,
        .use = use,
    };
    snprintf(c.id, sizeof c.id, "%s", id);
    if (!e200_capture_save(&a->store, &c)) return false;
    if (a->waiting >= 0) a->waiting++;
    a->next_send_ms = 0;
    return true;
}

static void memo_start(e200_capture_app *a, const char *app, const char *where)
{
    if (!a->have_store || !e200_capture_store_ready(&a->store)) {
        set_badge(a, "Memo: no card");
        return;
    }
    if (!a->mic) {
        set_badge(a, e200_tryout ? "Recording needs the device" : "Memo: no microphone");
        return;
    }
    int64_t t = a->unix_time ? a->unix_time() : 0;
    a->memo_ms = t > 0 ? t * 1000 : 0;
    a->memo_up_ms = now_ms(a);
    uint8_t rnd[10] = {0};
    if (a->random) a->random(rnd, sizeof rnd);
    e200_capture_make_id(a->memo_id, a->memo_ms, rnd);
    snprintf(a->memo_app, sizeof a->memo_app, "%s", app ? app : "");
    snprintf(a->memo_where, sizeof a->memo_where, "%s", where ? where : "");
    char path[E200_PATH_MAX], why[40];
    if (!e200_capture_audio_path(&a->store, a->memo_id, path, sizeof path)) return;
    a->rec = e200_recorder_start(a->mic, path, E200_MEMO_RATE, E200_MEMO_MAX_MS, why, sizeof why);
    if (!a->rec) {
        char b[48];
        snprintf(b, sizeof b, "Memo: %s", why);
        set_badge(a, b);
        return;
    }
    a->badge[0] = '\0';
    a->memo_shown_s = 0;
    a->memo_shown_level = -1;
}

/* The recording has ended (or is made to end, with wait): its capture. */
static void memo_finish(e200_capture_app *a, bool wait)
{
    e200_recorder_status st;
    if (!wait) {
        e200_recorder_poll(a->rec, &st);
        if (st.state == E200_RECORDER_RUNNING) return;
    }
    e200_recorder_free(a->rec, &st);
    a->rec = NULL;
    bool dictation = a->dictating;
    a->dictating = false;
    const char *what = dictation ? "Dictation" : "Memo";
    char b[64];
    bool saved = st.state == E200_RECORDER_DONE &&
                 save_memo(a, a->memo_id, a->memo_ms, a->memo_up_ms, a->memo_app, a->memo_where,
                           st.ms, E200_MEMO_RATE, false, dictation ? "dictation" : NULL);
    if (saved) {
        snprintf(b, sizeof b, "%s %lu:%02lu %s%s", what, (unsigned long)(st.ms / 60000),
                 (unsigned long)(st.ms / 1000 % 60), dictation ? "sent" : "saved",
                 st.input_failed ? " (mic stopped)" : "");
    } else {
        snprintf(b, sizeof b, "%s: %s", what, st.state == E200_RECORDER_FAILED ? st.why : "not saved");
    }
    set_badge(a, b);
    if (!dictation) return;
    if (!saved) {
        a->dict_state = E200_DICTATION_FAILED;
        snprintf(a->dict_why, sizeof a->dict_why, "%s", st.state == E200_RECORDER_FAILED ? st.why : "not saved");
        return;
    }
    /* Its text: asked for while the upload goes; long enough for the audio
     * to go over a slow relay (about 20 KB/s) and be transcribed. */
    uint32_t timeout = 60000u + st.ms * 2u / 3u * 2u; /* WAV: 32 KB a second */
    a->dict_tr = a->hub_url[0] ? e200_transcript_start(a->hub_url, a->hub_key, a->memo_id, timeout)
                               : NULL;
    if (a->dict_tr) {
        a->dict_state = E200_DICTATION_WAITING;
    } else {
        a->dict_state = E200_DICTATION_FAILED;
        snprintf(a->dict_why, sizeof a->dict_why, "%s", a->hub_url[0] ? "cannot ask" : "no Hub");
    }
}

bool e200_capture_app_dictate(e200_capture_app *a, const char *where)
{
    if (a->rec || a->dict_state == E200_DICTATION_WAITING) {
        set_badge(a, "Dictation: busy");
        return false;
    }
    memo_start(a, "Notes", where);
    if (!a->rec) return false;
    a->dictating = true;
    a->dict_state = E200_DICTATION_RECORDING;
    return true;
}

void e200_capture_app_dictate_stop(e200_capture_app *a)
{
    if (!a->rec || !a->dictating) return;
    e200_recorder_stop(a->rec);
    memo_finish(a, true);
}

e200_dictation_state e200_capture_app_dictation(e200_capture_app *a, char **text, char *why,
                                                size_t why_cap)
{
    if (a->dict_tr) {
        char *t = NULL, w[48];
        int s = e200_transcript_poll(a->dict_tr, &t, w, sizeof w);
        if (s != 0) {
            e200_transcript_free(a->dict_tr);
            a->dict_tr = NULL;
            if (s == 1) {
                a->dict_text = t;
                a->dict_state = E200_DICTATION_DONE;
            } else {
                snprintf(a->dict_why, sizeof a->dict_why, "%s", w);
                a->dict_state = E200_DICTATION_FAILED;
            }
        }
    }
    e200_dictation_state st = (e200_dictation_state)a->dict_state;
    if (st == E200_DICTATION_DONE && text) {
        *text = a->dict_text;
        a->dict_text = NULL;
        a->dict_state = E200_DICTATION_IDLE;
    } else if (st == E200_DICTATION_FAILED && why) {
        snprintf(why, why_cap, "%s", a->dict_why);
        a->dict_state = E200_DICTATION_IDLE;
    }
    return st;
}

void e200_capture_app_badge(e200_capture_app *a, const char *text)
{
    set_badge(a, text);
}

/* ---- Long recordings ---------------------------------------------------------- */

bool e200_capture_app_long_recording(const e200_capture_app *a)
{
    return a->recording;
}

/* The sizes of a recording's segments in pending; how many there are. */
static int segment_sizes(e200_capture_app *a, const char *id, uint64_t *bytes, int max)
{
    int n = 0;
    for (; n < max; n++) {
        char path[E200_PATH_MAX];
        if (!e200_capture_segment_path(&a->store, id, n, path, sizeof path)) break;
        FILE *f = fopen(path, "rb");
        if (!f) break;
        long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
        fclose(f);
        if (size < 0) break;
        bytes[n] = (uint64_t)size;
    }
    return n;
}

static bool save_recording(e200_capture_app *a, const char *id, int64_t ms, uint64_t up_ms,
                           const char *app, const char *where, uint32_t dur_ms,
                           const e200_capture_bookmark *marks, int nmarks, bool interrupted)
{
    static uint64_t bytes[1000];
    int n = segment_sizes(a, id, bytes, 1000);
    if (n == 0) return false;
    e200_capture c = {
        .kind = "recording",
        .unix_ms = ms,
        .uptime_ms = up_ms,
        .tz = a->tz,
        .device = a->device,
        .app = app,
        .where = where,
        .text = "",
        .duration_ms = dur_ms,
        .interrupted = interrupted,
        .segments = n,
        .segment_bytes = bytes,
        .segment_ms = E200_REC_SEGMENT_MS,
        .bitrate = E200_REC_BITRATE,
        .bookmarks = marks,
        .nbookmarks = nmarks,
    };
    snprintf(c.id, sizeof c.id, "%s", id);
    if (!e200_capture_save(&a->store, &c)) return false;
    if (a->waiting >= 0) a->waiting++;
    a->next_send_ms = 0;
    return true;
}

static void record_finish(e200_capture_app *a)
{
    e200_recorder_status st;
    e200_recorder_free(a->rec, &st);
    a->rec = NULL;
    a->recording = false;
    char b[64];
    if (st.state == E200_RECORDER_DONE &&
        save_recording(a, a->rec_id, a->rec_ms, a->rec_up_ms, a->rec_app, a->rec_where, st.ms,
                       a->bookmarks, a->nbookmarks, false))
        snprintf(b, sizeof b, "Recording %lu:%02lu:%02lu saved%s", (unsigned long)(st.ms / 3600000),
                 (unsigned long)(st.ms / 60000 % 60), (unsigned long)(st.ms / 1000 % 60),
                 st.input_failed ? " (mic stopped)" : "");
    else
        snprintf(b, sizeof b, "Recording: %s", st.state == E200_RECORDER_FAILED ? st.why : "not saved");
    set_badge(a, b);
}

static void record_start(e200_capture_app *a, const char *app, const char *where)
{
    if (a->rec) {
        /* A memo or dictation in progress ends first; the switch wins. */
        e200_recorder_stop(a->rec);
        memo_finish(a, true);
    }
    if (!a->have_store || !e200_capture_store_ready(&a->store)) {
        set_badge(a, "Recording: no card");
        return;
    }
    if (!a->mic) {
        set_badge(a, e200_tryout ? "Recording needs the device" : "Recording: no microphone");
        return;
    }
    int64_t t = a->unix_time ? a->unix_time() : 0;
    a->rec_ms = t > 0 ? t * 1000 : 0;
    a->rec_up_ms = now_ms(a);
    uint8_t rnd[10] = {0};
    if (a->random) a->random(rnd, sizeof rnd);
    e200_capture_make_id(a->rec_id, a->rec_ms, rnd);
    snprintf(a->rec_app, sizeof a->rec_app, "%s", app ? app : "");
    snprintf(a->rec_where, sizeof a->rec_where, "%s", where ? where : "");
    a->nbookmarks = 0;
    char base[E200_PATH_MAX + 48], why[40];
    snprintf(base, sizeof base, "%s/%s", a->store.pending, a->rec_id);
    const e200_rec_options opt = {
        .rate = E200_MEMO_RATE,
        .max_ms = E200_REC_MAX_MS,
        .format = E200_REC_OPUS,
        .bitrate = E200_REC_BITRATE,
        .complexity = E200_REC_COMPLEXITY,
        .segment_ms = E200_REC_SEGMENT_MS,
    };
    a->rec = e200_recorder_open(a->mic, base, &opt, why, sizeof why);
    if (!a->rec) {
        char b[64];
        snprintf(b, sizeof b, "Recording: %s", why);
        set_badge(a, b);
        return;
    }
    a->recording = true;
    a->badge[0] = '\0';
    a->memo_shown_s = 0;
    a->memo_shown_level = -1;
}

/* The memo key while recording: the moment is marked, at once on the card. */
static void bookmark(e200_capture_app *a)
{
    e200_recorder_status st;
    e200_recorder_poll(a->rec, &st);
    if (a->nbookmarks >= E200_REC_BOOKMARKS_MAX) {
        set_badge(a, "No more bookmarks");
        return;
    }
    int64_t t = a->unix_time ? a->unix_time() : 0;
    e200_capture_bookmark b = {st.ms, t > 0 ? t * 1000 : 0};
    a->bookmarks[a->nbookmarks++] = b;
    char path[E200_PATH_MAX];
    if (e200_capture_bookmarks_path(&a->store, a->rec_id, path, sizeof path)) {
        FILE *f = fopen(path, "ab");
        if (f) {
            fprintf(f, "{\"at_ms\":%lu,\"unix_ms\":%lld}\n", (unsigned long)b.at_ms,
                    (long long)b.unix_ms);
            fflush(f);
            fsync(fileno(f));
            fclose(f);
        }
    }
    char text[48];
    snprintf(text, sizeof text, "\xE2\x97\x86 Bookmark %d", a->nbookmarks); /* ◆ */
    set_badge(a, text);
    a->badge_until = now_ms(a) + 1500;
}

static void capture_record(void *self, bool on, const char *app, const char *where)
{
    e200_capture_app *a = self;
    if (on && !a->recording) record_start(a, app, where);
    else if (!on && a->recording) {
        e200_recorder_stop(a->rec);
        record_finish(a);
    }
}

/* Recordings a power cut left: an unfinished segment is trimmed to its last
 * whole page, and a recording with no capture gets one. */
static void recover_recordings(e200_capture_app *a)
{
    e200_dir_list list;
    if (!a->have_store || !e200_dir_read(a->store.pending, &list)) return;
    for (size_t i = 0; i < list.count; i++) {
        const char *name = list.items[i].name;
        size_t n = strlen(name);
        const size_t idn = E200_CAPTURE_ID_SIZE - 1;
        /* ID.NNN.opus.part */
        if (n == idn + 14 && strcmp(name + idn + 4, ".opus.part") == 0) {
            char part[E200_PATH_MAX + 64], whole[E200_PATH_MAX + 64];
            snprintf(part, sizeof part, "%s/%s", a->store.pending, name);
            size_t wl = strlen(part) - 5; /* without ".part" */
            memcpy(whole, part, wl);
            whole[wl] = '\0';
            if (e200_oggopus_repair(part) > 0) rename(part, whole);
            else remove(part);
        }
    }
    for (size_t i = 0; i < list.count; i++) {
        const char *name = list.items[i].name;
        size_t n = strlen(name);
        const size_t idn = E200_CAPTURE_ID_SIZE - 1;
        if (n < idn + 9 || strncmp(name + idn, ".000.opus", 9) != 0) continue;
        char id[E200_CAPTURE_ID_SIZE];
        memcpy(id, name, idn);
        id[idn] = '\0';
        if (!e200_capture_id_valid(id) || (a->recording && strcmp(id, a->rec_id) == 0)) continue;
        char json[E200_PATH_MAX], other[E200_PATH_MAX + 64];
        if (!e200_capture_pending_path(&a->store, id, json, sizeof json) ||
            e200_path_stat(json) == E200_PATH_FILE)
            continue;
        snprintf(other, sizeof other, "%s/%s.json", a->store.sent, id);
        bool sent = e200_path_stat(other) == E200_PATH_FILE;
        snprintf(other, sizeof other, "%s/%s.json", a->store.rejected, id);
        if (sent || e200_path_stat(other) == E200_PATH_FILE) {
            /* Sent already; the files were left behind by a cut. */
            for (int k = 0; k < 1000; k++) {
                char from[E200_PATH_MAX], to[E200_PATH_MAX + 64];
                if (!e200_capture_segment_path(&a->store, id, k, from, sizeof from) ||
                    e200_path_stat(from) != E200_PATH_FILE)
                    break;
                snprintf(to, sizeof to, "%s/%s.%03d.opus", sent ? a->store.sent : a->store.rejected,
                         id, k);
                rename(from, to);
            }
            continue;
        }
        /* Its length: whole segments, and the samples of the last. */
        int segs = 0;
        int64_t last = 0;
        for (; segs < 1000; segs++) {
            char path[E200_PATH_MAX];
            if (!e200_capture_segment_path(&a->store, id, segs, path, sizeof path) ||
                e200_path_stat(path) != E200_PATH_FILE)
                break;
            last = e200_oggopus_repair(path);
        }
        uint32_t dur = segs > 0 ? (uint32_t)(segs - 1) * E200_REC_SEGMENT_MS +
                                      (uint32_t)(last > 0 ? last * 1000 / E200_MEMO_RATE : 0)
                                : 0;
        static e200_capture_bookmark marks[E200_REC_BOOKMARKS_MAX];
        int nmarks = 0;
        char bpath[E200_PATH_MAX];
        FILE *bf = e200_capture_bookmarks_path(&a->store, id, bpath, sizeof bpath)
                       ? fopen(bpath, "rb")
                       : NULL;
        char line[128];
        while (bf && nmarks < E200_REC_BOOKMARKS_MAX && fgets(line, sizeof line, bf)) {
            unsigned long at;
            long long u;
            if (sscanf(line, "{\"at_ms\":%lu,\"unix_ms\":%lld}", &at, &u) == 2)
                marks[nmarks++] = (e200_capture_bookmark){(uint32_t)at, (int64_t)u};
        }
        if (bf) fclose(bf);
        save_recording(a, id, id_ms(id), 0, "", "", dur, marks, nmarks, true);
    }
    e200_dir_free(&list);
}

static void capture_memo(void *self, const char *app, const char *where)
{
    e200_capture_app *a = self;
    if (a->recording) {
        bookmark(a);
        return;
    }
    if (a->rec) {
        e200_recorder_stop(a->rec);
        memo_finish(a, true);
    } else {
        memo_start(a, app, where);
    }
}

/* Memos a power cut left: a .wav.part is finished and gets its capture;
 * a .wav without one (cut between the two) gets it too, unless it was
 * sent already and only the audio was left behind. */
static void recover_memos(e200_capture_app *a)
{
    e200_dir_list list;
    if (!a->have_store || !e200_dir_read(a->store.pending, &list)) return;
    for (size_t i = 0; i < list.count; i++) {
        const char *name = list.items[i].name;
        size_t n = strlen(name);
        char id[E200_CAPTURE_ID_SIZE];
        bool part = n == E200_CAPTURE_ID_SIZE - 1 + 9 && strcmp(name + n - 9, ".wav.part") == 0;
        bool wav = n == E200_CAPTURE_ID_SIZE - 1 + 4 && strcmp(name + n - 4, ".wav") == 0;
        if (list.items[i].is_dir || (!part && !wav)) continue;
        memcpy(id, name, E200_CAPTURE_ID_SIZE - 1);
        id[E200_CAPTURE_ID_SIZE - 1] = '\0';
        if (!e200_capture_id_valid(id)) continue;
        char path[E200_PATH_MAX];
        if (!e200_capture_audio_path(&a->store, id, path, sizeof path)) continue;
        uint32_t ms = 0;
        int rate = E200_MEMO_RATE;
        if (part) {
            if (!e200_wav_repair(path, &ms, &rate)) continue;
        } else {
            char json[E200_PATH_MAX], other[E200_PATH_MAX + 64];
            if (!e200_capture_pending_path(&a->store, id, json, sizeof json) ||
                e200_path_stat(json) == E200_PATH_FILE)
                continue; /* a whole capture */
            snprintf(other, sizeof other, "%s/%s.json", a->store.sent, id);
            bool sent = e200_path_stat(other) == E200_PATH_FILE;
            snprintf(other, sizeof other, "%s/%s.json", a->store.rejected, id);
            if (sent || e200_path_stat(other) == E200_PATH_FILE) {
                char to[E200_PATH_MAX + 64];
                snprintf(to, sizeof to, "%s/%s.wav", sent ? a->store.sent : a->store.rejected, id);
                rename(path, to);
                continue;
            }
            FILE *f = fopen(path, "rb");
            long size = f && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
            if (f) fclose(f);
            ms = size > E200_WAV_HEADER
                     ? (uint32_t)((uint64_t)(size - E200_WAV_HEADER) / 2u * 1000u / E200_MEMO_RATE)
                     : 0;
        }
        save_memo(a, id, id_ms(id), 0, "", "", ms, rate, true, NULL);
    }
    e200_dir_free(&list);
}

/* The meter's blocks: one for each 12 dB above -60 dBFS. */
static int meter_blocks(int level)
{
    return (level + 19) / 20;
}

static void capture_overlay(void *self, e200_fb *fb)
{
    e200_capture_app *a = self;
    char text[128];
    if (a->rec && a->recording && !(a->badge[0] && now_ms(a) < a->badge_until)) {
        e200_recorder_status st;
        e200_recorder_poll(a->rec, &st);
        char meter[16 * 3 + 1] = "";
        int filled = meter_blocks(st.level);
        for (int i = 0; i < 5; i++) strcat(meter, i < filled ? "\xE2\x96\xA0" : "\xE2\x96\xA1");
        char marks[16] = "";
        if (a->nbookmarks) snprintf(marks, sizeof marks, "\xE2\x97\x86%d ", a->nbookmarks);
        snprintf(text, sizeof text, " \xE2\x97\x8F REC %lu:%02lu:%02lu %s%s ",
                 (unsigned long)(st.ms / 3600000), (unsigned long)(st.ms / 60000 % 60),
                 (unsigned long)(st.ms / 1000 % 60), marks, meter);
    } else if (a->rec && !a->recording) {
        e200_recorder_status st;
        e200_recorder_poll(a->rec, &st);
        /* The level as five blocks of 12 dB, filled to the loudest sample. */
        char meter[16 * 3 + 1] = "";
        int filled = meter_blocks(st.level);
        for (int i = 0; i < 5; i++) strcat(meter, i < filled ? "\xE2\x96\xA0" : "\xE2\x96\xA1");
        snprintf(text, sizeof text, " \xE2\x97\x8F %lu:%02lu %s ", (unsigned long)(st.ms / 60000),
                 (unsigned long)(st.ms / 1000 % 60), meter); /* ● and ■□ */
    } else if (a->badge[0] && now_ms(a) < a->badge_until) {
        snprintf(text, sizeof text, " %s ", a->badge);
    } else {
        return;
    }
    const e200_font *font = e200_font_by_px(a->font_px);
    if (!font) font = &e200_font_shinonome16;
    e200_grid g;
    if (e200_grid_init(&g, fb, font) != 0) return;
    int cells = e200_text_cells(font, text);
    if (cells > g.cols) cells = g.cols;
    e200_grid_put(&g, g.cols - cells, 0, text, cells, E200_ATTR_INVERSE);
}

static bool capture_tick(void *self, uint64_t now, bool online)
{
    e200_capture_app *a = self;
    bool redraw = send_tick(a, now, online);
    if (a->ed.edits != a->draft_edits && now - a->typed_ms >= E200_CAPTURE_DRAFT_PAUSE_MS &&
        !e200_ime_active(&a->ime))
        write_draft(a);
    if (a->rec) {
        e200_recorder_status st;
        e200_recorder_poll(a->rec, &st);
        if (st.state != E200_RECORDER_RUNNING) {
            /* At its longest, or the input failed. */
            if (a->recording) record_finish(a);
            else memo_finish(a, false);
            return true;
        }
        int level = meter_blocks(st.level);
        if (st.ms / 1000 != a->memo_shown_s || level != a->memo_shown_level) {
            a->memo_shown_s = st.ms / 1000;
            a->memo_shown_level = level;
            redraw = true;
        }
    } else if (a->badge[0] && now >= a->badge_until) {
        a->badge[0] = '\0';
        redraw = true;
    }
    return redraw;
}

static bool capture_wants_tick(const void *self)
{
    (void)self;
    return false;
}

static bool capture_checkpoint(void *self)
{
    e200_capture_app *a = self;
    /* The power goes: a memo or recording ends here. */
    if (a->rec && a->recording) record_finish(a);
    else if (a->rec) memo_finish(a, true);
    if (a->ed.edits == a->draft_edits && !e200_ime_active(&a->ime)) return true;
    settle_ime(a);
    return write_draft(a);
}

static bool capture_asking(const void *self)
{
    return ((const e200_capture_app *)self)->mode == E200_CAPTURE_APP_DISCARD;
}

static void capture_render(void *self, e200_fb *fb)
{
    e200_capture_app *a = self;
    const e200_font *font = e200_font_by_px(a->font_px);
    if (!font) font = &e200_font_shinonome16;
    e200_grid g;
    e200_layout lay;
    if (e200_grid_init(&g, fb, font) != 0 || !e200_layout_compute(&g, &lay)) return;
    e200_fb_clear(fb);

    /* The row above the text says where the capture was made; the text
     * fills the rest. */
    e200_region text = lay.content;
    if (text.rows > 3) {
        char head[E200_PATH_MAX + 64];
        if (a->where[0]) snprintf(head, sizeof head, "%s: %s", a->from_app, a->where);
        else snprintf(head, sizeof head, "%s", a->from_app);
        e200_grid_fill(&g, text.col, text.row, text.cols, 1, E200_ATTR_NORMAL);
        int at = 0;
        /* Without a status row (short screens) the title goes here. */
        if (lay.status.rows == 0)
            at = e200_grid_put(&g, text.col, text.row, " Capture ", text.cols, E200_ATTR_INVERSE) + 1;
        if (at < text.cols)
            e200_grid_put(&g, text.col + at, text.row, head, text.cols - at, E200_ATTR_DIM);
        text.row++;
        text.rows--;
    }
    e200_edit_view v = {font, text.cols, text.rows};
    e200_editor *ed = &a->ed;
    char pre[E200_IME_TEXT_MAX];
    size_t ff = 0, ft = 0;
    size_t pre_len = e200_ime_preedit(&a->ime, pre, sizeof pre, &ff, &ft);
    size_t cursor = ed->cursor;
    bool selecting = ed->selecting;
    bool composing = pre_len > 0 && e200_buf_insert(&ed->buf, cursor, pre, pre_len);
    if (composing) {
        ed->pre_from = cursor;
        ed->pre_to = cursor + pre_len;
        ed->pre_focus_from = cursor + ff;
        ed->pre_focus_to = cursor + ft;
        ed->cursor = cursor + pre_len;
        ed->selecting = false;
    }
    e200_editor_scroll_to_cursor(ed, &v);
    e200_editor_draw(ed, &g, text);
    if (composing) {
        /* The candidates on the row under the cursor, or over it at the
         * bottom. */
        int y = -1;
        e200_row r;
        size_t len = e200_buf_len(&ed->buf);
        e200_editor_row_from(ed, &v, ed->top <= len ? ed->top : len, &r);
        for (int k = 0; k < v.rows; k++) {
            if (ed->cursor >= r.start && (r.next == E200_NO_ROW || ed->cursor < r.next)) {
                y = k;
                break;
            }
            if (r.next == E200_NO_ROW) break;
            e200_editor_row_from(ed, &v, r.next, &r);
        }
        if (y >= 0) {
            y = y + 1 < v.rows ? y + 1 : y - 1;
            if (y >= 0) e200_cand_draw(&a->ime, &g, text.col, text.row + y, v.cols);
        }
        e200_buf_delete(&ed->buf, cursor, pre_len);
        ed->cursor = cursor;
        ed->selecting = selecting;
        ed->pre_from = ed->pre_to = ed->pre_focus_from = ed->pre_focus_to = 0;
    }

    char info[80];
    const char *kana = a->ime.on ? "\xE3\x81\x82 " : ""; /* あ, as in Notes */
    if (a->msg[0]) snprintf(info, sizeof info, "%s%s", kana, a->msg);
    else if (a->hub_state[0]) snprintf(info, sizeof info, "%s%s", kana, a->hub_state);
    else if (a->waiting > 0) snprintf(info, sizeof info, "%s%d to send", kana, a->waiting);
    else snprintf(info, sizeof info, "%s", kana);
    e200_status_draw(&g, &lay, "Capture", info);
    static const char *const keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "Save",
    };
    e200_keybar_draw(&g, &lay, keys);
    if (a->mode == E200_CAPTURE_APP_DISCARD) {
        int free_row = 0;
        e200_dialog_draw(&a->dlg, &g, &lay, NULL, &free_row);
    }
}

void e200_capture_app_close(e200_capture_app *a)
{
    if (a->rec && a->recording) record_finish(a);
    else if (a->rec) memo_finish(a, true);
    e200_transcript_free(a->dict_tr);
    a->dict_tr = NULL;
    free(a->dict_text);
    a->dict_text = NULL;
    if (a->ed.edits != a->draft_edits) {
        settle_ime(a);
        write_draft(a);
    }
    e200_upload_free(a->up);
    a->up = NULL;
    memset(a->hub_key, 0, sizeof a->hub_key);
    e200_editor_free(&a->ed);
}

static const uint8_t capture_icon[E200_HOST_ICON_PX * 4] = {0};

const e200_host_app e200_capture_host_app = {
    .name = "Capture",
    .key = capture_key,
    .render = capture_render,
    .tick = capture_tick,
    .wants_tick = capture_wants_tick,
    .checkpoint = capture_checkpoint,
    .asking = capture_asking,
    .icon = capture_icon,
    .capture = capture_start,
    .memo = capture_memo,
    .record = capture_record,
    .overlay = capture_overlay,
};
