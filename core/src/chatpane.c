/* The conversation pane (chatpane.h). */
#include "e200/chatpane.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/capture.h"
#include "e200/font.h"
#include "e200/host.h"
#include "e200/ime_ui.h"
#include "e200/safefile.h"
#include "e200/utf8.h"

/* Shown while the transcript is empty. */
static const char hint[] = "Ask Hermes below; F10 sends.";
/* The same where the program is tried out with no Hub (host.h). */
static const char *const tryout_hint[] = {
    "Hermes needs the device.",
    "",
    "There it answers questions about",
    "your notes, from a server of yours.",
};

static bool needs_device(const e200_chatpane *p)
{
    return e200_tryout && !(p->hub_url[0] && p->hub_key[0]);
}

static void set_msg(e200_chatpane *p, const char *text)
{
    snprintf(p->msg, sizeof p->msg, "%s", text);
}

void e200_chatpane_init(e200_chatpane *p, const char *root)
{
    memset(p, 0, sizeof *p);
    snprintf(p->root, sizeof p->root, "%s", root ? root : "");
    e200_editor_init(&p->trans);
    e200_editor_init(&p->question);
    p->trans.markdown = true;
    e200_ime_init(&p->ime, NULL);
}

void e200_chatpane_set_hub(e200_chatpane *p, const char *url, const char *key)
{
    snprintf(p->hub_url, sizeof p->hub_url, "%s", url ? url : "");
    snprintf(p->hub_key, sizeof p->hub_key, "%s", key ? key : "");
    e200_chat_free(p->chat); /* made again with these at the next question */
    p->chat = NULL;
}

void e200_chatpane_set_env(e200_chatpane *p, int64_t (*unix_time)(void),
                           void (*random)(void *, size_t))
{
    p->unix_time = unix_time;
    p->random = random;
}

void e200_chatpane_set_japanese(e200_chatpane *p, e200_kkc *kkc)
{
    bool on = p->ime.on;
    e200_ime_init(&p->ime, kkc);
    p->ime.on = on && kkc;
}

static int64_t now_s(const e200_chatpane *p)
{
    return p->unix_time ? p->unix_time() : 0;
}

bool e200_chatpane_busy(const e200_chatpane *p)
{
    return p->state == E200_CHATPANE_THINKING || p->state == E200_CHATPANE_SEARCHING ||
           p->state == E200_CHATPANE_ANSWERING;
}

bool e200_chatpane_composing(const e200_chatpane *p)
{
    return e200_ime_active(&p->ime);
}

const char *e200_chatpane_path(const e200_chatpane *p)
{
    return p->log ? e200_chatlog_path(p->log) : "";
}

/* ---- The transcript ------------------------------------------------------- */

static size_t shift_down(size_t pos, size_t cut)
{
    return pos > cut ? pos - cut : 0;
}

/* Bring the transcript's copy up to the log: what was cut from the log's
 * front goes, what was added at its end comes. A cursor at the end stays
 * at the end, so that the answer is followed as it arrives. */
static void sync_trans(e200_chatpane *p)
{
    e200_editor *t = &p->trans;
    if (!p->log) return;
    size_t len, dropped;
    const char *text = e200_chatlog_text(p->log, &len, &dropped);
    size_t have = e200_buf_len(&t->buf);
    bool at_end = t->cursor == have && !t->selecting;
    if (dropped > p->trans_from) {
        size_t cut = dropped - p->trans_from;
        if (cut > have) cut = have;
        e200_buf_delete(&t->buf, 0, cut);
        t->cursor = shift_down(t->cursor, cut);
        t->anchor = shift_down(t->anchor, cut);
        t->top = shift_down(t->top, cut);
        p->trans_from = dropped;
        have = e200_buf_len(&t->buf);
    }
    size_t end = p->trans_from + have;
    if (dropped + len > end && end >= dropped) {
        e200_buf_insert(&t->buf, have, text + (end - dropped), dropped + len - end);
        if (at_end) t->cursor = e200_buf_len(&t->buf);
    }
}

static void reset_trans(e200_chatpane *p)
{
    e200_editor_free(&p->trans);
    e200_editor_init(&p->trans);
    p->trans.markdown = true;
    p->trans_from = 0;
    if (p->log) {
        size_t dropped;
        e200_chatlog_text(p->log, NULL, &dropped);
        p->trans_from = dropped;
    }
    sync_trans(p);
    p->trans.cursor = e200_buf_len(&p->trans.buf);
}

/* ---- Asking ------------------------------------------------------------------ */

static void save(e200_chatpane *p)
{
    if (!p->log || !e200_chatlog_dirty(p->log)) return;
    if (e200_chatlog_save(p->log, p->root))
        p->saves++;
    else
        set_msg(p, "Not saved");
}

static bool ensure_log(e200_chatpane *p)
{
    if (p->log) return true;
    uint8_t rnd[10] = {0};
    if (p->random) p->random(rnd, sizeof rnd);
    int64_t t = now_s(p);
    char id[E200_CAPTURE_ID_SIZE];
    e200_capture_make_id(id, t * 1000, rnd);
    p->log = e200_chatlog_new(id, t);
    if (!p->log) return false;
    reset_trans(p);
    return true;
}

static void fail(e200_chatpane *p, const char *why)
{
    p->state = E200_CHATPANE_FAILED;
    snprintf(p->why, sizeof p->why, "%s", why);
}

/* The end of an answer, whatever it was. */
static void finish(e200_chatpane *p, bool failed, const char *why)
{
    if (!p->answer_begun) e200_chatlog_answer_begin(p->log, now_s(p));
    p->answer_begun = false;
    e200_chatlog_answer_end(p->log, failed, why);
    sync_trans(p);
    save(p);
}

static void stop(e200_chatpane *p)
{
    if (!e200_chatpane_busy(p)) return;
    if (p->chat) e200_chat_cancel(p->chat);
    finish(p, true, NULL);
    p->state = E200_CHATPANE_READY;
    set_msg(p, "Stopped");
}

static void clear_question(e200_chatpane *p)
{
    e200_editor_free(&p->question);
    e200_editor_init(&p->question);
}

static void drop_quotes(e200_chatpane *p)
{
    for (int i = 0; i < p->n_quotes; i++) free(p->quotes[i].text);
    memset(p->quotes, 0, sizeof p->quotes);
    p->n_quotes = 0;
}

bool e200_chatpane_quote(e200_chatpane *p, const char *path, int line, const char *text,
                         size_t len)
{
    if (p->n_quotes >= E200_CHAT_QUOTES_MAX) {
        set_msg(p, "8 quotes max");
        return false;
    }
    e200_chatpane_quoted *q = &p->quotes[p->n_quotes];
    q->text = malloc(len + 1);
    if (!q->text) {
        set_msg(p, "No memory");
        return false;
    }
    memcpy(q->text, text, len);
    q->text[len] = '\0';
    q->len = len;
    q->line = line;
    snprintf(q->path, sizeof q->path, "%s", path ? path : "");
    p->n_quotes++;
    set_msg(p, "Quoted");
    return true;
}

static void send(e200_chatpane *p, const char *where)
{
    if (e200_chatpane_busy(p)) {
        set_msg(p, "Esc stops it");
        return;
    }
    size_t len = e200_buf_len(&p->question.buf);
    char *q = malloc(len + 1);
    if (!q) {
        set_msg(p, "No memory");
        return;
    }
    e200_buf_copy(&p->question.buf, 0, len, q);
    q[len] = '\0';
    size_t a = 0;
    while (a < len && strchr(" \t\r\n", q[a])) a++;
    if (a == len && p->n_quotes == 0) {
        free(q);
        set_msg(p, "Nothing to ask");
        return;
    }
    if (!p->hub_url[0] || !p->hub_key[0]) {
        free(q);
        fail(p, needs_device(p) ? "Needs device" : "No Hub set");
        return;
    }
    if (p->offline) { /* at once, rather than after the connection times out */
        free(q);
        fail(p, "Offline");
        return;
    }
    if (!p->chat) p->chat = e200_chat_new(p->hub_url, p->hub_key);
    if (!p->chat || !ensure_log(p)) {
        free(q);
        fail(p, p->chat ? "No memory" : "No Hub set");
        return;
    }
    e200_chat_request req = {0};
    req.conversation = e200_chatlog_conversation(p->log);
    req.session = e200_chatlog_session(p->log);
    req.question = q;
    req.question_len = len;
    e200_chat_quote quotes[E200_CHAT_QUOTES_MAX];
    for (int i = 0; i < p->n_quotes; i++)
        quotes[i] = (e200_chat_quote){p->quotes[i].path, p->quotes[i].line, p->quotes[i].text,
                                      p->quotes[i].len};
    req.quotes = quotes;
    req.n_quotes = (size_t)p->n_quotes;
    req.app = "Notes";
    req.where = where ? where : "";
    if (!e200_chatlog_ask(p->log, now_s(p), &req) || !e200_chat_ask(p->chat, &req)) {
        free(q);
        fail(p, "No memory");
        return;
    }
    free(q);
    clear_question(p);
    drop_quotes(p);
    p->state = E200_CHATPANE_THINKING;
    p->why[0] = p->tool[0] = '\0';
    p->have = 0;
    p->answer_begun = false;
    p->tools_seen = 0;
    p->trans.cursor = e200_buf_len(&p->trans.buf);
    p->trans.selecting = false;
    sync_trans(p);
    p->trans.cursor = e200_buf_len(&p->trans.buf);
}

/* A few words for a failure, short enough for the key bar's info field. */
static const char *failure(const e200_chat_status *st)
{
    switch (st->error) {
    case E200_CHAT_ERR_CONNECT: return "Hub offline";
    case E200_CHAT_ERR_HTTP:
        if (st->http_status == 401 || st->http_status == 403) return "Hub refused";
        if (st->http_status == 503) return "No Hermes";
        return "Hub error";
    case E200_CHAT_ERR_TIMEOUT: return "Timed out";
    case E200_CHAT_ERR_HERMES: return "Hermes failed";
    default: return "Cut off";
    }
}

bool e200_chatpane_tick(e200_chatpane *p, uint64_t now_ms, bool online)
{
    p->offline = !online;
    if (!e200_chatpane_busy(p) || !p->chat) {
        p->offline_since = 0;
        return false;
    }
    if (online) {
        p->offline_since = 0;
    } else if (!p->offline_since) {
        p->offline_since = now_ms ? now_ms : 1;
    } else if (now_ms - p->offline_since >= E200_CHATPANE_OFFLINE_MS) {
        e200_chat_cancel(p->chat);
        finish(p, true, "Offline");
        fail(p, "Offline");
        p->offline_since = 0;
        return true;
    }
    bool changed = false;
    e200_chat_status st;
    e200_chat_state s;
    char buf[2048];
    size_t n;
    for (;;) {
        s = e200_chat_poll(p->chat, &st, p->have, buf, sizeof buf, &n);
        if (n == 0) break;
        if (!p->answer_begun) {
            e200_chatlog_answer_begin(p->log, now_s(p));
            p->answer_begun = true;
        }
        e200_chatlog_answer_add(p->log, buf, n);
        p->have += n;
        changed = true;
    }
    if (st.session[0]) e200_chatlog_set_session(p->log, st.session);
    if (st.tools != p->tools_seen) {
        p->tools_seen = st.tools;
        snprintf(p->tool, sizeof p->tool, "%s", st.tool);
        if (p->state != E200_CHATPANE_ANSWERING) p->state = E200_CHATPANE_SEARCHING;
        changed = true;
    }
    if (p->answer_begun && p->state != E200_CHATPANE_ANSWERING && s == E200_CHAT_BUSY) {
        p->state = E200_CHATPANE_ANSWERING;
        changed = true;
    }
    if (s == E200_CHAT_DONE) {
        finish(p, false, NULL);
        p->state = E200_CHATPANE_READY;
        return true;
    }
    if (s == E200_CHAT_FAILED) {
        const char *why = failure(&st);
        char line[160];
        if (st.error == E200_CHAT_ERR_HERMES && st.why[0])
            snprintf(line, sizeof line, "%s", st.why);
        else if (st.error == E200_CHAT_ERR_HTTP)
            snprintf(line, sizeof line, "%s (%d)", why, st.http_status);
        else
            snprintf(line, sizeof line, "%s", why);
        finish(p, true, line);
        fail(p, why);
        return true;
    }
    if (s == E200_CHAT_IDLE) { /* let go of elsewhere */
        p->state = E200_CHATPANE_READY;
        return true;
    }
    if (changed) sync_trans(p);
    return changed;
}

const char *e200_chatpane_status(const e200_chatpane *p)
{
    if (p->msg[0]) return p->msg;
    switch (p->state) {
    case E200_CHATPANE_THINKING: return "Thinking";
    case E200_CHATPANE_SEARCHING: return "Searching\xE2\x80\xA6";
    case E200_CHATPANE_ANSWERING: return "Answering";
    case E200_CHATPANE_FAILED: return p->why;
    default: return "";
    }
}

void e200_chatpane_new(e200_chatpane *p)
{
    stop(p);
    save(p);
    e200_chatlog_free(p->log);
    p->log = NULL;
    reset_trans(p);
    drop_quotes(p);
    p->state = E200_CHATPANE_READY;
    p->why[0] = '\0';
    p->in_trans = false;
}

bool e200_chatpane_continue(e200_chatpane *p, const char *path, char *why, size_t why_cap)
{
    e200_chatlog *log = e200_chatlog_load(path, why, why_cap);
    if (!log) return false;
    stop(p);
    save(p);
    e200_chatlog_free(p->log);
    p->log = log;
    reset_trans(p);
    p->state = E200_CHATPANE_READY;
    p->why[0] = '\0';
    p->in_trans = false;
    return true;
}

void e200_chatpane_free(e200_chatpane *p)
{
    if (e200_chatpane_busy(p)) stop(p);
    save(p);
    e200_chat_free(p->chat);
    p->chat = NULL;
    e200_chatlog_free(p->log);
    p->log = NULL;
    e200_editor_free(&p->trans);
    e200_editor_free(&p->question);
    drop_quotes(p);
    memset(p->hub_key, 0, sizeof p->hub_key);
}

/* ---- Keys ---------------------------------------------------------------------- */

static e200_edit_view trans_view(const e200_chatpane *p)
{
    e200_edit_view v = {p->font ? p->font : &e200_font_shinonome16, p->cols > 0 ? p->cols : 40,
                        p->rows - 1 - p->q_rows - p->quote_row > 0
                            ? p->rows - 1 - p->q_rows - p->quote_row
                            : 8};
    return v;
}

static e200_edit_view question_view(const e200_chatpane *p)
{
    e200_edit_view v = {p->font ? p->font : &e200_font_shinonome16,
                        p->cols > 2 ? p->cols - 2 : 38, p->q_rows > 0 ? p->q_rows : 2};
    return v;
}

static bool on_last_row(const e200_editor *e, const e200_edit_view *v)
{
    e200_row r;
    e200_editor_row_of(e, v, e->cursor, &r);
    return r.next == E200_NO_ROW;
}

static bool on_first_row(const e200_editor *e, const e200_edit_view *v)
{
    e200_row r;
    e200_editor_row_of(e, v, e->cursor, &r);
    return r.start == 0;
}

/* Moving keys, for either editor. True if it was one. */
static bool move_key(e200_editor *e, const e200_edit_view *v, const e200_key_event *ev)
{
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0;
    bool ctrl = (ev->mods & E200_MOD_CTRL) != 0;
    if (ev->mods & E200_MOD_ALT) return false;
    switch (ev->key) {
    case E200_KEY_LEFT:
        e200_editor_move(e, v, ctrl ? E200_MOVE_WORD_LEFT : E200_MOVE_LEFT, shift);
        return true;
    case E200_KEY_RIGHT:
        e200_editor_move(e, v, ctrl ? E200_MOVE_WORD_RIGHT : E200_MOVE_RIGHT, shift);
        return true;
    case E200_KEY_UP: e200_editor_move(e, v, E200_MOVE_UP, shift); return true;
    case E200_KEY_DOWN: e200_editor_move(e, v, E200_MOVE_DOWN, shift); return true;
    case E200_KEY_PAGE_UP: e200_editor_move(e, v, E200_MOVE_PAGE_UP, shift); return true;
    case E200_KEY_PAGE_DOWN: e200_editor_move(e, v, E200_MOVE_PAGE_DOWN, shift); return true;
    case E200_KEY_HOME:
        e200_editor_move(e, v, ctrl ? E200_MOVE_DOC_START : E200_MOVE_LINE_START, shift);
        return true;
    case E200_KEY_END:
        e200_editor_move(e, v, ctrl ? E200_MOVE_DOC_END : E200_MOVE_LINE_END, shift);
        return true;
    default: return false;
    }
}

static bool is_typing(const e200_key_event *ev)
{
    if (ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) return e200_ime_is_toggle(ev);
    return (ev->key == E200_KEY_CHAR && ev->ch >= 0x20) || ev->key == E200_KEY_KANA ||
           ev->key == E200_KEY_ENTER || ev->key == E200_KEY_BACKSPACE;
}

static e200_chatpane_key_result trans_key(e200_chatpane *p, const e200_key_event *ev)
{
    e200_editor *t = &p->trans;
    e200_edit_view v = trans_view(p);
    bool ctrl = (ev->mods & E200_MOD_CTRL) != 0;
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0;
    if (ev->key == E200_KEY_DOWN && !shift && !ctrl && on_last_row(t, &v)) {
        t->selecting = false;
        p->in_trans = false;
        return E200_CHATPANE_KEY_USED;
    }
    if (move_key(t, &v, ev)) return E200_CHATPANE_KEY_USED;
    if (ctrl && ev->key == E200_KEY_CHAR) {
        switch (ev->ch) {
        case 'a': case 'A': e200_editor_select_all(t); return E200_CHATPANE_KEY_USED;
        case 'c': case 'C':
            if (e200_editor_copy(t)) {
                /* One clipboard for the pane: the question's. */
                free(p->question.clip);
                p->question.clip = t->clip;
                p->question.clip_len = t->clip_len;
                t->clip = NULL;
                t->clip_len = 0;
                set_msg(p, "Copied");
            }
            return E200_CHATPANE_KEY_USED;
        default: break;
        }
    }
    return E200_CHATPANE_KEY_IGNORED;
}

static void check(e200_chatpane *p, bool ok)
{
    if (!ok) set_msg(p, "No memory");
}

static e200_chatpane_key_result question_key(e200_chatpane *p, const e200_key_event *ev)
{
    e200_editor *q = &p->question;
    e200_edit_view v = question_view(p);
    bool ctrl = (ev->mods & E200_MOD_CTRL) != 0;
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0;
    bool alt = (ev->mods & E200_MOD_ALT) != 0;
    if (ev->key == E200_KEY_UP && !shift && !ctrl && on_first_row(q, &v) &&
        e200_buf_len(&p->trans.buf) > 0) {
        q->selecting = false;
        p->in_trans = true;
        /* Onto the end of the last answer's text, past the blank lines. */
        e200_editor *t = &p->trans;
        size_t end = e200_buf_len(&t->buf);
        while (end > 0 && strchr(" \t\r\n", e200_buf_at(&t->buf, end - 1))) end--;
        t->cursor = end;
        t->selecting = false;
        t->goal_col = -1;
        return E200_CHATPANE_KEY_USED;
    }
    if (move_key(q, &v, ev)) return E200_CHATPANE_KEY_USED;
    switch (ev->key) {
    case E200_KEY_CHAR:
        if (alt) return E200_CHATPANE_KEY_IGNORED;
        if (ctrl) {
            switch (ev->ch) {
            case 'z': case 'Z':
                if (!e200_editor_undo(q)) set_msg(p, "No more undo");
                return E200_CHATPANE_KEY_USED;
            case 'y': case 'Y':
                if (!e200_editor_redo(q)) set_msg(p, "No more redo");
                return E200_CHATPANE_KEY_USED;
            case 'a': case 'A': e200_editor_select_all(q); return E200_CHATPANE_KEY_USED;
            case 'c': case 'C':
                if (e200_editor_copy(q)) set_msg(p, "Copied");
                return E200_CHATPANE_KEY_USED;
            case 'x': case 'X': e200_editor_cut(q); return E200_CHATPANE_KEY_USED;
            case 'v': case 'V': check(p, e200_editor_paste(q)); return E200_CHATPANE_KEY_USED;
            default: return E200_CHATPANE_KEY_IGNORED;
            }
        }
        if (ev->ch >= 0x20) {
            char enc[4];
            int n = e200_utf8_encode(ev->ch, enc);
            if (n > 0) check(p, e200_editor_insert(q, enc, (size_t)n));
        }
        return E200_CHATPANE_KEY_USED;
    case E200_KEY_ENTER:
        if (ctrl || alt) return E200_CHATPANE_KEY_IGNORED;
        check(p, e200_editor_insert(q, "\n", 1));
        return E200_CHATPANE_KEY_USED;
    case E200_KEY_BACKSPACE:
        if (e200_buf_len(&q->buf) == 0 && p->n_quotes > 0) {
            p->n_quotes--;
            free(p->quotes[p->n_quotes].text);
            memset(&p->quotes[p->n_quotes], 0, sizeof p->quotes[p->n_quotes]);
            set_msg(p, "Quote dropped");
            return E200_CHATPANE_KEY_USED;
        }
        check(p, e200_editor_backspace(q));
        return E200_CHATPANE_KEY_USED;
    case E200_KEY_DELETE: check(p, e200_editor_delete(q)); return E200_CHATPANE_KEY_USED;
    case E200_KEY_TAB: return E200_CHATPANE_KEY_USED;
    default: return E200_CHATPANE_KEY_IGNORED;
    }
}

e200_chatpane_key_result e200_chatpane_key(e200_chatpane *p, const e200_key_event *ev,
                                           const char *where)
{
    bool ctrl = (ev->mods & E200_MOD_CTRL) != 0;
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0;
    bool alt = (ev->mods & E200_MOD_ALT) != 0;
    p->msg[0] = '\0';
    if (p->in_trans && is_typing(ev)) {
        /* Typing goes into the question, at its end. */
        p->in_trans = false;
        p->trans.selecting = false;
        p->question.cursor = e200_buf_len(&p->question.buf);
        p->question.selecting = false;
    }
    bool plain = !ctrl && !shift && !alt;
    if ((ev->key == E200_KEY_F10 && plain) || (ev->key == E200_KEY_ENTER && ctrl && !alt)) {
        /* Text still being composed goes into the question first. */
        if (e200_ime_active(&p->ime)) {
            e200_key_event enter = {E200_KEY_ENTER, 0, 0};
            e200_ime_key(&p->ime, &enter);
            if (p->ime.out_len)
                check(p, e200_editor_insert(&p->question, p->ime.out, p->ime.out_len));
            p->ime.out_len = 0;
            e200_ime_reset(&p->ime);
        }
        p->in_trans = false;
        send(p, where);
        return E200_CHATPANE_KEY_USED;
    }
    if (!p->in_trans) {
        if (p->ime.kkc) {
            e200_edit_view v = question_view(p);
            bool used = e200_cand_key(&p->ime, ev, v.font, v.cols) || e200_ime_key(&p->ime, ev);
            if (p->ime.out_len) {
                check(p, e200_editor_insert(&p->question, p->ime.out, p->ime.out_len));
                p->ime.out_len = 0;
            }
            if (used) return E200_CHATPANE_KEY_USED;
        } else if (e200_ime_is_toggle(ev)) {
            set_msg(p, "No kana input");
            return E200_CHATPANE_KEY_USED;
        }
    }
    if (ev->key == E200_KEY_ESC || (ev->key == E200_KEY_F9 && plain)) {
        if (e200_chatpane_busy(p)) {
            stop(p);
            return E200_CHATPANE_KEY_USED;
        }
        if (p->state == E200_CHATPANE_FAILED) p->state = E200_CHATPANE_READY;
        return ev->key == E200_KEY_ESC ? E200_CHATPANE_KEY_LEAVE : E200_CHATPANE_KEY_USED;
    }
    return p->in_trans ? trans_key(p, ev) : question_key(p, ev);
}

/* ---- Drawing --------------------------------------------------------------------- */

/* The question with text being composed shown in it, and its candidates on
 * the row above the question. */
static void draw_question(e200_chatpane *p, const e200_grid *g, e200_region q, int cand_row)
{
    e200_editor *ed = &p->question;
    e200_edit_view v = {g->font, q.cols, q.rows};
    char pre[E200_IME_TEXT_MAX];
    size_t ff = 0, ft = 0;
    size_t pre_len = e200_ime_preedit(&p->ime, pre, sizeof pre, &ff, &ft);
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
    e200_editor_draw(ed, g, q);
    if (composing) {
        if (cand_row >= 0) e200_cand_draw(&p->ime, g, q.col, cand_row, q.cols);
        e200_buf_delete(&ed->buf, cursor, pre_len);
        ed->cursor = cursor;
        ed->selecting = selecting;
        ed->pre_from = ed->pre_to = ed->pre_focus_from = ed->pre_focus_to = 0;
    }
}

void e200_chatpane_draw(e200_chatpane *p, const e200_grid *g, e200_region r, bool focused)
{
    if (r.rows < 3 || r.cols < 8) return;
    p->font = g->font;
    p->cols = r.cols;
    p->rows = r.rows;
    p->q_rows = r.rows >= 20 ? 4 : r.rows >= 9 ? 2 : 1;
    e200_grid_fill(g, r.col, r.row, r.cols, r.rows, E200_ATTR_NORMAL);

    /* The title row: who, the session, the state. */
    e200_grid_fill(g, r.col, r.row, r.cols, 1, E200_ATTR_INVERSE);
    int at = e200_grid_put(g, r.col, r.row, " Hermes ", r.cols, E200_ATTR_INVERSE);
    const char *state = e200_chatpane_status(p);
    int state_cells = state[0] ? e200_text_cells(g->font, state) + 1 : 0;
    if (state_cells > r.cols - at) state_cells = 0;
    const char *session = p->log ? e200_chatlog_session(p->log) : "";
    int room = r.cols - at - state_cells - 1;
    if (room > 0)
        e200_grid_put(g, r.col + at, r.row, session[0] ? session : "new", room, E200_ATTR_INVERSE);
    if (state_cells)
        e200_grid_put(g, r.col + r.cols - state_cells, r.row, state, state_cells - 1,
                      E200_ATTR_INVERSE);

    /* The transcript. */
    p->quote_row = p->n_quotes > 0 && r.rows - 1 - p->q_rows > 2;
    e200_region t = {r.col, (uint16_t)(r.row + 1), r.cols,
                     (uint16_t)(r.rows - 1 - p->q_rows - p->quote_row)};
    if (e200_buf_len(&p->trans.buf) == 0 && needs_device(p)) {
        for (int i = 0; i < (int)(sizeof tryout_hint / sizeof tryout_hint[0]) && i < t.rows; i++)
            e200_grid_put(g, t.col, t.row + i, tryout_hint[i], t.cols,
                          i == 0 ? E200_ATTR_BOLD : E200_ATTR_NORMAL);
    } else if (e200_buf_len(&p->trans.buf) == 0) {
        e200_grid_put(g, t.col, t.row, hint, t.cols, E200_ATTR_DIM);
    } else {
        e200_edit_view v = {g->font, t.cols, t.rows};
        p->trans.no_cursor = !(focused && p->in_trans);
        e200_editor_scroll_to_cursor(&p->trans, &v);
        e200_editor_draw(&p->trans, g, t);
    }
    e200_rect line = e200_grid_rect(g, r.col, t.row + t.rows - 1, r.cols, 1);
    e200_fb_hline(g->fb, line.x, line.y + line.h - 1, line.w, E200_BLACK);

    /* The quotes waiting, then the question after a prompt. */
    int qrow = t.row + t.rows;
    if (p->quote_row) {
        char qline[160] = "Quote:";
        for (int i = 0; i < p->n_quotes; i++) {
            size_t n = strlen(qline);
            const char *name = strrchr(p->quotes[i].path, '/');
            name = name ? name + 1 : p->quotes[i].path;
            snprintf(qline + n, sizeof qline - n, "%s %s:%d", i ? "," : "",
                     name[0] ? name : "text", p->quotes[i].line);
        }
        e200_grid_put(g, r.col, qrow, qline, r.cols, E200_ATTR_DIM);
        qrow++;
    }
    e200_grid_put(g, r.col, qrow, ">", 1, E200_ATTR_BOLD);
    e200_region q = {(uint16_t)(r.col + 2), (uint16_t)qrow, (uint16_t)(r.cols - 2),
                     (uint16_t)p->q_rows};
    p->question.no_cursor = !(focused && !p->in_trans);
    draw_question(p, g, q, qrow - 1);
}

/* ---- Taking text for the note ------------------------------------------------------ */

static bool turn_at(const char *s, size_t n, const char *who)
{
    size_t k = strlen(who);
    return n >= k && memcmp(s, who, k) == 0 && (n == k || s[k] == ' ' || s[k] == '\n');
}

char *e200_chatpane_take(e200_chatpane *p, size_t *len)
{
    e200_editor *t = &p->trans;
    size_t from, to;
    if (p->in_trans && e200_editor_selection(t, &from, &to)) {
        char *s = malloc(to - from + 1);
        if (!s) {
            set_msg(p, "No memory");
            return NULL;
        }
        e200_buf_copy(&t->buf, from, to - from, s);
        s[to - from] = '\0';
        *len = to - from;
        return s;
    }
    size_t n = e200_buf_len(&t->buf);
    char *all = malloc(n + 1);
    if (!all) {
        set_msg(p, "No memory");
        return NULL;
    }
    e200_buf_copy(&t->buf, 0, n, all);
    all[n] = '\0';
    size_t pos = p->in_trans ? t->cursor : n;

    /* The answer: the turn the cursor is in when it is Hermes's, else the
     * first of Hermes's after it. */
    size_t start = (size_t)-1, end = n;
    bool want_next = false; /* the cursor is in a You turn, or before any */
    bool found = false;
    for (size_t at = 0; at < n;) {
        const char *nl = memchr(all + at, '\n', n - at);
        size_t le = nl ? (size_t)(nl - all) : n;
        bool you = turn_at(all + at, le - at, "**You**");
        bool hermes = turn_at(all + at, le - at, "**Hermes**");
        if (you || hermes) {
            if (found) { /* the turn after the answer ends it */
                end = at;
                break;
            }
            if (at <= pos) {
                start = hermes ? le + 1 : (size_t)-1;
                want_next = !hermes;
            } else if (hermes && (want_next || start == (size_t)-1)) {
                start = le + 1;
                found = true;
            } else {
                found = start != (size_t)-1;
                if (found) {
                    end = at;
                    break;
                }
            }
        }
        at = nl ? le + 1 : n;
    }
    if (start == (size_t)-1 || start > n) {
        free(all);
        set_msg(p, "No answer here");
        return NULL;
    }
    /* Without the blank lines around it and the line saying it stopped. */
    while (start < end && (all[start] == '\n' || all[start] == '\r')) start++;
    while (end > start && strchr(" \t\r\n", all[end - 1])) end--;
    size_t ls = end;
    while (ls > start && all[ls - 1] != '\n') ls--;
    if (end - ls > 10 && memcmp(all + ls, "*(Stopped", 9) == 0) {
        end = ls;
        while (end > start && strchr(" \t\r\n", all[end - 1])) end--;
    }
    if (end <= start) {
        free(all);
        set_msg(p, "No answer here");
        return NULL;
    }
    memmove(all, all + start, end - start);
    all[end - start] = '\0';
    *len = end - start;
    return all;
}

/* ---- The draft -------------------------------------------------------------------- */

bool e200_chatpane_save_draft(e200_chatpane *p, const char *file, bool shown, bool focus)
{
    if (e200_chatpane_busy(p)) stop(p);
    save(p);
    /* Text being composed goes in as it stands. */
    if (e200_ime_active(&p->ime)) {
        e200_key_event enter = {E200_KEY_ENTER, 0, 0};
        e200_ime_key(&p->ime, &enter);
        if (p->ime.out_len) e200_editor_insert(&p->question, p->ime.out, p->ime.out_len);
        p->ime.out_len = 0;
        e200_ime_reset(&p->ime);
    }
    size_t len = e200_buf_len(&p->question.buf);
    char *q = malloc(len + 1);
    if (!q) return false;
    e200_buf_copy(&p->question.buf, 0, len, q);
    FILE *f = e200_safe_begin(file);
    if (!f) {
        free(q);
        return false;
    }
    bool ok = fprintf(f, "esp200-chat-draft 1\nshown %d\nfocus %d\nconversation %s\nquestion %zu\n",
                      shown ? 1 : 0, focus ? 1 : 0, e200_chatpane_path(p), len) > 0 &&
              fwrite(q, 1, len, f) == len;
    free(q);
    return e200_safe_finish(f, file, ok);
}

bool e200_chatpane_load_draft(e200_chatpane *p, const char *file, bool *shown, bool *focus)
{
    e200_safe_recover(file);
    FILE *f = fopen(file, "rb");
    if (!f) return false;
    char line[600];
    int sh = 0, fo = 0;
    size_t len = 0;
    char conv[sizeof line] = "";
    bool ok = fgets(line, sizeof line, f) && strcmp(line, "esp200-chat-draft 1\n") == 0 &&
              fgets(line, sizeof line, f) && sscanf(line, "shown %d", &sh) == 1 &&
              fgets(line, sizeof line, f) && sscanf(line, "focus %d", &fo) == 1 &&
              fgets(line, sizeof line, f) && strncmp(line, "conversation ", 13) == 0;
    if (ok) {
        snprintf(conv, sizeof conv, "%s", line + 13);
        conv[strcspn(conv, "\n")] = '\0';
        ok = fgets(line, sizeof line, f) && sscanf(line, "question %zu", &len) == 1 &&
             len <= 64 * 1024;
    }
    char *q = ok ? malloc(len + 1) : NULL;
    ok = q && fread(q, 1, len, f) == len;
    fclose(f);
    if (!ok) {
        free(q);
        return false;
    }
    char why[48];
    if (conv[0]) e200_chatpane_continue(p, conv, why, sizeof why);
    clear_question(p);
    e200_editor_insert(&p->question, q, len);
    free(q);
    p->in_trans = false;
    *shown = sh != 0;
    *focus = fo != 0;
    return true;
}
