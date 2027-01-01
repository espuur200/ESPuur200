#include "e200/app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "e200/grid.h"
#include "e200/ime_ui.h"
#include "e200/indicator.h"
#include "e200/layout.h"
#include "e200/llmconv.h"
#include "e200/markdown.h"
#include "e200/notesearch.h"
#include "e200/rnote.h"
#include "e200/session.h"
#include "e200/utf8.h"

#define LINK_LINE_MAX 16384
/* The largest note Insert reads: as large as a note that opens. */
#define E200_INSERT_MAX (4u << 20)
#define E200_RULER_MAX 256
/* Read so much of the vault in each tick while searching it: keys (Esc)
 * are still read about ten times a second on the card, as with Filer's
 * Text Search. */
#define SEARCH_BUDGET (32 * 1024)

/* ---- Small helpers ------------------------------------------------------ */

static void set_msg(e200_app *app, const char *text)
{
    size_t n = strlen(text);
    if (n >= sizeof app->msg) n = sizeof app->msg - 1;
    memcpy(app->msg, text, n);
    app->msg[n] = '\0';
}

/* The font of the interface: the bars, menus, dialogs and the candidates.
 * Up to 16 dots it is the note's; above, only the note's text takes the
 * size and the rest keeps the size the other apps have (ADR-0007). */
static const e200_font *ui_font(const e200_app *app)
{
    const e200_font *f = app->font_px <= E200_FONT_BITMAP_MAX
                             ? e200_font_by_px(app->font_px)
                             : e200_font_by_px(app->profile.default_font_px);
    return f ? f : &e200_font_shinonome16;
}

/* The font of the note's text: Character Size's, or the interface's when
 * that size has gone (a fonts file without it). */
static const e200_font *text_font(const e200_app *app)
{
    const e200_font *f = e200_font_by_px(app->font_px);
    return f ? f : ui_font(app);
}

/* The layout, with the status row given to the text when View, Status is
 * off. */
static bool app_layout(const e200_app *app, const e200_grid *g, e200_layout *l)
{
    if (!e200_layout_compute(g, l)) return false;
    if (app->hide_status && l->status.rows > 0) {
        l->content.row = l->status.row;
        l->content.rows = (uint16_t)(l->content.rows + l->status.rows);
        l->status.rows = 0;
    }
    return true;
}

/* The conversation pane side by side with the note. */
static bool chat_split(const e200_app *app, const e200_layout *l)
{
    return app->chat && app->chat_shown && l->content.cols >= E200_CHATPANE_SPLIT_COLS;
}

/* Where the conversation pane goes: the right half, or all of the
 * content when it is shown alone. */
static e200_region chat_region(const e200_app *app, const e200_layout *l)
{
    e200_region r = l->content;
    if (chat_split(app, l)) {
        uint16_t w0 = (uint16_t)((r.cols - 1) / 2);
        r.col = (uint16_t)(r.col + w0 + 1);
        r.cols = (uint16_t)(r.cols - w0 - 1);
    }
    return r;
}

static e200_chatpane *chat_pane(e200_app *app);
static bool chat_busy(const e200_app *app);
static bool chat_tick(e200_app *app, uint64_t now_ms, bool online);
static bool chat_key(e200_app *app, const e200_key_event *ev);
static bool note_is_chat(const e200_app *app);
static void chat_continue(e200_app *app);

/* Where the text goes: the content less a ruler row when one is shown,
 * and no wider than the right margin. *ruler is the ruler's row, or -1. */
static e200_region text_region(const e200_app *app, const e200_layout *l, int *ruler)
{
    e200_region r = l->content;
    *ruler = -1;
    if (chat_split(app, l)) r.cols = (uint16_t)((r.cols - 1) / 2);
    if (app->ruler && r.rows > 3) {
        *ruler = r.row;
        r.row++;
        r.rows--;
    }
    if (app->wrap_cols > 0 && app->wrap_cols < r.cols) r.cols = (uint16_t)app->wrap_cols;
    return r;
}

/* The note's text: a grid in its font and the region of it the text
 * takes, with the ruler's row in that grid or -1. In the interface's
 * font the grid is the screen's; in a larger one it is a grid of its own
 * over the pixels the text has (its side of the conversation pane). */
typedef struct {
    e200_grid g;
    e200_region r;
    int ruler;
} text_area;

static text_area text_area_of(const e200_app *app, const e200_grid *ui, const e200_layout *l)
{
    text_area t;
    t.g = *ui;
    const e200_font *tf = text_font(app);
    if (tf == ui->font) {
        t.r = text_region(app, l, &t.ruler);
        return t;
    }
    e200_region c = l->content;
    if (chat_split(app, l)) c.cols = (uint16_t)((c.cols - 1) / 2);
    e200_rect px = e200_grid_rect(ui, c.col, c.row, c.cols, c.rows);
    t.g.font = tf;
    t.g.origin_x = px.x;
    t.g.origin_y = px.y;
    t.g.cols = (uint16_t)(px.w / tf->cell_w);
    t.g.rows = (uint16_t)(px.h / tf->cell_h);
    t.r = (e200_region){0, 0, t.g.cols, t.g.rows};
    t.ruler = -1;
    if (app->ruler && t.r.rows > 3) {
        t.ruler = 0;
        t.r.row++;
        t.r.rows--;
    }
    if (app->wrap_cols > 0 && app->wrap_cols < t.r.cols) t.r.cols = (uint16_t)app->wrap_cols;
    return t;
}

/* The screen's grid as e200_grid_init makes it, for working out sizes
 * without drawing. */
static e200_grid sizing_grid(const e200_app *app)
{
    const e200_font *font = ui_font(app);
    e200_grid g = {0};
    g.font = font;
    g.cols = (uint16_t)(app->profile.width / font->cell_w);
    g.rows = (uint16_t)(app->profile.height / font->cell_h);
    return g;
}

/* Work out the text window for the current panel and font. Returns false if
 * the screen is too small for the layout. */
static bool app_view(const e200_app *app, e200_edit_view *v)
{
    /* The layout reads only the grid's size. */
    e200_grid g = sizing_grid(app);
    e200_layout l;
    bool ok = app_layout(app, &g, &l);
    text_area t = text_area_of(app, &g, &l);
    v->font = t.g.font;
    v->cols = ok ? t.r.cols : E200_GRID_MIN_COLS;
    v->rows = ok ? t.r.rows : 1;
    return ok;
}

/* Where the candidates of Japanese input go, in the interface's font: the
 * columns under the note's text. */
static void cand_span(const e200_grid *ui, const e200_layout *l, const text_area *t, int *col,
                      int *cols)
{
    *col = l->content.col;
    *cols = t->r.cols * t->g.font->cell_w / ui->font->cell_w;
    if (*cols > l->content.cols) *cols = l->content.cols;
    if (*cols < 1) *cols = 1;
}

/* The font and width the candidates are drawn with, for paging them. */
static void cand_view(const e200_app *app, const e200_font **font, int *cols)
{
    e200_grid g = sizing_grid(app);
    e200_layout l;
    *font = g.font;
    *cols = E200_GRID_MIN_COLS;
    if (!app_layout(app, &g, &l)) return;
    text_area t = text_area_of(app, &g, &l);
    int col;
    cand_span(&g, &l, &t, &col, cols);
}

/* Copy a UTF-8 string into a smaller buffer, cutting at a character
 * boundary if it does not fit. */
static void copy_fitting(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0u) == 0x80u) n--;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

/* The path as shown to the user: relative to the vault when inside it. */
static const char *shown_path(const e200_app *app, const char *path)
{
    const char *rel = e200_path_inside(app->root, path);
    return (rel && *rel) ? rel : path;
}

static void check(e200_app *app, bool ok)
{
    if (!ok) set_msg(app, "Out of memory");
}

/* ---- History ------------------------------------------------------------ */

static void nav_clear(e200_nav_stack *s)
{
    for (int i = 0; i < s->count; i++) free(s->items[i].path);
    s->count = 0;
}

static void nav_push(e200_nav_stack *s, const char *path, size_t cursor)
{
    size_t n = strlen(path) + 1;
    char *copy = malloc(n);
    if (!copy) return; /* history is a convenience: drop the entry */
    memcpy(copy, path, n);
    if (s->count == E200_APP_HISTORY) {
        free(s->items[0].path);
        memmove(s->items, s->items + 1, (E200_APP_HISTORY - 1) * sizeof s->items[0]);
        s->count--;
    }
    s->items[s->count].path = copy;
    s->items[s->count].cursor = cursor;
    s->count++;
}

/* ---- Documents ---------------------------------------------------------- */

static bool save(e200_app *app)
{
    if (e200_editor_save(&app->ed, app->path) == E200_BUF_OK) {
        set_msg(app, "Saved");
        if (app->is_copy && app->remote) {
            app->remote->saved(app->remote->ctx, app->path);
            app->remote_seen = app->remote->state(app->remote->ctx, app->path);
        }
        /* A good moment to keep the conversions chosen so far as well. */
        if (app->ime.kkc) e200_kkc_save_learned(app->ime.kkc);
        return true;
    }
    set_msg(app, "Save failed");
    return false;
}

static void set_document_path(e200_app *app, const char *path)
{
    if (path != app->path) {
        size_t n = strlen(path);
        memmove(app->path, path, n + 1);
    }
    /* A copy of a note on a server is shown as the server's: host:/path. */
    char host[64], rpath[E200_PATH_MAX], shown[E200_PATH_MAX + 80];
    app->is_copy = e200_rnote_parse(app->root, app->path, host, sizeof host, rpath, sizeof rpath);
    if (app->is_copy) {
        snprintf(shown, sizeof shown, "%s:%s", host, rpath);
        copy_fitting(app->name, sizeof app->name, shown);
    } else {
        copy_fitting(app->name, sizeof app->name, shown_path(app, app->path));
    }
    app->remote_seen = app->is_copy && app->remote
                           ? app->remote->state(app->remote->ctx, app->path)
                           : E200_RNOTE_NOT;
    app->ed.markdown = e200_path_is_note(app->path);
}

/* Put the cursor at `cursor`, or the nearest character boundary before it,
 * of whatever the note holds now. */
static void place_cursor(e200_app *app, size_t cursor)
{
    size_t len = e200_buf_len(&app->ed.buf);
    if (cursor > len) cursor = len;
    size_t p = e200_buf_line_start(&app->ed.buf, cursor);
    while (p < cursor) p = e200_buf_next(&app->ed.buf, p);
    app->ed.cursor = p;
    app->ed.selecting = false;
}

/* Replace the note on screen with the one at `path`. The current note is
 * saved first if it has changes. The new note is loaded before the old one
 * is let go, so a failure leaves the screen as it was. */
static bool load_document(e200_app *app, const char *path, bool allow_new, size_t cursor)
{
    if (strlen(path) >= sizeof app->path) {
        set_msg(app, "Bad path");
        return false;
    }
    if (app->ed.modified && !save(app)) return false;

    e200_editor fresh;
    e200_editor_init(&fresh);
    e200_buf_status st = e200_editor_load(&fresh, path);
    if (st == E200_BUF_NOT_FOUND && !allow_new) st = E200_BUF_IO_ERROR;
    if (st != E200_BUF_OK && st != E200_BUF_NOT_FOUND) {
        e200_editor_free(&fresh);
        set_msg(app, st == E200_BUF_TOO_LARGE   ? "File too large"
                     : st == E200_BUF_NO_MEMORY ? "Out of memory"
                                                : "Cannot read");
        return false;
    }

    /* The clipboard travels with the user from note to note. */
    fresh.clip = app->ed.clip;
    fresh.clip_len = app->ed.clip_len;
    app->ed.clip = NULL;
    app->ed.clip_len = 0;
    e200_editor_free(&app->ed);
    app->ed = fresh;
    app->doc_serial++;
    set_document_path(app, path);
    place_cursor(app, cursor);

    app->msg[0] = '\0';
    if (st == E200_BUF_NOT_FOUND) set_msg(app, "New file");
    return true;
}

/* Move to another note, recording where we came from. */
static bool go_to(e200_app *app, const char *path, bool allow_new)
{
    char from[E200_PATH_MAX];
    strcpy(from, app->path);
    size_t cursor = app->ed.cursor;
    if (strcmp(from, path) == 0) return true; /* already here */
    if (!load_document(app, path, allow_new, 0)) return false;
    nav_push(&app->back, from, cursor);
    nav_clear(&app->forward);
    return true;
}

static void go_history(e200_app *app, e200_nav_stack *from, e200_nav_stack *to)
{
    if (from->count == 0) {
        set_msg(app, "No history");
        return;
    }
    e200_nav_entry entry = from->items[--from->count];
    char here[E200_PATH_MAX];
    strcpy(here, app->path);
    size_t cursor = app->ed.cursor;
    if (load_document(app, entry.path, false, entry.cursor)) nav_push(to, here, cursor);
    free(entry.path);
}

/* True if the folder that would hold `path` is not there yet. */
static bool needs_folder(const char *path)
{
    char dir[E200_PATH_MAX];
    e200_path_dir(path, dir, sizeof dir);
    return e200_path_stat(dir) != E200_PATH_DIR;
}

/* Create the note at `path` and move to it. Folders on the way that are
 * missing are created too; the caller has checked that `path` is inside
 * the vault. */
static bool create_note(e200_app *app, const char *path)
{
    char dir[E200_PATH_MAX];
    e200_path_dir(path, dir, sizeof dir);
    /* Save first: if that fails we stay here, and should leave no folders. */
    if (app->ed.modified && !save(app)) return false;
    if (!e200_path_make_dirs(dir)) {
        set_msg(app, "Folder failed");
        return false;
    }
    if (!go_to(app, path, true)) return false;
    /* Write it now, so the note exists for links, the browser and sync. */
    if (e200_editor_save(&app->ed, app->path) != E200_BUF_OK) {
        set_msg(app, "Save failed");
        return false;
    }
    set_msg(app, "Created");
    return true;
}

/* ---- Links -------------------------------------------------------------- */

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Decode %XX escapes in place. */
static void percent_decode(char *s)
{
    char *out = s;
    for (; *s; s++) {
        int hi, lo;
        if (*s == '%' && (hi = hex_value(s[1])) >= 0 && (lo = hex_value(s[2])) >= 0 &&
            (hi || lo)) {
            *out++ = (char)(hi * 16 + lo);
            s += 2;
        } else {
            *out++ = *s;
        }
    }
    *out = '\0';
}

/* The question for app->pending. It says so when a folder is made as well. */
static const char *create_question(const e200_app *app)
{
    return needs_folder(app->pending) ? "+Folder? Y/N" : "Create? Y/N";
}

/* Ask whether to create the note at app->pending. `resume` is the mode to
 * return to if the answer is no or the note cannot be made. */
static void ask_create(e200_app *app, e200_app_mode resume)
{
    if (!e200_path_normalize(app->pending) || !e200_path_inside(app->root, app->pending)) {
        set_msg(app, "Outside vault");
        return;
    }
    app->resume = resume;
    app->mode = E200_APP_CONFIRM_CREATE;
    set_msg(app, create_question(app));
}

static void jump_here(e200_app *app, const char *frag, size_t n);
static bool jump_to_fragment(e200_app *app, const char *frag, size_t n);
static void heads_close(e200_app *app);

static void follow_wiki(e200_app *app, const char *target, size_t len, const char *frag,
                        size_t frag_len)
{
    if (len == 0) {
        /* [[#heading]] points into this note. */
        if (frag_len > 0) jump_here(app, frag, frag_len);
        else set_msg(app, "No link here");
        return;
    }
    e200_vault_index index;
    if (!e200_vault_scan(app->root, &index)) {
        set_msg(app, "Cannot read");
        return;
    }
    long found = e200_vault_find(&index, target, len);
    char path[E200_PATH_MAX];
    bool fits = true;
    if (found >= 0) {
        fits = e200_path_join(path, sizeof path, app->root, index.paths[found]);
    } else {
        /* A missing note is offered at the vault root, as Obsidian does. */
        char name[E200_PATH_MAX];
        fits = len + 4 < sizeof name;
        if (fits) {
            memcpy(name, target, len);
            name[len] = '\0';
            if (!e200_path_is_note(name)) strcat(name, ".md");
            fits = e200_path_join(path, sizeof path, app->root, name);
        }
    }
    e200_vault_index_free(&index);
    if (!fits) {
        set_msg(app, "Bad link");
    } else if (found >= 0) {
        if (go_to(app, path, false) && frag_len > 0) jump_to_fragment(app, frag, frag_len);
    } else {
        strcpy(app->pending, path);
        ask_create(app, E200_APP_EDIT);
    }
}

static void follow_inline(e200_app *app, const char *target, size_t len)
{
    char dest[E200_PATH_MAX];
    if (len >= sizeof dest) {
        set_msg(app, "Bad link");
        return;
    }
    memcpy(dest, target, len);
    dest[len] = '\0';
    if (strstr(dest, "://") || strncmp(dest, "mailto:", 7) == 0) {
        set_msg(app, "Web link"); /* nothing on the device opens these */
        return;
    }
    char *hash = strchr(dest, '#');
    const char *frag = hash ? hash + 1 : "";
    if (hash) *hash = '\0';
    percent_decode(dest);
    if (dest[0] == '\0') {
        /* A link to a heading in this note. */
        if (frag[0]) jump_here(app, frag, strlen(frag));
        else set_msg(app, "No link here");
        return;
    }

    /* Relative links start from the folder of the current note. */
    char dir[E200_PATH_MAX], path[E200_PATH_MAX];
    e200_path_dir(app->path, dir, sizeof dir);
    const char *rel = dest[0] == '/' ? dest + 1 : dest;
    if (!e200_path_join(path, sizeof path, dest[0] == '/' ? app->root : dir, rel)) {
        set_msg(app, "Bad link");
        return;
    }
    if (!e200_path_normalize(path) || !e200_path_inside(app->root, path)) {
        set_msg(app, "Outside vault");
        return;
    }
    switch (e200_path_stat(path)) {
    case E200_PATH_FILE:
        if (go_to(app, path, false) && frag[0]) jump_to_fragment(app, frag, strlen(frag));
        break;
    case E200_PATH_MISSING:
        if (e200_path_is_note(path)) {
            strcpy(app->pending, path);
            ask_create(app, E200_APP_EDIT);
        } else {
            set_msg(app, "Not found");
        }
        break;
    default:
        set_msg(app, "Not a note");
        break;
    }
}

static void follow_link(e200_app *app)
{
    const e200_buf *b = &app->ed.buf;
    size_t ls = e200_buf_line_start(b, app->ed.cursor);
    size_t len = e200_buf_line_end(b, app->ed.cursor) - ls;
    size_t pos = app->ed.cursor - ls;
    char *line = (len > 0 && len <= LINK_LINE_MAX) ? malloc(len) : NULL;
    if (!line) {
        set_msg(app, "No link here");
        return;
    }
    e200_buf_copy(b, ls, len, line);

    e200_md_link link;
    bool found = e200_md_link_at(line, len, pos, &link);
    /* A cursor resting just after a link still means that link. */
    if (!found && pos > 0) found = e200_md_link_at(line, len, pos - 1, &link);
    if (!found)
        set_msg(app, "No link here");
    else if (link.kind == E200_MD_LINK_WIKI)
        follow_wiki(app, line + link.target, link.target_len, line + link.frag, link.frag_len);
    else
        follow_inline(app, line + link.target, link.target_len);
    free(line);
}

/* ---- Text input for the browser and the switcher ------------------------ */

static void input_clear(e200_app *app)
{
    app->input_len = 0;
    app->input[0] = '\0';
}

static bool input_key(e200_app *app, const e200_key_event *ev)
{
    if (ev->key == E200_KEY_BACKSPACE) {
        while (app->input_len > 0) {
            unsigned char c = (unsigned char)app->input[--app->input_len];
            if ((c & 0xC0u) != 0x80u) break;
        }
        app->input[app->input_len] = '\0';
        return true;
    }
    if (ev->key == E200_KEY_CHAR && !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) &&
        ev->ch >= 0x20) {
        char enc[4];
        int n = e200_utf8_encode(ev->ch, enc);
        if (n > 0 && app->input_len + (size_t)n < sizeof app->input) {
            memcpy(app->input + app->input_len, enc, (size_t)n);
            app->input_len += (size_t)n;
            app->input[app->input_len] = '\0';
        }
        return true;
    }
    return false;
}

/* Move the selection in a list of `count` items. Returns true if the key
 * was a list movement. */
static bool list_key(e200_app *app, const e200_key_event *ev, size_t count, int page)
{
    size_t last = count ? count - 1 : 0;
    size_t step = page > 0 ? (size_t)page : 1;
    switch (ev->key) {
    case E200_KEY_UP:
        if (app->sel > 0) app->sel--;
        return true;
    case E200_KEY_DOWN:
        if (app->sel < last) app->sel++;
        return true;
    case E200_KEY_PAGE_UP:
        app->sel = app->sel > step ? app->sel - step : 0;
        return true;
    case E200_KEY_PAGE_DOWN:
        app->sel = app->sel + step < last ? app->sel + step : last;
        return true;
    case E200_KEY_HOME:
        app->sel = 0;
        return true;
    case E200_KEY_END:
        app->sel = last;
        return true;
    default:
        return false;
    }
}

/* ---- File browser ------------------------------------------------------- */

/* Show folder `dir`, selecting the entry called `select` if it is there. */
static bool browser_show(e200_app *app, const char *dir, const char *select)
{
    e200_dir_list list;
    if (!e200_dir_read(dir, &list)) {
        set_msg(app, "Cannot read");
        return false;
    }
    e200_dir_free(&app->list);
    app->list = list;
    if (dir != app->dir) strcpy(app->dir, dir);
    app->sel = 0;
    app->scroll = 0;
    for (size_t i = 0; select && i < list.count; i++)
        if (strcmp(list.items[i].name, select) == 0) app->sel = i;
    return true;
}

static void browser_open(e200_app *app)
{
    char dir[E200_PATH_MAX];
    e200_path_dir(app->path, dir, sizeof dir);
    /* Start beside the current note, or at the vault root if it is elsewhere. */
    bool inside = strcmp(dir, app->root) == 0 || e200_path_inside(app->root, dir) != NULL;
    if (browser_show(app, inside ? dir : app->root, base_name(app->path)))
        app->mode = E200_APP_BROWSER;
}

static void browser_parent(e200_app *app)
{
    if (strcmp(app->dir, app->root) == 0) return; /* never leave the vault */
    char parent[E200_PATH_MAX], child[E200_PATH_MAX];
    strcpy(child, base_name(app->dir));
    e200_path_dir(app->dir, parent, sizeof parent);
    browser_show(app, parent, child);
}

static void browser_enter(e200_app *app)
{
    if (app->sel >= app->list.count) return;
    const e200_dir_entry *entry = &app->list.items[app->sel];
    char path[E200_PATH_MAX];
    if (!e200_path_join(path, sizeof path, app->dir, entry->name)) {
        set_msg(app, "Bad path");
        return;
    }
    if (entry->is_dir)
        browser_show(app, path, NULL);
    else if (go_to(app, path, false))
        app->mode = E200_APP_EDIT;
}

/* True if every '/'-separated part of `name` is a usable file or folder
 * name: not empty and not starting with '.' (which also rules out ".."). */
static bool name_parts_ok(const char *name)
{
    bool start = true; /* at the first character of a part */
    for (const char *p = name; *p; p++) {
        if (start && (*p == '/' || *p == '.')) return false;
        start = *p == '/';
    }
    return !start; /* neither empty nor ending in '/' */
}

/* Create or open the note named in the input field. The name may include
 * folders ("trip/Day 1"), counted from the folder being shown; missing
 * ones are created after a confirmation. */
static void browser_new(e200_app *app)
{
    char name[E200_APP_INPUT_MAX + 4], path[E200_PATH_MAX];
    strcpy(name, app->input);
    if (!name_parts_ok(name)) {
        set_msg(app, "Bad name");
        return;
    }
    if (!strchr(base_name(name), '.')) strcat(name, ".md");
    if (!e200_path_join(path, sizeof path, app->dir, name)) {
        set_msg(app, "Bad name");
        return;
    }
    bool ok;
    switch (e200_path_stat(path)) {
    case E200_PATH_MISSING:
        if (needs_folder(path)) {
            strcpy(app->pending, path);
            ask_create(app, E200_APP_NEW_NAME);
            return;
        }
        ok = create_note(app, path);
        break;
    case E200_PATH_FILE: ok = go_to(app, path, false); break;
    default:
        set_msg(app, "Bad name");
        return;
    }
    if (ok) app->mode = E200_APP_EDIT;
}

static void handle_browser(e200_app *app, const e200_key_event *ev, int page)
{
    if (list_key(app, ev, app->list.count, page)) return;
    switch (ev->key) {
    case E200_KEY_ENTER:
    case E200_KEY_F10:
    case E200_KEY_RIGHT:
        browser_enter(app);
        break;
    case E200_KEY_BACKSPACE:
    case E200_KEY_LEFT:
    case E200_KEY_F7:
        browser_parent(app);
        break;
    case E200_KEY_F2:
        input_clear(app);
        app->mode = E200_APP_NEW_NAME;
        break;
    case E200_KEY_ESC:
    case E200_KEY_F9:
        app->mode = E200_APP_EDIT;
        break;
    case E200_KEY_CHAR:
        if (!(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) && (ev->ch == 'n' || ev->ch == 'N')) {
            input_clear(app);
            app->mode = E200_APP_NEW_NAME;
        }
        break;
    default:
        break;
    }
}

static void handle_new_name(e200_app *app, const e200_key_event *ev)
{
    if (input_key(app, ev)) return;
    if (ev->key == E200_KEY_ENTER || ev->key == E200_KEY_F10)
        browser_new(app);
    else if (ev->key == E200_KEY_ESC || ev->key == E200_KEY_F9)
        app->mode = E200_APP_BROWSER;
}

/* ---- Quick switcher ----------------------------------------------------- */

static void insert_note(e200_app *app, const char *path);

static void switcher_close(e200_app *app)
{
    e200_vault_index_free(&app->index);
    free(app->matches);
    app->matches = NULL;
    app->match_count = 0;
    app->mode = E200_APP_EDIT;
    app->insert_file = false;
}

static void switcher_filter(e200_app *app)
{
    app->match_count = 0;
    for (size_t i = 0; i < app->index.count; i++)
        if (e200_vault_match(app->index.paths[i], app->input)) app->matches[app->match_count++] = i;
    app->sel = 0;
    app->scroll = 0;
}

static void switcher_open(e200_app *app)
{
    e200_vault_index index;
    if (!e200_vault_scan(app->root, &index)) {
        set_msg(app, "Cannot read");
        return;
    }
    size_t *matches = malloc((index.count ? index.count : 1) * sizeof *matches);
    if (!matches) {
        e200_vault_index_free(&index);
        set_msg(app, "Out of memory");
        return;
    }
    e200_vault_index_free(&app->index);
    free(app->matches);
    app->index = index;
    app->matches = matches;
    input_clear(app);
    switcher_filter(app);
    app->mode = E200_APP_SWITCHER;
    if (index.truncated) set_msg(app, "Too many files");
}

static void handle_switcher(e200_app *app, const e200_key_event *ev, int page)
{
    if (list_key(app, ev, app->match_count, page)) return;
    if (input_key(app, ev)) {
        switcher_filter(app);
        return;
    }
    if (ev->key == E200_KEY_ESC || ev->key == E200_KEY_F9) {
        switcher_close(app);
    } else if ((ev->key == E200_KEY_ENTER || ev->key == E200_KEY_F10) &&
               app->sel < app->match_count) {
        char path[E200_PATH_MAX];
        if (!e200_path_join(path, sizeof path, app->root,
                            app->index.paths[app->matches[app->sel]])) {
            set_msg(app, "Bad path");
            return;
        }
        if (app->insert_file) {
            switcher_close(app);
            insert_note(app, path);
        } else if (go_to(app, path, false)) {
            switcher_close(app);
        }
    }
}

/* ---- Help --------------------------------------------------------------- */

static void handle_help(e200_app *app, const e200_key_event *ev)
{
    if (!e200_help_key(&app->help, ev)) app->mode = E200_APP_EDIT;
}

/* ---- Completion --------------------------------------------------------- */

#define AI_RETRY_MS 30000u

static void ghost_clear(e200_app *app)
{
    app->ghost_len = 0;
    app->ghost_skip = 0;
    app->ghost[0] = '\0';
}

/* Drop the suggestion and any request for one. */
static void ai_reset(e200_app *app)
{
    if (app->ai && app->ai_busy) e200_complete_cancel(app->ai);
    app->ai_busy = false;
    app->ai_armed = false;
    ghost_clear(app);
}

/* The first n bytes of the suggestion are now in the text. */
static void ghost_consume(e200_app *app, size_t n)
{
    memmove(app->ghost, app->ghost + n, app->ghost_len - n + 1);
    app->ghost_len -= n;
    app->ghost_skip += n;
    if (app->ghost_len == 0 && !app->ai_busy) {
        /* All of it was taken: offer what follows after the next pause. */
        ghost_clear(app);
        app->ai_armed = true;
    }
}

/* Accept the first n bytes of the suggestion as one undo step. */
static void ghost_take(e200_app *app, size_t n)
{
    e200_editor *ed = &app->ed;
    ed->typing_run = false;
    bool ok = e200_editor_insert(ed, app->ghost, n);
    ed->typing_run = false;
    if (ok) {
        ghost_consume(app, n);
    } else {
        ai_reset(app);
        set_msg(app, "Out of memory");
    }
}

/* Script of a character, for cutting Japanese text into word-like pieces. */
static int char_kind(uint32_t cp)
{
    if (cp == 0x3005 || (cp >= 0x3400 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF))
        return 3; /* kanji */
    if (cp >= 0x3040 && cp <= 0x309F) return 1; /* hiragana */
    if (cp >= 0x30A0 && cp <= 0x30FF) return 2; /* katakana */
    if ((cp >= 0x3000 && cp <= 0x303F) || (cp >= 0xFF00 && cp <= 0xFFEF)) return 4; /* signs */
    return 0;
}

/* Length of the next word of the suggestion, with the spaces before it.
 * Text without spaces is cut where the script changes: kanji or katakana
 * with the hiragana that follow, and a closing sign, make one piece. */
static size_t ghost_word(const e200_app *app)
{
    const char *p = app->ghost, *end = p + app->ghost_len;
    while (p < end && *p == ' ') p++;
    int kind = -1;
    while (p < end) {
        const char *at = p;
        uint32_t cp = e200_utf8_next(&p, end);
        int k = char_kind(cp);
        bool joins = kind < 0 || k == kind || k == 4 || (k == 1 && (kind == 2 || kind == 3));
        if (cp == ' ' || !joins) {
            p = at;
            break;
        }
        if (k == 4 && kind >= 0) break; /* a sign ends the piece it follows */
        kind = k;
    }
    return (size_t)(p - app->ghost);
}

/* Keys that act on a suggestion while one is shown. Returns true if the
 * key was used up. */
static bool ghost_key(e200_app *app, const e200_key_event *ev)
{
    if (app->ghost_len == 0) return false;
    bool plain = (ev->mods & (E200_MOD_CTRL | E200_MOD_ALT)) == 0;
    app->msg[0] = '\0';
    if (ev->key == E200_KEY_TAB && plain) {
        ghost_take(app, app->ghost_len);
        return true;
    }
    if (ev->key == E200_KEY_RIGHT && ev->mods == E200_MOD_CTRL) {
        ghost_take(app, ghost_word(app));
        return true;
    }
    if (ev->key == E200_KEY_ESC) {
        ai_reset(app);
        return true;
    }
    if (ev->key == E200_KEY_CHAR && plain && ev->ch >= 0x20) {
        /* Typing what the suggestion says keeps the rest of it. */
        char enc[4];
        int n = e200_utf8_encode(ev->ch, enc);
        if (n > 0 && (size_t)n <= app->ghost_len && memcmp(app->ghost, enc, (size_t)n) == 0 &&
            e200_editor_insert(&app->ed, enc, (size_t)n)) {
            ghost_consume(app, (size_t)n);
            return true;
        }
    }
    return false;
}

/* Ask for a suggestion at the cursor, if this is a place for one. */
static void linked_update(e200_app *app, const char *text, size_t n);

static void ai_request(e200_app *app)
{
    const e200_editor *ed = &app->ed;
    const e200_buf *b = &ed->buf;
    size_t cur = ed->cursor;
    if (app->mode != E200_APP_EDIT || e200_editor_selection(ed, NULL, NULL)) return;
    if (e200_ime_active(&app->ime)) return; /* not while kana waits to be converted */
    /* Only at the end of a line: the model is not shown what follows. */
    if (cur != e200_buf_line_end(b, cur)) return;

    size_t from = cur > E200_COMPLETE_CONTEXT_MAX ? cur - E200_COMPLETE_CONTEXT_MAX : 0;
    while (from < cur && ((unsigned char)e200_buf_at(b, from) & 0xC0u) == 0x80u) from++;
    size_t n = cur - from;
    char *text = n ? malloc(n) : NULL;
    if (!text) return;
    e200_buf_copy(b, from, n, text);

    bool any = false; /* there must be something to continue */
    for (size_t i = 0; i < n && !any; i++)
        any = text[i] != ' ' && text[i] != '\t' && text[i] != '\n';
    const e200_settings *st = e200_complete_settings(app->ai);
    bool links = st && st->complete_links;
    if (any && links) linked_update(app, text, n);
    if (any && e200_complete_start_linked(app->ai, links ? app->linked : NULL,
                                          links ? app->linked_len : 0, text, n)) {
        size_t keep = n < sizeof app->ai_tail ? n : sizeof app->ai_tail;
        memcpy(app->ai_tail, text + n - keep, keep);
        app->ai_tail_len = keep;
        app->ai_busy = true;
        ghost_clear(app);
    }
    free(text);
}

/* A request failed: say why, and ask nothing for a while. */
static void ai_failed(e200_app *app, uint64_t now_ms, e200_complete_error err, int status)
{
    app->ai_retry_at = now_ms + AI_RETRY_MS;
    char text[E200_APP_MSG_MAX];
    if (err == E200_COMPLETE_ERR_CONNECT)
        set_msg(app, "AI offline");
    else if (err == E200_COMPLETE_ERR_TIMEOUT)
        set_msg(app, "AI timeout");
    else if (err == E200_COMPLETE_ERR_PROTOCOL)
        set_msg(app, "AI bad reply");
    else if (status == 401 || status == 403)
        set_msg(app, "AI key refused");
    else if (status == 402)
        set_msg(app, "AI no credit");
    else if (status == 429)
        set_msg(app, "AI busy");
    else {
        snprintf(text, sizeof text, "AI error %d", status % 1000);
        set_msg(app, text);
    }
}

/* Pick up what has arrived of the answer. Returns true if the screen
 * changed. */
static bool ai_collect(e200_app *app, uint64_t now_ms)
{
    char raw[E200_COMPLETE_TEXT_MAX], clean[E200_APP_GHOST_MAX];
    size_t raw_len = 0;
    e200_complete_error err = E200_COMPLETE_OK;
    int status = 0;
    e200_complete_state state =
        e200_complete_poll(app->ai, raw, sizeof raw, &raw_len, &err, &status);

    if (state == E200_COMPLETE_IDLE) {
        app->ai_busy = false;
        return false;
    }
    if (state == E200_COMPLETE_FAILED) {
        app->ai_busy = false;
        ghost_clear(app);
        ai_failed(app, now_ms, err, status);
        return true;
    }

    bool done = state == E200_COMPLETE_DONE;
    size_t n = e200_complete_clean(raw, raw_len, app->ai_tail, app->ai_tail_len, done, clean,
                                   sizeof clean);
    size_t skip = app->ghost_skip < n ? app->ghost_skip : n;
    size_t len = n - skip;
    bool changed = len != app->ghost_len || memcmp(app->ghost, clean + skip, len) != 0;
    memcpy(app->ghost, clean + skip, len);
    app->ghost[len] = '\0';
    app->ghost_len = len;
    if (done) {
        app->ai_busy = false;
        if (len == 0) {
            /* Nothing left to show. If that is because all of it was taken
             * while it arrived, go on from there. */
            app->ai_armed = app->ghost_skip > 0;
            ghost_clear(app);
        }
    }
    return changed;
}

static void conv_cancel(e200_app *app);

void e200_app_set_completion(e200_app *app, e200_complete *client, int delay_ms)
{
    ai_reset(app);
    conv_cancel(app);
    app->ai = client;
    app->ai_on = client != NULL;
    app->ai_delay_ms = delay_ms > 0 ? delay_ms : 0;
    app->ai_retry_at = 0;
}

/* ---- Conversion by the language model ---------------------------------- */

/* True while the request in flight, or the one last made, is for the kana
 * being composed or converted in the note. */
static bool conv_current(const e200_app *app)
{
    const e200_ime *ime = &app->ime;
    return app->ai_on && app->mode == E200_APP_EDIT && e200_ime_active(ime) &&
           app->conv_kana_len == ime->kana_len &&
           memcmp(app->conv_kana, ime->kana, ime->kana_len) == 0;
}

/* True if a conversion in the note is waiting to be asked about. */
static bool conv_due(const e200_app *app)
{
    return app->ai && app->ai_on && !app->conv_busy && app->mode == E200_APP_EDIT &&
           app->ime.state == E200_IME_CONVERTING && !e200_ime_offered(&app->ime) &&
           !conv_current(app);
}

static void conv_cancel(e200_app *app)
{
    if (app->ai && app->conv_busy) e200_complete_cancel(app->ai);
    app->conv_busy = false;
    app->conv_kana_len = 0;
}

/* Ask for the kana being converted, with the note before the cursor. */
static void conv_request(e200_app *app)
{
    const e200_ime *ime = &app->ime;
    const e200_buf *b = &app->ed.buf;
    size_t cur = app->ed.cursor;
    size_t from = cur > E200_LLMCONV_CONTEXT_MAX ? cur - E200_LLMCONV_CONTEXT_MAX : 0;
    while (from < cur && ((unsigned char)e200_buf_at(b, from) & 0xC0u) == 0x80u) from++;
    size_t n = cur - from;
    char *context = malloc(n + 1);
    if (!context) return;
    e200_buf_copy(b, from, n, context);
    char *body = e200_llmconv_request(e200_complete_settings(app->ai), context, n, ime->kana,
                                      ime->kana_len);
    free(context);
    /* Asked once for this kana, whether or not the request could be made. */
    memcpy(app->conv_kana, ime->kana, ime->kana_len);
    app->conv_kana_len = ime->kana_len;
    if (!body) return;
    ai_reset(app); /* the client carries one request at a time */
    e200_complete_send(app->ai, body);
    app->conv_busy = true;
}

/* Follow the request in flight. Returns true if the screen changed. */
static bool conv_collect(e200_app *app, uint64_t now_ms)
{
    if (!conv_current(app)) {
        /* The kana changed or was settled: the answer is of no use now. */
        e200_complete_cancel(app->ai);
        app->conv_busy = false;
        app->conv_kana_len = 0;
        return false;
    }
    static char raw[E200_COMPLETE_TEXT_MAX];
    size_t raw_len = 0;
    e200_complete_error err = E200_COMPLETE_OK;
    int status = 0;
    e200_complete_state state =
        e200_complete_poll(app->ai, raw, sizeof raw, &raw_len, &err, &status);
    if (state == E200_COMPLETE_BUSY) return false;
    app->conv_busy = false;
    if (state == E200_COMPLETE_FAILED) {
        ai_failed(app, now_ms, err, status);
        return true;
    }
    if (state != E200_COMPLETE_DONE) return false;
    static e200_kkc_sentence sentence;
    if (!e200_llmconv_parse(raw, raw_len, app->conv_kana, app->conv_kana_len, &sentence))
        return false;
    e200_ime_offer(&app->ime, app->conv_kana, app->conv_kana_len, &sentence);
    return e200_ime_offer_text(&app->ime) != NULL;
}

/* A search of the vault going on in the list shown. */
static bool searching(const e200_app *app)
{
    return app->mode == E200_APP_RESULTS && !app->showing_heads && !app->found.done;
}

bool e200_app_wants_tick(const e200_app *app)
{
    if (searching(app) || chat_busy(app)) return true;
    return app->ai &&
           (app->ai_busy || app->ai_armed || app->ai_touched || app->conv_busy || conv_due(app));
}

static bool session_tick(e200_app *app, uint64_t now_ms);
static bool marked_or_paragraph(e200_app *app, size_t *from, size_t *to);

/* The copy's state moved (Filer sent it): say so. */
static bool remote_tick(e200_app *app)
{
    if (!app->is_copy || !app->remote) return false;
    int st = app->remote->state(app->remote->ctx, app->path);
    if (st == app->remote_seen) return false;
    if (st == E200_RNOTE_SENT && app->remote_seen == E200_RNOTE_UNSENT) set_msg(app, "Sent");
    if (st == E200_RNOTE_CONFLICT) set_msg(app, "Conflict copy");
    app->remote_seen = st;
    return true;
}

void e200_app_set_remote(e200_app *app, const e200_app_remote *remote)
{
    app->remote = remote;
    set_document_path(app, app->path);
}

bool e200_app_editing(const e200_app *app, const char *path)
{
    return app->ed.modified && strcmp(app->path, path) == 0;
}

/* ---- Dictation ---------------------------------------------------------- */

void e200_app_set_dictation(e200_app *app, const e200_app_dictation *d)
{
    app->dictation = d;
}

/* Ctrl+D: start, or stop and wait for the text. */
static void dictate(e200_app *app)
{
    const e200_app_dictation *d = app->dictation;
    if (!d) {
        set_msg(app, "No dictation");
        return;
    }
    int st = d->poll(d->ctx, NULL, NULL, 0);
    if (st == E200_APP_DICT_RECORDING) {
        d->stop(d->ctx);
        set_msg(app, "Transcribing");
        return;
    }
    if (st == E200_APP_DICT_WAITING) {
        set_msg(app, "Transcribing");
        return;
    }
    char where[E200_PATH_MAX + 16];
    const char *rel = e200_path_inside(app->root, app->path);
    if (!rel) rel = app->path;
    while (*rel == '/') rel++;
    snprintf(where, sizeof where, "%s:%zu", rel,
             (size_t)1 + e200_buf_count(&app->ed.buf, 0, app->ed.cursor, '\n'));
    if (d->start(d->ctx, where)) {
        snprintf(app->dict_note, sizeof app->dict_note, "%s", app->path);
        set_msg(app, "Dictating");
    }
}

/* The text at the cursor, as one undo step; in another note than the one
 * it was dictated in, to the clipboard instead. */
static void dictation_insert(e200_app *app, char *text)
{
    e200_editor *ed = &app->ed;
    size_t n = strlen(text);
    if (n == 0) {
        free(text);
        set_msg(app, "Nothing heard");
        return;
    }
    if (strcmp(app->dict_note, app->path) != 0) {
        free(ed->clip);
        ed->clip = text;
        ed->clip_len = n;
        set_msg(app, "Dictation: clip");
        return;
    }
    size_t at = ed->cursor;
    unsigned step = e200_editor_begin_step(ed);
    bool ok = e200_editor_insert_at(ed, step, at, text, n);
    check(app, ok);
    if (ok) {
        ed->cursor = at + n;
        set_msg(app, "Dictated");
    }
    free(text);
}

static bool dictation_tick(e200_app *app)
{
    const e200_app_dictation *d = app->dictation;
    if (!d) return false;
    if (app->dict_pending && !e200_ime_active(&app->ime)) {
        char *t = app->dict_pending;
        app->dict_pending = NULL;
        dictation_insert(app, t);
        return true;
    }
    char *text = NULL, why[48];
    int st = d->poll(d->ctx, &text, why, sizeof why);
    bool changed = st != app->dict_seen;
    app->dict_seen = st;
    if (st == E200_APP_DICT_DONE && text) {
        if (e200_ime_active(&app->ime)) app->dict_pending = text;
        else dictation_insert(app, text);
        app->dict_seen = E200_APP_DICT_IDLE;
        return true;
    }
    if (st == E200_APP_DICT_FAILED) {
        set_msg(app, "Not dictated");
        app->dict_seen = E200_APP_DICT_IDLE;
        return true;
    }
    return changed;
}

/* ---- Reading aloud ------------------------------------------------------ */

void e200_app_set_reader(e200_app *app, e200_reader *r)
{
    app->reader = r;
}

#define READING_MSG "Reading..."

/* Ctrl+R, and F6 while text is marked: read the marked text, or the
 * paragraph at the cursor; while something is read, stop. */
static void read_aloud(e200_app *app)
{
    if (!app->reader) {
        set_msg(app, "No speaker");
        return;
    }
    if (e200_reader_busy(app->reader)) {
        e200_reader_stop(app->reader);
        app->reader_seen = E200_READER_IDLE;
        set_msg(app, "Stopped");
        return;
    }
    size_t from, to;
    if (!marked_or_paragraph(app, &from, &to)) return;
    char *text = malloc(to - from);
    if (!text) {
        set_msg(app, "Out of memory");
        return;
    }
    e200_buf_copy(&app->ed.buf, from, to - from, text);
    char why[E200_APP_MSG_MAX];
    bool ok = e200_reader_start(app->reader, text, to - from, why, sizeof why);
    free(text);
    set_msg(app, ok ? READING_MSG : why);
    app->reader_seen = ok ? E200_READER_LOADING : E200_READER_IDLE;
}

static bool reader_tick(e200_app *app)
{
    if (!app->reader) return false;
    char why[E200_APP_MSG_MAX];
    int st = (int)e200_reader_poll(app->reader, why, sizeof why);
    if (st == app->reader_seen) return false;
    app->reader_seen = st;
    if (st == E200_READER_FAILED) set_msg(app, why);
    else if ((st == E200_READER_DONE || st == E200_READER_IDLE) &&
             strcmp(app->msg, READING_MSG) == 0)
        app->msg[0] = '\0'; /* over; any later message stays */
    if (st == E200_READER_DONE || st == E200_READER_FAILED) app->reader_seen = E200_READER_IDLE;
    return true;
}

bool e200_app_tick(e200_app *app, uint64_t now_ms, bool online)
{
    bool redraw = session_tick(app, now_ms);
    if (reader_tick(app)) redraw = true;
    if (dictation_tick(app)) redraw = true;
    if (remote_tick(app)) redraw = true;
    if (searching(app) && e200_ns_step(&app->found, SEARCH_BUDGET)) redraw = true;
    if (chat_tick(app, now_ms, online)) redraw = true;
    if (app->ai_touched) {
        app->ai_touched = false;
        app->ai_idle_from = now_ms;
    }
    if (!app->ai) return redraw;
    if (app->conv_busy) return conv_collect(app, now_ms) || redraw;
    if (conv_due(app)) {
        /* Asked about when the conversion starts or not at all, so that a
         * conversion made offline does not keep the loop awake. */
        if (online && now_ms >= app->ai_retry_at && !chat_busy(app)) {
            conv_request(app);
        } else {
            memcpy(app->conv_kana, app->ime.kana, app->ime.kana_len);
            app->conv_kana_len = app->ime.kana_len;
        }
        return redraw;
    }
    if (app->ai_busy) return ai_collect(app, now_ms) || redraw;
    if (app->ai_armed && now_ms - app->ai_idle_from >= (uint64_t)app->ai_delay_ms) {
        app->ai_armed = false;
        /* No completion while an answer streams. */
        if (app->ai_on && online && now_ms >= app->ai_retry_at && !chat_busy(app))
            ai_request(app);
    }
    return redraw;
}

/* ---- Session ------------------------------------------------------------ */

static e200_session_mark session_mark(const e200_app *app)
{
    e200_session_mark m = {app->doc_serial, app->ed.edits, app->ed.undo.count, app->ed.modified,
                           app->ime.on, app->font_px};
    return m;
}

static bool mark_same(e200_session_mark a, e200_session_mark b)
{
    return a.doc == b.doc && a.edits == b.edits && a.undo == b.undo && a.modified == b.modified &&
           a.japanese == b.japanese && a.font_px == b.font_px;
}

/* Write the session file, with the text when `with_text`. A note outside
 * the vault is not recorded, and the file is left as it is. */
static bool session_write(e200_app *app, bool with_text)
{
    if (!app->session_file) return true;
    e200_session_mark now = session_mark(app);
    const char *rel = e200_path_inside(app->root, app->path);
    if (rel && !e200_session_write(app->session_file, rel, app->ed.cursor, app->ime.on,
                                   app->font_px, with_text ? &app->ed.buf : NULL))
        return false;
    app->session_kept = now;
    app->session_failed = false;
    return true;
}

static bool session_tick(e200_app *app, uint64_t now_ms)
{
    if (!app->session_file) return false;
    e200_session_mark cur = session_mark(app);
    if (!mark_same(cur, app->session_seen)) {
        if (mark_same(app->session_seen, app->session_kept)) app->session_dirty_since = now_ms;
        app->session_seen = cur;
        app->session_changed_at = now_ms;
    }
    if (mark_same(cur, app->session_kept) || now_ms < app->session_retry_at) return false;
    if (now_ms - app->session_changed_at < E200_APP_SESSION_PAUSE_MS &&
        now_ms - app->session_dirty_since < E200_APP_SESSION_MAX_WAIT_MS)
        return false;
    if (session_write(app, app->ed.modified)) return false;
    app->session_retry_at = now_ms + E200_APP_SESSION_RETRY_MS;
    if (app->session_failed) return false; /* said so already */
    app->session_failed = true;
    set_msg(app, "Backup failed");
    return true;
}

void e200_app_set_session(e200_app *app, const char *file)
{
    app->session_file = file;
    app->session_kept = app->session_seen = session_mark(app);
    app->session_failed = false;
    app->session_retry_at = 0;
}

/* The conversation's draft, beside the captures' on the card. */
static bool chat_draft_file(const e200_app *app, char *out, size_t cap)
{
    int n = snprintf(out, cap, "%s/.esp200/chat-draft.txt", app->root);
    return n > 0 && (size_t)n < cap;
}

static bool chat_draft_save(e200_app *app)
{
    char file[E200_PATH_MAX + 32], dir[E200_PATH_MAX + 16];
    if (!app->chat || !chat_draft_file(app, file, sizeof file)) return true;
    snprintf(dir, sizeof dir, "%s/.esp200", app->root);
    mkdir(dir, 0777);
    return e200_chatpane_save_draft(app->chat, file, app->chat_shown, app->chat_focus);
}

static bool chat_draft_resume(e200_app *app)
{
    char file[E200_PATH_MAX + 32];
    if (!chat_draft_file(app, file, sizeof file)) return false;
    e200_chatpane *p = app->chat;
    bool shown, focus;
    if (!p) {
        /* Made only when there is a draft for it. */
        FILE *f = fopen(file, "rb");
        if (!f) return false;
        fclose(f);
        p = chat_pane(app);
        if (!p) return false;
    }
    if (!e200_chatpane_load_draft(p, file, &shown, &focus)) return false;
    app->chat_saves = p->saves;
    app->chat_shown = shown;
    app->chat_focus = shown && focus;
    return true;
}

bool e200_app_checkpoint(e200_app *app)
{
    if (!chat_draft_save(app)) {
        set_msg(app, "Backup failed");
        return false;
    }
    /* Without a session file, unsaved text has nowhere to go. */
    bool ok = app->session_file ? session_write(app, app->ed.modified) : !app->ed.modified;
    if (!ok) set_msg(app, "Backup failed");
    return ok;
}

static bool session_resume(e200_app *app, bool keep_note);

bool e200_app_resume(e200_app *app, bool keep_note)
{
    bool chat = chat_draft_resume(app);
    return session_resume(app, keep_note) || chat;
}

static bool session_resume(e200_app *app, bool keep_note)
{
    e200_session s;
    e200_session_status st = e200_session_read(app->session_file, &s);
    if (st == E200_SESSION_BAD) {
        set_msg(app, "Recovery bad");
        return true;
    }
    if (st != E200_SESSION_OK) return false;

    /* The note must be inside the vault, as a link's would be. */
    char path[E200_PATH_MAX];
    if (!e200_path_join(path, sizeof path, app->root, s.note) || !e200_path_normalize(path) ||
        !e200_path_inside(app->root, path)) {
        e200_session_free(&s);
        set_msg(app, "Recovery bad");
        return true;
    }
    bool here = strcmp(path, app->path) == 0;

    /* The input mode comes back whichever note opens; it needs the
     * converter, which the caller sets before this. */
    bool mode_changed = false;
    /* Character Size too, when there is still a font of that size. */
    if (s.font_px && s.font_px != app->font_px && e200_font_by_px(s.font_px)) {
        app->font_px = s.font_px;
        mode_changed = true;
    }
    if (app->ime.kkc && app->ime.on != s.japanese) {
        e200_ime_reset(&app->ime);
        app->ime.on = s.japanese;
        mode_changed = true;
    }

    if (!s.text) {
        bool changed = mode_changed;
        if (!keep_note && !here && e200_path_stat(path) == E200_PATH_FILE)
            changed = load_document(app, path, false, s.cursor) || changed;
        else if (!keep_note && here) {
            place_cursor(app, s.cursor);
            changed = true;
        }
        e200_session_free(&s);
        app->session_kept = app->session_seen = session_mark(app);
        return changed;
    }

    /* Unsaved text: it wins over the note asked for, which is not lost. */
    if (!here && !load_document(app, path, true, 0)) {
        e200_session_free(&s); /* the message says why; the file stays */
        return true;
    }
    e200_editor *ed = &app->ed;
    size_t len = e200_buf_len(&ed->buf);
    bool same = len == s.len;
    if (same && len) {
        char *now = malloc(len);
        same = now && e200_buf_copy(&ed->buf, 0, len, now) == len && memcmp(now, s.text, len) == 0;
        free(now);
    }
    bool ok = true;
    if (!same) {
        /* One undo step back to the note as saved. */
        ed->typing_run = false;
        e200_editor_select_all(ed);
        ok = s.len ? e200_editor_insert(ed, s.text, s.len) : e200_editor_backspace(ed);
        ed->typing_run = false;
        ed->selecting = false;
    }
    place_cursor(app, s.cursor);
    e200_session_free(&s);
    if (!ok) {
        set_msg(app, "Out of memory");
        return true;
    }
    /* The file holds this state already, unless the text was the saved
     * note's: then it is written again without the text. */
    app->session_kept = app->session_seen = session_mark(app);
    if (same) app->session_kept.modified = true;
    else set_msg(app, "Recovered");
    return true;
}

/* ---- Japanese input ----------------------------------------------------- */

void e200_app_set_japanese(e200_app *app, e200_kkc *kkc)
{
    e200_ime_init(&app->ime, kkc);
    if (app->chat) e200_chatpane_set_japanese(app->chat, kkc);
}

/* Put the text the input method has settled where the typing goes: into
 * the note as one undo step, or into the name field. */
static void ime_deliver(e200_app *app)
{
    e200_ime *ime = &app->ime;
    if (ime->out_len == 0) return;
    if (app->mode == E200_APP_EDIT) {
        e200_editor *ed = &app->ed;
        ed->typing_run = false;
        check(app, e200_editor_insert(ed, ime->out, ime->out_len));
        ed->typing_run = false;
    } else if (app->mode == E200_APP_DIALOG) {
        e200_dialog_insert(&app->dlg, ime->out, ime->out_len);
    } else {
        size_t n = ime->out_len, room = sizeof app->input - 1 - app->input_len;
        if (n > room) {
            n = room;
            while (n > 0 && ((unsigned char)ime->out[n] & 0xC0u) == 0x80u) n--;
        }
        memcpy(app->input + app->input_len, ime->out, n);
        app->input_len += n;
        app->input[app->input_len] = '\0';
        if (app->mode == E200_APP_SWITCHER) switcher_filter(app);
    }
    ime->out_len = 0;
}

/* ---- Lifetime ----------------------------------------------------------- */

bool e200_app_open(e200_app *app, const e200_display_profile *profile, const char *root,
                   const char *path)
{
    memset(app, 0, sizeof *app);
    e200_editor_init(&app->ed);
    app->profile = *profile;
    app->font_px = e200_font_by_px(profile->default_font_px) ? profile->default_font_px : 16;
    app->mode = E200_APP_EDIT;
    e200_ns_init(&app->found);
    e200_ns_init(&app->heads);

    char start[E200_PATH_MAX];
    if (!root || !path || strlen(root) >= sizeof app->root || strlen(path) >= sizeof start) {
        set_msg(app, "Bad path");
        return false;
    }
    strcpy(app->root, root);
    strcpy(start, path);
    if (!e200_path_normalize(app->root) || !e200_path_normalize(start)) {
        set_msg(app, "Bad path");
        return false;
    }
    if (!load_document(app, start, true, 0)) {
        e200_editor_free(&app->ed);
        return false;
    }
    return true;
}

void e200_app_close(e200_app *app)
{
    free(app->dict_pending);
    app->dict_pending = NULL;
    e200_reader_stop(app->reader);
    app->reader = NULL;
    ai_reset(app);
    conv_cancel(app);
    app->ai = NULL;
    if (app->ime.kkc) {
        e200_ime_reset(&app->ime);
        e200_kkc_save_learned(app->ime.kkc);
        app->ime.kkc = NULL;
    }
    e200_editor_free(&app->ed);
    e200_rowcache_free(&app->rows);
    nav_clear(&app->back);
    nav_clear(&app->forward);
    e200_dir_free(&app->list);
    e200_vault_index_free(&app->index);
    free(app->matches);
    app->matches = NULL;
    app->match_count = 0;
    e200_ns_free(&app->found);
    e200_ns_free(&app->heads);
    app->found_kind = 0;
    free(app->linked);
    app->linked = NULL;
    app->linked_len = 0;
    if (app->chat) {
        chat_draft_save(app);
        e200_chatpane_free(app->chat);
        free(app->chat);
        app->chat = NULL;
    }
}

bool e200_app_open_file(e200_app *app, const char *path)
{
    if (app->mode == E200_APP_CONFIRM_QUIT || app->mode == E200_APP_CONFIRM_CREATE) return false;
    if (strcmp(path, app->path) == 0 && !app->ed.modified) {
        /* Filer may have put a newer copy there (a note from a server). */
        if (!load_document(app, path, false, app->ed.cursor)) return false;
    } else if (!go_to(app, path, false)) {
        return false;
    }
    if (app->mode == E200_APP_SWITCHER) switcher_close(app);
    if (app->showing_heads) heads_close(app);
    app->mode = E200_APP_EDIT;
    app->menu.open = false;
    return true;
}

/* The changes given up: the note read again as it is on storage, at the
 * same place. */
static void read_again(e200_app *app)
{
    app->ed.modified = false;
    size_t cursor = app->ed.cursor;
    char path[E200_PATH_MAX];
    strcpy(path, app->path);
    load_document(app, path, true, cursor);
}

void e200_app_reopen(e200_app *app)
{
    e200_reader_stop(app->reader);
    app->reader_seen = E200_READER_IDLE;
    ai_reset(app);
    conv_cancel(app);
    e200_ime_reset(&app->ime);
    if (app->mode == E200_APP_SWITCHER) switcher_close(app);
    if (app->showing_heads) heads_close(app);
    e200_ns_stop(&app->found);
    app->mode = E200_APP_EDIT;
    app->msg[0] = '\0';
    if (app->ed.modified) read_again(app); /* closed without saving */
}

/* ---- Keys --------------------------------------------------------------- */

/* Memo's exit box: save the changes first? */
enum { EXIT_YES = 1, EXIT_NO };
static const e200_dlg_control exit_controls[] = {
    {E200_DLG_TEXT, "Save changes?", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "&Yes", E200_KEY_F3, EXIT_YES},
    {E200_DLG_BUTTON, "&No", E200_KEY_F6, EXIT_NO},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
};
static const e200_dlg_spec exit_spec = {"Exit Notes", exit_controls, 4, EXIT_YES, false};

/* Returns false when the app should exit now. */
static bool request_quit(e200_app *app)
{
    if (!app->ed.modified) {
        session_write(app, false);
        return false;
    }
    app->mode = E200_APP_CONFIRM_QUIT;
    e200_dialog_open(&app->dlg, &exit_spec);
    return true;
}

static bool handle_confirm_quit(e200_app *app, const e200_key_event *ev)
{
    switch (e200_dialog_key(&app->dlg, ev)) {
    case EXIT_YES:
        if (save(app)) {
            session_write(app, false);
            return false;
        }
        app->mode = E200_APP_EDIT; /* stay, with "Save failed" showing */
        return true;
    case EXIT_NO:
        /* The changes are thrown away, so is their recovery copy; the text
         * is read again now, or the checkpoint before deep standby would
         * keep the closed editor's text as unsaved and bring it back at
         * the next start. */
        read_again(app);
        session_write(app, false);
        return false;
    case E200_DLG_CANCEL:
        app->mode = E200_APP_EDIT;
        app->msg[0] = '\0';
        return true;
    default:
        return true; /* any other key: keep asking */
    }
}

static bool is_char(const e200_key_event *ev, char lower_case)
{
    return ev->key == E200_KEY_CHAR &&
           (ev->ch == (uint32_t)lower_case || ev->ch == (uint32_t)(lower_case - 'a' + 'A'));
}

/* F9 and F10 as answers, without Ctrl: Ctrl+F10 belongs to the host. */
static bool is_plain(const e200_key_event *ev, e200_key key)
{
    return ev->key == key && !(ev->mods & (E200_MOD_CTRL | E200_MOD_ALT));
}

static void handle_confirm_create(e200_app *app, const e200_key_event *ev)
{
    if (is_char(ev, 'y') || is_plain(ev, E200_KEY_F10)) {
        app->mode = create_note(app, app->pending) ? E200_APP_EDIT : app->resume;
    } else if (is_char(ev, 'n') || ev->key == E200_KEY_ESC || is_plain(ev, E200_KEY_F9)) {
        app->mode = app->resume;
        app->msg[0] = '\0';
    } else {
        set_msg(app, create_question(app));
    }
}

/* ---- Menus and commands ------------------------------------------------- */

/* Every command the editor has, as the menus and keys name them. */
enum {
    CMD_NEW = 1,
    CMD_OPEN,
    CMD_FILES,
    CMD_SAVE,
    CMD_EXIT,
    CMD_UNDO,
    CMD_REDO,
    CMD_CUT,
    CMD_COPY,
    CMD_PASTE,
    CMD_DELETE,
    CMD_SELECT_ALL,
    CMD_PROMOTE,
    CMD_DEMOTE,
    CMD_BOLD,
    CMD_UNDERLINE,
    CMD_INSERT,
    CMD_SAVE_AS,
    CMD_RECENT_1,
    CMD_RECENT_2,
    CMD_SIZE,
    CMD_SHOW_ENDS,
    CMD_RULER,
    CMD_STATUS,
    CMD_MARGINS,
    CMD_FIND,
    CMD_REPLACE,
    CMD_FIND_AGAIN,
    CMD_GOTO,
    CMD_LINK,
    CMD_BACK,
    CMD_FORWARD,
    CMD_AI,
    CMD_JAPANESE,
    CMD_HEADINGS,
    CMD_SEARCH_NOTES,
    CMD_RESULTS,
    CMD_BACKLINKS,
    CMD_CHECKBOX,
    CMD_DICTATE,
    CMD_READ,
    CMD_CHAT,
    CMD_CHAT_NEW,
    CMD_CHAT_CONTINUE,
    CMD_HELP,
    CMD_HELP_KEYS,
    CMD_HELP_HELP,
    CMD_ABOUT
};

/* Memo's menus, with the vault's commands where they belong. A menu has at
 * most nine rows, so that it fits under the bar on the smallest grid. */
static const e200_menu_item edit_items[] = {
    {"&Undo", "Ctrl+Z", CMD_UNDO},
    {"&Redo", "Ctrl+Y", CMD_REDO},
    {NULL, NULL, 0},
    {"Cu&t", "Ctrl+X", CMD_CUT},
    {"&Copy", "Ctrl+C", CMD_COPY},
    {"&Paste", "Ctrl+V", CMD_PASTE},
    {"&Delete", "Del", CMD_DELETE},
    {"Select &All", "Ctrl+A", CMD_SELECT_ALL},
    {"Dic&tate", "Ctrl+D", CMD_DICTATE},
    {"Read Al&oud", "Ctrl+R", CMD_READ},
    {NULL, NULL, 0},
    {"Pro&mote", "F7", CMD_PROMOTE},
    {"D&emote", "F8", CMD_DEMOTE},
};
static const e200_menu_item view_items[] = {
    {"Character Si&ze...", NULL, CMD_SIZE},
    {NULL, NULL, 0},
    {"&Ctrl Characters", NULL, CMD_SHOW_ENDS},
    {"&Ruler", NULL, CMD_RULER},
    {"&Status", NULL, CMD_STATUS},
    {NULL, NULL, 0},
    {"Con&versation", "Ctrl+F7", CMD_CHAT},
    {"&New Conversation", NULL, CMD_CHAT_NEW},
    {"Con&tinue Conversation", NULL, CMD_CHAT_CONTINUE},
};
static const e200_menu_item format_items[] = {
    {"&Bold", "F2", CMD_BOLD},
    {"&Underline", "F3", CMD_UNDERLINE},
    {NULL, NULL, 0},
    {"Toggle &Checkbox", "Ctrl+L", CMD_CHECKBOX},
    {NULL, NULL, 0},
    {"&Margins...", NULL, CMD_MARGINS},
};
static const e200_menu_item search_items[] = {
    {"&Goto Line Number...", NULL, CMD_GOTO},
    {"Goto &Heading...", "Ctrl+Shift+O", CMD_HEADINGS},
    {NULL, NULL, 0},
    {"&Find...", "F4", CMD_FIND},
    {"Find/&Replace...", "F5", CMD_REPLACE},
    {"Repeat &Last Find", "Shift+F4", CMD_FIND_AGAIN},
    {NULL, NULL, 0},
    {"Search &Notes...", "Ctrl+Shift+F", CMD_SEARCH_NOTES},
    {"Search Resul&ts", NULL, CMD_RESULTS},
};
static const e200_menu_item links_items[] = {
    {"Follow lin&k", "F6", CMD_LINK},
    {"Back&links...", "Shift+F6", CMD_BACKLINKS},
    {NULL, NULL, 0},
    {"&Back", "Alt+Left", CMD_BACK},
    {"For&ward", "Alt+Right", CMD_FORWARD},
};
static const e200_menu_item options_items[] = {
    {"Text &completion", NULL, CMD_AI},
    {"&Japanese input", "Ctrl+Space", CMD_JAPANESE},
};
static const e200_menu_item help_items[] = {
    {"&Index...", "F1", CMD_HELP},
    {NULL, NULL, 0},
    {"&Keys...", NULL, CMD_HELP_KEYS},
    {"How to Use &Help...", NULL, CMD_HELP_HELP},
    {NULL, NULL, 0},
    {"&About Notes...", NULL, CMD_ABOUT},
};
#define ITEMS(a) a, (int)(sizeof a / sizeof a[0]), 0
static const e200_menu editor_menus[] = {
    {"&File", NULL, 0, 0}, /* its items are the app's: see menu_bar */
    {"&Edit", ITEMS(edit_items)},
    {"&View", ITEMS(view_items)},
    {"F&ormat", ITEMS(format_items)},
    {"&Search", ITEMS(search_items)},
    {"&Links", ITEMS(links_items)},
    {"O&ptions", ITEMS(options_items)},
    {"&Quit", NULL, 0, CMD_EXIT},
    {"&Help", ITEMS(help_items)},
};
#undef ITEMS
#define MENU_COUNT ((int)(sizeof editor_menus / sizeof editor_menus[0]))

/* Memo's File menu, with the notes used last at its foot, as Memo lists
 * its last two files: the latest from the history that are not this one. */
static void build_file_menu(e200_app *app, e200_menu *file)
{
    static const e200_menu_item fixed[] = {
        {"&New...", NULL, CMD_NEW},
        {"&Open...", "F9", CMD_OPEN},
        {"&Insert...", "Shift+F9", CMD_INSERT},
        {"&Files...", NULL, CMD_FILES},
        {"&Save", "F10", CMD_SAVE},
        {"Save &As...", "Shift+F10", CMD_SAVE_AS},
        {NULL, NULL, 0},
        {"E&xit", "Ctrl+Q", CMD_EXIT},
    };
    int n = (int)(sizeof fixed / sizeof fixed[0]);
    memcpy(app->file_menu, fixed, sizeof fixed);
    int recent = 0;
    for (int i = app->back.count - 1; i >= 0 && recent < 2; i--) {
        const char *p = app->back.items[i].path;
        if (strcmp(p, app->path) == 0) continue;
        if (recent == 1 && strcmp(p, app->recent_path[0]) == 0) continue;
        strcpy(app->recent_path[recent], p);
        char label[E200_PATH_MAX + 8];
        snprintf(label, sizeof label, "&%d %s", recent + 1, shown_path(app, p));
        copy_fitting(app->recent_label[recent], sizeof app->recent_label[recent], label);
        recent++;
    }
    if (recent > 0) app->file_menu[n++] = (e200_menu_item){NULL, NULL, 0};
    for (int i = 0; i < recent; i++)
        app->file_menu[n++] = (e200_menu_item){app->recent_label[i], NULL, CMD_RECENT_1 + i};
    file->items = app->file_menu;
    file->count = n;
}

static unsigned menu_flags(const void *ctx, int cmd)
{
    const e200_app *app = ctx;
    const e200_editor *ed = &app->ed;
    bool selected = e200_editor_selection(ed, NULL, NULL);
    bool off = false, on = false;
    switch (cmd) {
    case CMD_UNDO: off = ed->undo.count == 0; break;
    case CMD_REDO: off = ed->redo.count == 0; break;
    case CMD_CUT:
    case CMD_COPY: off = !selected; break;
    case CMD_PASTE: off = ed->clip_len == 0; break;
    case CMD_READ:
        off = !app->reader;
        on = e200_reader_busy(app->reader);
        break;
    case CMD_BACK: off = app->back.count == 0; break;
    case CMD_FORWARD: off = app->forward.count == 0; break;
    case CMD_RESULTS: off = app->found_kind == 0; break;
    case CMD_AI:
        off = !app->ai;
        on = app->ai && app->ai_on;
        break;
    case CMD_JAPANESE:
        off = !app->ime.kkc;
        on = app->ime.kkc && app->ime.on;
        break;
    case CMD_SHOW_ENDS: on = app->show_ends; break;
    case CMD_RULER: on = app->ruler; break;
    case CMD_STATUS: on = !app->hide_status; break;
    case CMD_CHAT: on = app->chat && app->chat_shown; break;
    case CMD_CHAT_CONTINUE: off = !note_is_chat(app); break;
    default: break;
    }
    return (off ? E200_MENU_DISABLED : 0u) | (on ? E200_MENU_CHECKED : 0u);
}

static e200_menu_bar menu_bar(e200_app *app)
{
    memcpy(app->menus, editor_menus, sizeof editor_menus);
    build_file_menu(app, &app->menus[0]);
    e200_menu_bar bar = {app->menus, MENU_COUNT, menu_flags, app};
    return bar;
}

/* Where a position goes when n bytes are inserted at p (n > 0) or removed
 * from p (n < 0). A position at p stays after inserted text. */
static size_t shifted(size_t pos, size_t p, long n)
{
    if (n >= 0) return pos >= p ? pos + (size_t)n : pos;
    size_t gone = (size_t)-n;
    if (pos <= p) return pos;
    return pos - p >= gone ? pos - gone : p;
}

static bool text_at(const e200_buf *b, size_t pos, const char *s, size_t n)
{
    if (pos + n > e200_buf_len(b)) return false;
    for (size_t i = 0; i < n; i++)
        if (e200_buf_at(b, pos + i) != s[i]) return false;
    return true;
}

/* Memo's Bold and Underline as Markdown: around a selection the markers
 * are added, or taken away if they are there; at the cursor a pair is
 * put in to type between ("starts the mode"), or the cursor steps over a
 * closing marker ("stops it"). */
static void toggle_style(e200_app *app, const char *mark)
{
    e200_editor *ed = &app->ed;
    const e200_buf *b = &ed->buf;
    size_t k = strlen(mark), from, to;
    if (!e200_editor_selection(ed, &from, &to)) {
        size_t c = ed->cursor;
        if (text_at(b, c, mark, k)) {
            ed->cursor = c + k;
            ed->typing_run = false;
            return;
        }
        char pair[8];
        memcpy(pair, mark, k);
        memcpy(pair + k, mark, k);
        unsigned step = e200_editor_begin_step(ed);
        check(app, e200_editor_insert_at(ed, step, c, pair, 2 * k));
        ed->cursor = c + k;
        return;
    }
    bool cursor_at_end = ed->cursor == to;
    unsigned step = e200_editor_begin_step(ed);
    bool ok;
    if (from >= k && text_at(b, from - k, mark, k) && text_at(b, to, mark, k)) {
        ok = e200_editor_delete_at(ed, step, to, k) && e200_editor_delete_at(ed, step, from - k, k);
        from -= k;
        to -= k;
    } else {
        ok = e200_editor_insert_at(ed, step, to, mark, k) &&
             e200_editor_insert_at(ed, step, from, mark, k);
        from += k;
        to += k;
    }
    if (!ok) {
        set_msg(app, "Out of memory");
        return;
    }
    ed->anchor = cursor_at_end ? from : to;
    ed->cursor = cursor_at_end ? to : from;
    ed->selecting = true;
}

/* What a line is to Promote and Demote: a heading (its '#'s counted), a
 * list item, or neither. */
typedef enum { LINE_OTHER, LINE_HEADING, LINE_ITEM } line_kind;

static line_kind outline_kind(const e200_buf *b, size_t ls, int *hashes)
{
    size_t end = e200_buf_line_end(b, ls), p = ls;
    int n = 0;
    while (p < end && e200_buf_at(b, p) == '#') p++, n++;
    if (n >= 1 && n <= 6 && (p == end || e200_buf_at(b, p) == ' ')) {
        *hashes = n;
        return LINE_HEADING;
    }
    p = ls;
    while (p < end && (e200_buf_at(b, p) == ' ' || e200_buf_at(b, p) == '\t')) p++;
    char c = p < end ? e200_buf_at(b, p) : '\0';
    if ((c == '-' || c == '*' || c == '+') && p + 1 < end && e200_buf_at(b, p + 1) == ' ')
        return LINE_ITEM;
    size_t d = p;
    while (d < end && e200_buf_at(b, d) >= '0' && e200_buf_at(b, d) <= '9') d++;
    if (d > p && d + 1 < end && (e200_buf_at(b, d) == '.' || e200_buf_at(b, d) == ')') &&
        e200_buf_at(b, d + 1) == ' ')
        return LINE_ITEM;
    return LINE_OTHER;
}

/* Memo's Promote and Demote on Markdown's outline: a heading loses or
 * gains a '#' (levels 1-6), a list item loses or gains a level of indent
 * (a tab; Promote also takes up to four spaces). Every line the selection
 * touches is done, as one undo step. */
static void outline(e200_app *app, bool promote)
{
    e200_editor *ed = &app->ed;
    const e200_buf *b = &ed->buf;
    size_t from, to;
    bool selected = e200_editor_selection(ed, &from, &to);
    if (!selected) from = to = ed->cursor;
    else if (to > from && e200_buf_line_start(b, to) == to) to--; /* a line selected whole */
    size_t cursor = ed->cursor, anchor = ed->anchor;

    unsigned step = e200_editor_begin_step(ed);
    int changed = 0, outlines = 0;
    bool ok = true;
    /* From the last line up, so that the earlier lines do not move. */
    size_t ls = e200_buf_line_start(b, to);
    for (;;) {
        int hashes = 0;
        line_kind kind = outline_kind(b, ls, &hashes);
        long delta = 0;
        if (kind == LINE_HEADING) {
            outlines++;
            if (!promote && hashes < 6) {
                ok = e200_editor_insert_at(ed, step, ls, "#", 1);
                delta = 1;
            } else if (promote && hashes > 1) {
                ok = e200_editor_delete_at(ed, step, ls, 1);
                delta = -1;
            }
        } else if (kind == LINE_ITEM) {
            outlines++;
            if (!promote) {
                ok = e200_editor_insert_at(ed, step, ls, "\t", 1);
                delta = 1;
            } else {
                size_t n = 0;
                if (e200_buf_at(b, ls) == '\t') n = 1;
                else
                    while (n < 4 && e200_buf_at(b, ls + n) == ' ') n++;
                if (n > 0) {
                    ok = e200_editor_delete_at(ed, step, ls, n);
                    delta = -(long)n;
                }
            }
        }
        if (!ok) break;
        if (delta != 0) {
            changed++;
            cursor = shifted(cursor, ls, delta);
            anchor = shifted(anchor, ls, delta);
        }
        if (ls == 0 || ls <= from) break;
        ls = e200_buf_line_start(b, ls - 1);
        if (ls < e200_buf_line_start(b, from)) break;
    }
    ed->cursor = cursor;
    ed->anchor = anchor;
    ed->selecting = selected;
    if (!ok) set_msg(app, "Out of memory");
    else if (changed == 0)
        set_msg(app, outlines == 0 ? "Not an outline" : promote ? "Top level" : "Lowest level");
}

static void toggle_ai(e200_app *app)
{
    if (!app->ai) {
        set_msg(app, "AI not set up");
        return;
    }
    app->ai_on = !app->ai_on;
    app->ai_retry_at = 0;
    set_msg(app, app->ai_on ? "AI on" : "AI off");
}

static void toggle_japanese(e200_app *app)
{
    if (!app->ime.kkc) {
        set_msg(app, "No kana input");
        return;
    }
    e200_ime_reset(&app->ime);
    app->ime.on = !app->ime.on;
    if (app->ime.on && !e200_kkc_has_dict(app->ime.kkc)) set_msg(app, "Kana only");
}

static void open_help(e200_app *app, const char *page)
{
    e200_help_open(&app->help, &e200_notes_help, page);
    app->mode = E200_APP_HELP;
}

/* ---- Find, Replace and Goto --------------------------------------------- */

enum { DLG_FIND = 1, DLG_REPLACE, DLG_GOTO, DLG_NOT_FOUND, DLG_SIZE, DLG_MARGINS, DLG_SAVE_AS, DLG_OVERWRITE, DLG_SEARCH };
enum { B_PREV = 1, B_NEXT, B_OK, B_FIND_NEXT, B_REPLACE, B_REPLACE_ALL, B_GOTO, B_YES, B_NO };

/* Memo's dialogs. The index of each control is used below. */
static const e200_dlg_control find_controls[] = {
    {E200_DLG_FIELD, "&Search for", E200_KEY_NONE, 0},
    {E200_DLG_CHECK, "&Case sensitive", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "&Prev", E200_KEY_F3, B_PREV},
    {E200_DLG_BUTTON, "&Next", E200_KEY_F4, B_NEXT},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_NEXT},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
};
static const e200_dlg_spec find_spec = {"Find", find_controls, 6, B_NEXT, false};

static const e200_dlg_control replace_controls[] = {
    {E200_DLG_FIELD, "&Search for", E200_KEY_NONE, 0},
    {E200_DLG_FIELD, "&Replace with", E200_KEY_NONE, 0},
    {E200_DLG_CHECK, "&Case sensitive", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "&Find Next", E200_KEY_F4, B_FIND_NEXT},
    {E200_DLG_BUTTON, "Re&place", E200_KEY_F5, B_REPLACE},
    {E200_DLG_BUTTON, "Replace &All", E200_KEY_F6, B_REPLACE_ALL},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
};
#define REPLACE_BUTTON 4
/* At the foot of the screen, so that the matches above stay in sight. */
static const e200_dlg_spec replace_spec = {"Find and Replace", replace_controls, 7, B_FIND_NEXT,
                                           true};

static const e200_dlg_control goto_controls[] = {
    {E200_DLG_FIELD, "&Goto line", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_GOTO},
};
static const e200_dlg_spec goto_spec = {"Goto", goto_controls, 3, B_GOTO, false};

static const e200_dlg_control not_found_controls[] = {
    {E200_DLG_TEXT, "Text not found", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK},
};
static const e200_dlg_spec not_found_spec = {"Error", not_found_controls, 2, B_OK, false};

/* Search Notes: Find's dialog for the whole vault. */
static const e200_dlg_control search_controls[] = {
    {E200_DLG_FIELD, "&Search for", E200_KEY_NONE, 0},
    {E200_DLG_CHECK, "&Case sensitive", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
};
static const e200_dlg_spec search_spec = {"Search notes", search_controls, 4, B_OK, false};

static void open_dialog(e200_app *app, const e200_dlg_spec *spec, int kind)
{
    e200_dialog_open(&app->dlg, spec);
    app->dlg_kind = kind;
    app->mode = E200_APP_DIALOG;
}

static void open_find(e200_app *app)
{
    open_dialog(app, &find_spec, DLG_FIND);
    e200_dialog_set_text(&app->dlg, 0, app->find_text);
    app->dlg.checked[1] = app->find_case;
}

static void open_replace(e200_app *app)
{
    open_dialog(app, &replace_spec, DLG_REPLACE);
    e200_dialog_set_text(&app->dlg, 0, app->find_text);
    e200_dialog_set_text(&app->dlg, 1, app->repl_text);
    app->dlg.checked[2] = app->find_case;
    app->dlg.disabled[REPLACE_BUTTON] = true; /* until something is found */
}

static void open_goto(e200_app *app)
{
    open_dialog(app, &goto_spec, DLG_GOTO);
    e200_dialog_set_text(&app->dlg, 0, app->goto_text);
}

/* Search Notes starts from the selection when it is a short piece of one
 * line, else from the last text searched for in the notes or the note. */
static void open_search_notes(e200_app *app)
{
    char text[E200_DLG_TEXT_MAX];
    size_t from, to;
    const e200_buf *b = &app->ed.buf;
    if (e200_editor_selection(&app->ed, &from, &to) && to - from < sizeof text &&
        e200_buf_line_end(b, from) >= to) {
        e200_buf_copy(b, from, to - from, text);
        text[to - from] = '\0';
    } else {
        copy_fitting(text, sizeof text, app->search_text[0] ? app->search_text : app->find_text);
    }
    open_dialog(app, &search_spec, DLG_SEARCH);
    e200_dialog_set_text(&app->dlg, 0, text);
    app->dlg.checked[1] = app->search_case;
}

/* Memo's Error box. */
static void not_found(e200_app *app)
{
    open_dialog(app, &not_found_spec, DLG_NOT_FOUND);
}

/* Put the row that shows `pos` at the top of the window, as Memo does
 * with a match and with Goto. */
static void row_to_top(e200_app *app, size_t pos)
{
    e200_edit_view v;
    app_view(app, &v);
    e200_row r;
    e200_editor_row_of(&app->ed, &v, pos, &r);
    app->ed.top = r.start;
}

/* Look for the search text from the cursor and select what is found: on
 * a small screen a selection shows the whole match where Memo's cursor
 * shows its first character. Forward starts after the cursor (after the
 * selection, a match found before), backward before the selection. */
static bool find_next(e200_app *app, bool backward)
{
    e200_editor *ed = &app->ed;
    size_t n = strlen(app->find_text), from, to, at;
    if (!e200_editor_selection(ed, &from, &to)) {
        from = ed->cursor;
        to = e200_buf_next(&ed->buf, ed->cursor);
    }
    if (!e200_editor_find(ed, app->find_text, n, backward ? from : to, backward, app->find_case,
                          &at))
        return false;
    ed->anchor = at;
    ed->cursor = at + n;
    ed->selecting = true;
    ed->goal_col = -1;
    ed->typing_run = false;
    row_to_top(app, at);
    return true;
}

/* True if the selection is a match of the search text. */
static bool at_match(const e200_app *app)
{
    size_t from, to, at;
    size_t n = strlen(app->find_text);
    return e200_editor_selection(&app->ed, &from, &to) && to - from == n && n > 0 &&
           e200_editor_find(&app->ed, app->find_text, n, from, false, app->find_case, &at) &&
           at == from;
}

/* The selected match replaced, as one undo step; the cursor after it. */
static bool replace_here(e200_app *app, unsigned step)
{
    e200_editor *ed = &app->ed;
    size_t from, to;
    e200_editor_selection(ed, &from, &to);
    size_t rn = strlen(app->repl_text);
    if (!e200_editor_delete_at(ed, step, from, to - from) ||
        !e200_editor_insert_at(ed, step, from, app->repl_text, rn)) {
        set_msg(app, "Out of memory");
        return false;
    }
    ed->cursor = from + rn;
    ed->selecting = false;
    return true;
}

/* Every match from the selection or the cursor to the end, as one undo
 * step. Returns how many were replaced. */
static long replace_all(e200_app *app)
{
    e200_editor *ed = &app->ed;
    size_t n = strlen(app->find_text), rn = strlen(app->repl_text), from, to, at;
    if (!e200_editor_selection(ed, &from, &to)) from = ed->cursor;
    unsigned step = e200_editor_begin_step(ed);
    long done = 0;
    size_t end = from;
    while (e200_editor_find(ed, app->find_text, n, from, false, app->find_case, &at)) {
        if (!e200_editor_delete_at(ed, step, at, n) ||
            !e200_editor_insert_at(ed, step, at, app->repl_text, rn)) {
            set_msg(app, "Out of memory");
            break;
        }
        done++;
        from = end = at + rn;
    }
    ed->cursor = end;
    ed->selecting = false;
    return done;
}

/* The start of logical line `line`, counted from 1; past the end, the
 * last line, as Memo's Goto. */
static size_t line_pos(const e200_buf *b, unsigned long line)
{
    size_t pos = 0, len = e200_buf_len(b);
    for (unsigned long k = 1; k < line; k++) {
        size_t e = e200_buf_line_end(b, pos);
        if (e >= len) break;
        pos = e + 1;
    }
    return pos;
}

static void goto_line(e200_app *app, long line)
{
    size_t pos = line_pos(&app->ed.buf, (unsigned long)line);
    app->ed.cursor = pos;
    app->ed.selecting = false;
    app->ed.goal_col = -1;
    row_to_top(app, pos);
}


/* ---- Places: headings, notes found, backlinks ---------------------------- */

enum { FOUND_TEXT = 1, FOUND_LINKS };
/* The longest line looked at for a heading or a block's id. */
#define HEAD_LINE_MAX 512

/* The cursor at pos, with the n bytes after it selected (none when n is 0
 * or they run past the line), and its row at the top of the window. */
static void show_place(e200_app *app, size_t pos, size_t n)
{
    e200_editor *ed = &app->ed;
    place_cursor(app, pos);
    pos = ed->cursor;
    if (n > 0 && pos + n <= e200_buf_line_end(&ed->buf, pos)) {
        ed->anchor = pos;
        ed->cursor = pos + n;
        ed->selecting = true;
    }
    ed->goal_col = -1;
    ed->typing_run = false;
    row_to_top(app, pos);
}

/* The start of the line a link's #fragment names: a heading (the last
 * part of "A#B", as Obsidian nests them) or, after '^', a block's id at the
 * end of a line. Fenced code is passed over. (size_t)-1 if there is none. */
static size_t find_fragment(const e200_buf *b, const char *frag, size_t n)
{
    char want[E200_PATH_MAX];
    if (n >= sizeof want) return (size_t)-1;
    memcpy(want, frag, n);
    want[n] = '\0';
    percent_decode(want);
    const char *w = strrchr(want, '#') ? strrchr(want, '#') + 1 : want;
    size_t wn = strlen(w);
    bool block = w[0] == '^';
    if (wn == 0 || (block && wn == 1)) return (size_t)-1;

    char line[HEAD_LINE_MAX];
    size_t ls = 0, len = e200_buf_len(b);
    bool fenced = false;
    for (;;) {
        size_t le = e200_buf_line_end(b, ls);
        size_t ln = le - ls;
        if (block) {
            /* " ^id" at the end of the line: only its end is needed. */
            size_t from = ln > sizeof line ? le - sizeof line : ls;
            size_t k = e200_buf_copy(b, from, le - from, line);
            while (k > 0 && (line[k - 1] == ' ' || line[k - 1] == '\r')) k--;
            if (k >= wn && memcmp(line + k - wn, w, wn) == 0 &&
                (k == wn || line[k - wn - 1] == ' ')) {
                return ls;
            }
        } else {
            size_t k = e200_buf_copy(b, ls, ln < sizeof line ? ln : sizeof line, line);
            size_t t, tl;
            if (e200_md_is_fence(line, k)) fenced = !fenced;
            else if (!fenced && e200_md_heading(line, k, &t, &tl) > 0 &&
                     e200_md_heading_matches(line + t, tl, w, wn))
                return ls;
        }
        if (le >= len) return (size_t)-1;
        ls = le + 1;
    }
}

/* After following a link with a #fragment into a note: go to it. */
static bool jump_to_fragment(e200_app *app, const char *frag, size_t n)
{
    size_t at = find_fragment(&app->ed.buf, frag, n);
    if (at == (size_t)-1) {
        set_msg(app, "No heading");
        return false;
    }
    show_place(app, at, 0);
    return true;
}

/* A link to a heading of this note: there, with the place left kept for
 * Back. */
static void jump_here(e200_app *app, const char *frag, size_t n)
{
    size_t from = app->ed.cursor;
    size_t at = find_fragment(&app->ed.buf, frag, n);
    if (at == (size_t)-1) {
        set_msg(app, "No heading");
        return;
    }
    nav_push(&app->back, app->path, from);
    nav_clear(&app->forward);
    show_place(app, at, 0);
}

static void heads_close(e200_app *app)
{
    e200_ns_free(&app->heads);
    app->showing_heads = false;
    app->mode = E200_APP_EDIT;
}

/* Goto Heading: the note's headings as a list, indented by level, with
 * the one the cursor is under chosen. */
static void heads_open(e200_app *app)
{
    const e200_buf *b = &app->ed.buf;
    e200_ns_free(&app->heads);
    char line[HEAD_LINE_MAX];
    size_t ls = 0, len = e200_buf_len(b), sel = 0;
    unsigned long no = 1;
    bool fenced = false;
    for (;;) {
        size_t le = e200_buf_line_end(b, ls);
        size_t k = e200_buf_copy(b, ls, le - ls < sizeof line ? le - ls : sizeof line, line);
        size_t t, tl;
        int level;
        if (e200_md_is_fence(line, k)) {
            fenced = !fenced;
        } else if (!fenced && (level = e200_md_heading(line, k, &t, &tl)) > 0) {
            char row[E200_NS_ROW_TEXT];
            size_t ind = (size_t)(level - 1) * 2;
            size_t cut = tl < sizeof row - ind ? tl : sizeof row - ind;
            memset(row, ' ', ind);
            memcpy(row + ind, line + t, cut);
            if (!e200_ns_add(&app->heads, E200_NS_HERE, no, t, 0, level, row, ind + cut)) break;
            if (ls <= app->ed.cursor) sel = app->heads.count - 1;
        }
        if (le >= len) break;
        ls = le + 1;
        no++;
    }
    if (app->heads.count == 0) {
        e200_ns_free(&app->heads);
        set_msg(app, "No headings");
        return;
    }
    app->showing_heads = true;
    app->mode = E200_APP_RESULTS;
    app->sel = sel;
    app->scroll = 0;
}

static void found_show(e200_app *app)
{
    app->showing_heads = false;
    app->mode = E200_APP_RESULTS;
    app->sel = app->found_sel;
    app->scroll = app->found_scroll;
}

/* Search the vault for `what` (FOUND_TEXT), or for the links to the note
 * open (FOUND_LINKS). The note open is searched as it is on screen. */
static void found_start(e200_app *app, int kind, const char *what)
{
    const char *rel = e200_path_inside(app->root, app->path);
    if (kind == FOUND_LINKS && (!rel || !*rel)) {
        set_msg(app, "Outside vault");
        return;
    }
    e200_ns_free(&app->found);
    app->found_kind = 0;
    bool ok = kind == FOUND_TEXT
                  ? e200_ns_start_text(&app->found, app->root, what, app->search_case)
                  : e200_ns_start_links(&app->found, app->root, rel);
    if (!ok) {
        set_msg(app, "Cannot read");
        return;
    }
    copy_fitting(app->found_what, sizeof app->found_what, kind == FOUND_TEXT ? what : rel);
    app->found_kind = kind;
    if (app->ed.modified && rel && *rel) {
        size_t len = e200_buf_len(&app->ed.buf);
        char *text = malloc(len ? len : 1);
        if (text) {
            e200_buf_copy(&app->ed.buf, 0, len, text);
            e200_ns_give(&app->found, rel, text, len);
            free(text);
        }
    }
    e200_ns_step(&app->found, SEARCH_BUDGET);
    app->found_sel = app->found_scroll = 0;
    found_show(app);
    if (app->found.index.truncated) set_msg(app, "Too many files");
}

/* Enter in the list: go to the place chosen. A note's own row stands for
 * its first place. The list of notes found is kept for Search Results. */
static void results_open(e200_app *app)
{
    e200_ns *ns = app->showing_heads ? &app->heads : &app->found;
    if (app->sel >= ns->count) return;
    e200_ns_row row = ns->rows[app->sel];
    if (app->showing_heads) {
        size_t at = line_pos(&app->ed.buf, row.line);
        heads_close(app);
        show_place(app, at, 0);
        return;
    }
    if (row.line == 0 && app->sel + 1 < ns->count && ns->rows[app->sel + 1].note == row.note)
        row = ns->rows[app->sel + 1];
    char path[E200_PATH_MAX];
    if (!e200_path_join(path, sizeof path, app->root, e200_ns_path(ns, &row))) {
        set_msg(app, "Bad path");
        return;
    }
    if (!ns->done) e200_ns_stop(ns);
    app->found_sel = app->sel;
    app->found_scroll = app->scroll;
    if (!go_to(app, path, false)) return;
    app->mode = E200_APP_EDIT;
    if (row.line == 0) return;
    const e200_buf *b = &app->ed.buf;
    size_t ls = line_pos(b, row.line), le = e200_buf_line_end(b, ls);
    size_t at = ls + row.col <= le ? ls + row.col : le;
    show_place(app, at, row.len);
}

static void results_close(e200_app *app)
{
    if (app->showing_heads) {
        heads_close(app);
        return;
    }
    app->found_sel = app->sel;
    app->found_scroll = app->scroll;
    app->mode = E200_APP_EDIT;
}

static void handle_results(e200_app *app, const e200_key_event *ev, int page)
{
    e200_ns *ns = app->showing_heads ? &app->heads : &app->found;
    if (list_key(app, ev, ns->count, page)) return;
    if (ev->key == E200_KEY_ENTER || is_plain(ev, E200_KEY_F10)) {
        results_open(app);
    } else if (ev->key == E200_KEY_ESC || is_plain(ev, E200_KEY_F9)) {
        if (!app->showing_heads && !app->found.done) {
            e200_ns_stop(&app->found); /* the first Esc stops the search */
            set_msg(app, "Stopped");
        } else {
            results_close(app);
        }
    }
}

/* Ctrl+L: a task's box ticked or cleared; a list item without one gets an
 * empty box, any other line becomes a task. Every line the selection
 * touches is done (headings, and empty lines in a selection, aside), as
 * one undo step. */
static void toggle_box(e200_app *app)
{
    e200_editor *ed = &app->ed;
    const e200_buf *b = &ed->buf;
    size_t from, to;
    bool selected = e200_editor_selection(ed, &from, &to);
    if (!selected) from = to = ed->cursor;
    else if (to > from && e200_buf_line_start(b, to) == to) to--; /* a line selected whole */
    size_t cursor = ed->cursor, anchor = ed->anchor;
    unsigned step = e200_editor_begin_step(ed);
    bool ok = true;
    int changed = 0;
    size_t first = e200_buf_line_start(b, from);
    /* From the last line up, so that the earlier lines do not move. */
    for (size_t ls = e200_buf_line_start(b, to);; ls = e200_buf_line_start(b, ls - 1)) {
        char head[64];
        size_t le = e200_buf_line_end(b, ls);
        size_t n = e200_buf_copy(b, ls, le - ls < sizeof head ? le - ls : sizeof head, head);
        e200_md_block blk;
        bool block = e200_md_block_start(head, n, &blk);
        if (e200_md_heading(head, n, NULL, NULL) == 0 && !(selected && n == 0)) {
            if (blk.box) {
                size_t at = ls + blk.box_at + 1;
                ok = e200_editor_delete_at(ed, step, at, 1) &&
                     e200_editor_insert_at(ed, step, at, blk.box == 1 ? "x" : " ", 1);
            } else {
                const char *add = block && blk.item ? "[ ] " : "- [ ] ";
                size_t at = ls + blk.text, k = strlen(add);
                ok = e200_editor_insert_at(ed, step, at, add, k);
                if (ok) {
                    cursor = shifted(cursor, at, (long)k);
                    anchor = shifted(anchor, at, (long)k);
                }
            }
            changed++;
        }
        if (!ok || ls <= first) break;
    }
    ed->cursor = cursor;
    ed->anchor = anchor;
    ed->selecting = selected;
    ed->typing_run = false;
    if (!ok) set_msg(app, "Out of memory");
    else if (changed == 0) set_msg(app, "Not a list");
}

/* ---- Linked notes for completion ----------------------------------------- */

/* So many of the notes linked from the text before the cursor go with a
 * request, the links nearest the cursor first, and so much of each. */
#define LINKED_NOTES 3
#define LINKED_EACH 800

static uint32_t fnv(uint32_t h, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)s[i]) * 16777619u;
    return h;
}

/* The first `cap` bytes of a file, cut at a character boundary. */
static size_t read_head(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(out, 1, cap, f);
    fclose(f);
    if (n == cap)
        while (n > 0 && ((unsigned char)out[n] & 0xC0u) == 0x80u) n--;
    return n;
}

/* Work out app->linked for text[0..n), the text a request sends: the
 * start of each note it links to, as "### path" and its text. Nothing is
 * read again while the links and the note stay the same. */
static void linked_update(e200_app *app, const char *text, size_t n)
{
    /* On the heap: the folder walk below wants the stack. */
    struct linked_want {
        char target[E200_PATH_MAX];
        bool wiki;
    } *want = malloc(LINKED_NOTES * sizeof *want);
    if (!want) return;
    int count = 0;
    uint32_t key = fnv(2166136261u, app->path, strlen(app->path));
    size_t le = n;
    while (count < LINKED_NOTES) {
        size_t ls = le;
        while (ls > 0 && text[ls - 1] != '\n') ls--;
        e200_md_link links[8];
        int nl = 0;
        size_t p = 0;
        e200_md_link lk;
        while (nl < 8 && e200_md_next_link(text + ls, le - ls, p, &lk)) {
            links[nl++] = lk;
            p = lk.end;
        }
        for (int i = nl - 1; i >= 0 && count < LINKED_NOTES; i--) {
            const char *t = text + ls + links[i].target;
            size_t tn = links[i].target_len;
            bool wiki = links[i].kind == E200_MD_LINK_WIKI;
            if (!wiki && links[i].frag_len > 0) tn -= links[i].frag_len + 1;
            if (tn == 0 || tn >= E200_PATH_MAX - 4) continue;
            char name[E200_PATH_MAX];
            memcpy(name, t, tn);
            name[tn] = '\0';
            if (!wiki && (strstr(name, "://") || strncmp(name, "mailto:", 7) == 0)) continue;
            bool seen = false;
            for (int k = 0; k < count; k++)
                seen = seen || (want[k].wiki == wiki && strcmp(want[k].target, name) == 0);
            if (seen) continue;
            strcpy(want[count].target, name);
            want[count].wiki = wiki;
            key = fnv(key, name, tn + 1) ^ (wiki ? 1u : 0u);
            count++;
        }
        if (ls == 0) break;
        le = ls - 1;
    }
    if (key == app->linked_key || count == 0) {
        if (count == 0) {
            free(app->linked);
            app->linked = NULL;
            app->linked_len = 0;
            app->linked_key = key;
        }
        free(want);
        return;
    }
    free(app->linked);
    app->linked = NULL;
    app->linked_len = 0;
    app->linked_key = key;

    e200_vault_index index = {0};
    bool scanned = false;
    char *out = malloc(E200_COMPLETE_LINKED_MAX + 1);
    if (!out) {
        free(want);
        return;
    }
    size_t used = 0;
    for (int i = 0; i < count; i++) {
        char path[E200_PATH_MAX];
        bool fits;
        if (want[i].wiki) {
            if (!scanned) scanned = e200_vault_scan(app->root, &index);
            long at = scanned ? e200_vault_find(&index, want[i].target, strlen(want[i].target)) : -1;
            fits = at >= 0 && e200_path_join(path, sizeof path, app->root, index.paths[at]);
        } else {
            char dir[E200_PATH_MAX];
            percent_decode(want[i].target);
            e200_path_dir(app->path, dir, sizeof dir);
            const char *t = want[i].target;
            fits = e200_path_join(path, sizeof path, t[0] == '/' ? app->root : dir,
                                  t[0] == '/' ? t + 1 : t) &&
                   e200_path_normalize(path) && e200_path_inside(app->root, path);
        }
        if (!fits || strcmp(path, app->path) == 0 || !e200_path_is_note(path)) continue;
        const char *shown = shown_path(app, path);
        size_t sn = strlen(shown);
        if (used + sn + 8 >= E200_COMPLETE_LINKED_MAX) break;
        used += (size_t)snprintf(out + used, E200_COMPLETE_LINKED_MAX + 1 - used, "### %s\n", shown);
        size_t room = E200_COMPLETE_LINKED_MAX - used - 2;
        size_t got = read_head(path, out + used, room < LINKED_EACH ? room : LINKED_EACH);
        while (got > 0 && (out[used + got - 1] == '\n' || out[used + got - 1] == '\r' ||
                           out[used + got - 1] == ' '))
            got--;
        used += got;
        out[used++] = '\n';
        out[used++] = '\n';
        if (used + 16 >= E200_COMPLETE_LINKED_MAX) break;
    }
    if (scanned) e200_vault_index_free(&index);
    free(want);
    if (used == 0) {
        free(out);
        return;
    }
    out[used] = '\0';
    app->linked = out;
    app->linked_len = used;
}

/* ---- View, Margins, Save As and Insert ------------------------------------ */

static const e200_dlg_control margins_controls[] = {
    {E200_DLG_FIELD, "&Right margin", E200_KEY_NONE, 0},
    {E200_DLG_TEXT, "0: the window's width", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK},
};
static const e200_dlg_spec margins_spec = {"Margins", margins_controls, 4, B_OK, false};

static const e200_dlg_control save_as_controls[] = {
    {E200_DLG_FIELD, "&Save as", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL},
    {E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK},
};
static const e200_dlg_spec save_as_spec = {"Save the note as", save_as_controls, 3, B_OK, false};

static const e200_dlg_control overwrite_controls[] = {
    {E200_DLG_TEXT, "A note has that name.", E200_KEY_NONE, 0},
    {E200_DLG_TEXT, "Replace it?", E200_KEY_NONE, 0},
    {E200_DLG_BUTTON, "&Yes", E200_KEY_F3, B_YES},
    {E200_DLG_BUTTON, "&No", E200_KEY_F6, B_NO},
};
static const e200_dlg_spec overwrite_spec = {"Save As", overwrite_controls, 4, B_NO, false};

/* Memo's Character Size: a choice of the fonts, each with the columns and
 * rows it gives on this panel; after 16 to 8 dots, the smoothed sizes
 * above 16 when the fonts file has them. The labels depend on the panel, so the dialog's
 * table is the app's. */
static void open_size(e200_app *app)
{
    int px[E200_FONT_SIZES_MAX];
    int n = e200_font_sizes(px, E200_FONT_SIZES_MAX);
    if (n > E200_APP_SIZES_MAX) n = E200_APP_SIZES_MAX;
    app->n_sizes = n;
    for (int i = 0; i < n; i++) {
        const e200_font *f = e200_font_by_px(px[i]);
        int cols = f ? app->profile.width / f->cell_w : 0;
        int rows = f ? app->profile.height / f->cell_h : 0;
        app->size_px[i] = px[i];
        snprintf(app->size_label[i], sizeof app->size_label[i], "&%d  %2d dot, %d x %d",
                 (i + 1) % 10, px[i], cols, rows);
        app->size_controls[i] = (e200_dlg_control){E200_DLG_RADIO, app->size_label[i],
                                                   E200_KEY_NONE, 0};
    }
    app->size_controls[n] =
        (e200_dlg_control){E200_DLG_BUTTON, "Cancel", E200_KEY_NONE, E200_DLG_CANCEL};
    app->size_controls[n + 1] = (e200_dlg_control){E200_DLG_BUTTON, "OK", E200_KEY_NONE, B_OK};
    app->size_spec = (e200_dlg_spec){"Character Size", app->size_controls, n + 2, B_OK, false};
    open_dialog(app, &app->size_spec, DLG_SIZE);
    for (int i = 0; i < n; i++) {
        app->dlg.checked[i] = px[i] == app->font_px;
        if (app->dlg.checked[i]) app->dlg.focus = i;
    }
}

static void open_margins(e200_app *app)
{
    char text[16];
    snprintf(text, sizeof text, "%d", app->wrap_cols);
    open_dialog(app, &margins_spec, DLG_MARGINS);
    e200_dialog_set_text(&app->dlg, 0, text);
}

static void open_save_as(e200_app *app)
{
    open_dialog(app, &save_as_spec, DLG_SAVE_AS);
    e200_dialog_set_text(&app->dlg, 0, shown_path(app, app->path));
}

/* Save the note at `path` and go on editing it there. */
static void save_as(e200_app *app, const char *path)
{
    if (e200_editor_save(&app->ed, path) != E200_BUF_OK) {
        set_msg(app, "Save failed");
        return;
    }
    set_document_path(app, path);
    app->doc_serial++; /* the session follows the note under its new name */
    set_msg(app, "Saved");
}

/* The name typed in Save As, as a path in the vault. */
static void save_as_typed(e200_app *app, const char *typed)
{
    char name[E200_DLG_TEXT_MAX + 4], path[E200_PATH_MAX];
    copy_fitting(name, E200_DLG_TEXT_MAX, typed);
    if (!name_parts_ok(name)) {
        set_msg(app, "Bad name");
        return;
    }
    if (!strchr(base_name(name), '.')) strcat(name, ".md");
    if (!e200_path_join(path, sizeof path, app->root, name) || !e200_path_normalize(path) ||
        !e200_path_inside(app->root, path)) {
        set_msg(app, "Bad name");
        return;
    }
    if (needs_folder(path)) {
        set_msg(app, "No such folder");
        return;
    }
    switch (e200_path_stat(path)) {
    case E200_PATH_MISSING: save_as(app, path); return;
    case E200_PATH_FILE:
        if (strcmp(path, app->path) == 0) {
            save(app);
            return;
        }
        strcpy(app->saveas_path, path);
        open_dialog(app, &overwrite_spec, DLG_OVERWRITE);
        app->dlg.focus = 3; /* No: Enter must not write over a note */
        return;
    default: set_msg(app, "Bad name"); return;
    }
}

/* Memo's Insert: the text of another note at the cursor, as one undo
 * step. CR LF line ends become LF, as when a note is opened. */
static void insert_note(e200_app *app, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        set_msg(app, "Cannot read");
        return;
    }
    size_t cap = 4096, n = 0;
    char *text = malloc(cap);
    bool ok = text != NULL;
    while (ok) {
        if (n == cap) {
            char *more = cap < E200_INSERT_MAX ? realloc(text, cap * 2) : NULL;
            if (!more) {
                ok = false;
                break;
            }
            text = more;
            cap *= 2;
        }
        size_t got = fread(text + n, 1, cap - n, f);
        n += got;
        if (got == 0) break;
    }
    fclose(f);
    if (!ok) {
        free(text);
        set_msg(app, "File too large");
        return;
    }
    size_t out = 0;
    for (size_t i = 0; i < n; i++)
        if (!(text[i] == '\r' && i + 1 < n && text[i + 1] == '\n')) text[out++] = text[i];
    e200_editor *ed = &app->ed;
    ed->typing_run = false;
    check(app, e200_editor_insert(ed, text, out));
    ed->typing_run = false;
    free(text);
}

/* Read what the Find or Replace dialog holds into what is remembered. */
static void take_search(e200_app *app, int case_index)
{
    copy_fitting(app->find_text, sizeof app->find_text, e200_dialog_text(&app->dlg, 0));
    app->find_case = app->dlg.checked[case_index];
}

static void dialog_done(e200_app *app)
{
    app->mode = E200_APP_EDIT;
    app->dlg_kind = 0;
}

static void handle_dialog(e200_app *app, const e200_key_event *ev)
{
    int cmd = e200_dialog_key(&app->dlg, ev);
    if (cmd == 0) return;
    switch (app->dlg_kind) {
    case DLG_FIND:
        if (cmd == E200_DLG_CANCEL) {
            dialog_done(app);
            return;
        }
        take_search(app, 1);
        dialog_done(app);
        if (!app->find_text[0]) return;
        app->find_back = cmd == B_PREV;
        if (!find_next(app, app->find_back)) not_found(app);
        return;
    case DLG_REPLACE: {
        if (cmd == E200_DLG_CANCEL) {
            dialog_done(app);
            return;
        }
        take_search(app, 2);
        copy_fitting(app->repl_text, sizeof app->repl_text, e200_dialog_text(&app->dlg, 1));
        app->find_back = false;
        if (!app->find_text[0]) return;
        if (cmd == B_REPLACE_ALL) {
            long n = replace_all(app);
            dialog_done(app);
            if (n == 0) {
                not_found(app);
                return;
            }
            char text[32]; /* cut to the info field by set_msg */
            snprintf(text, sizeof text, "Replaced %ld", n);
            set_msg(app, text);
            row_to_top(app, app->ed.cursor);
            return;
        }
        if (cmd == B_REPLACE && at_match(app)) {
            if (!replace_here(app, e200_editor_begin_step(&app->ed))) return;
        }
        if (find_next(app, false))
            app->dlg.disabled[REPLACE_BUTTON] = false;
        else
            not_found(app);
        return;
    }
    case DLG_GOTO:
        if (cmd == B_GOTO) {
            copy_fitting(app->goto_text, sizeof app->goto_text, e200_dialog_text(&app->dlg, 0));
            long line = strtol(app->goto_text, NULL, 10);
            dialog_done(app);
            goto_line(app, line < 1 ? 1 : line);
            return;
        }
        dialog_done(app);
        return;
    case DLG_SIZE:
        dialog_done(app);
        if (cmd == B_OK)
            for (int i = 0; i < app->n_sizes; i++)
                if (app->dlg.checked[i]) app->font_px = app->size_px[i];
        return;
    case DLG_MARGINS:
        dialog_done(app);
        if (cmd == B_OK) {
            long v = strtol(e200_dialog_text(&app->dlg, 0), NULL, 10);
            /* Narrower than this is no use for writing. */
            app->wrap_cols = v <= 0 ? 0 : v < 20 ? 20 : v > E200_WRAP_COLUMN_MAX ? E200_WRAP_COLUMN_MAX : (int)v;
        }
        return;
    case DLG_SAVE_AS: {
        char typed[E200_DLG_TEXT_MAX];
        copy_fitting(typed, sizeof typed, e200_dialog_text(&app->dlg, 0));
        dialog_done(app);
        if (cmd == B_OK) save_as_typed(app, typed);
        return;
    }
    case DLG_OVERWRITE:
        dialog_done(app);
        if (cmd == B_YES) save_as(app, app->saveas_path);
        return;
    case DLG_SEARCH: {
        char text[E200_DLG_TEXT_MAX];
        copy_fitting(text, sizeof text, e200_dialog_text(&app->dlg, 0));
        bool cs = app->dlg.checked[1];
        dialog_done(app);
        if (cmd != B_OK || !text[0]) return;
        strcpy(app->search_text, text);
        app->search_case = cs;
        found_start(app, FOUND_TEXT, text);
        return;
    }
    default:
        dialog_done(app);
        return;
    }
}

/* Shift+F4: the last search again, in the same direction; the Find dialog
 * when there has been none. */
static void find_again(e200_app *app)
{
    if (!app->find_text[0]) {
        open_find(app);
        return;
    }
    if (!find_next(app, app->find_back)) not_found(app);
}

/* Carry out a command. Returns false when the app should exit. */
static bool run_cmd(e200_app *app, int cmd)
{
    e200_editor *ed = &app->ed;
    switch (cmd) {
    case CMD_NEW:
        browser_open(app);
        if (app->mode == E200_APP_BROWSER) {
            input_clear(app);
            app->mode = E200_APP_NEW_NAME;
        }
        break;
    case CMD_OPEN: switcher_open(app); break;
    case CMD_FILES: browser_open(app); break;
    case CMD_SAVE: save(app); break;
    case CMD_EXIT: return request_quit(app);
    case CMD_UNDO:
        if (!e200_editor_undo(ed)) set_msg(app, "No more undo");
        break;
    case CMD_REDO:
        if (!e200_editor_redo(ed)) set_msg(app, "No more redo");
        break;
    case CMD_CUT: e200_editor_cut(ed); break;
    case CMD_COPY:
        if (e200_editor_copy(ed)) set_msg(app, "Copied");
        break;
    case CMD_PASTE: check(app, e200_editor_paste(ed)); break;
    case CMD_DELETE: check(app, e200_editor_delete(ed)); break;
    case CMD_SELECT_ALL: e200_editor_select_all(ed); break;
    case CMD_PROMOTE: outline(app, true); break;
    case CMD_DEMOTE: outline(app, false); break;
    case CMD_BOLD: toggle_style(app, "**"); break;
    case CMD_UNDERLINE: toggle_style(app, "_"); break;
    case CMD_INSERT:
        switcher_open(app);
        if (app->mode == E200_APP_SWITCHER) app->insert_file = true;
        break;
    case CMD_SAVE_AS: open_save_as(app); break;
    case CMD_RECENT_1:
    case CMD_RECENT_2: go_to(app, app->recent_path[cmd - CMD_RECENT_1], false); break;
    case CMD_SIZE: open_size(app); break;
    case CMD_SHOW_ENDS: app->show_ends = !app->show_ends; break;
    case CMD_RULER: app->ruler = !app->ruler; break;
    case CMD_STATUS: app->hide_status = !app->hide_status; break;
    case CMD_MARGINS: open_margins(app); break;
    case CMD_FIND: open_find(app); break;
    case CMD_REPLACE: open_replace(app); break;
    case CMD_FIND_AGAIN: find_again(app); break;
    case CMD_GOTO: open_goto(app); break;
    case CMD_LINK: follow_link(app); break;
    case CMD_BACK: go_history(app, &app->back, &app->forward); break;
    case CMD_FORWARD: go_history(app, &app->forward, &app->back); break;
    case CMD_HEADINGS: heads_open(app); break;
    case CMD_SEARCH_NOTES: open_search_notes(app); break;
    case CMD_RESULTS:
        if (app->found_kind) found_show(app);
        else set_msg(app, "No search yet");
        break;
    case CMD_BACKLINKS: found_start(app, FOUND_LINKS, NULL); break;
    case CMD_CHECKBOX: toggle_box(app); break;
    case CMD_DICTATE: dictate(app); break;
    case CMD_READ: read_aloud(app); break;
    case CMD_CHAT:
        if (app->chat && app->chat_shown) {
            app->chat_shown = app->chat_focus = false;
        } else {
            e200_app_show_chat(app);
        }
        break;
    case CMD_CHAT_NEW:
        e200_app_show_chat(app);
        if (app->chat) e200_chatpane_new(app->chat);
        break;
    case CMD_CHAT_CONTINUE: chat_continue(app); break;
    case CMD_AI: toggle_ai(app); break;
    case CMD_JAPANESE: toggle_japanese(app); break;
    case CMD_HELP: open_help(app, NULL); break;
    case CMD_HELP_KEYS: open_help(app, "keys"); break;
    case CMD_HELP_HELP: open_help(app, "help"); break;
    case CMD_ABOUT: open_help(app, "about"); break;
    default: break;
    }
    return true;
}

static bool handle_menu(e200_app *app, const e200_key_event *ev)
{
    e200_menu_bar bar = menu_bar(app);
    int cmd = e200_menu_key(&bar, &app->menu, ev);
    if (!app->menu.open) app->mode = E200_APP_EDIT;
    return cmd ? run_cmd(app, cmd) : true;
}

/* F6 reads the marked text instead of following a link (Ctrl+Enter still
 * does), and stops the reading, whatever is marked. */
static bool f6_reads(const e200_app *app)
{
    return app->reader &&
           (e200_reader_busy(app->reader) || e200_editor_selection(&app->ed, NULL, NULL));
}

static bool handle_edit(e200_app *app, const e200_key_event *ev, const e200_edit_view *v)
{
    e200_editor *ed = &app->ed;
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0;
    bool ctrl = (ev->mods & E200_MOD_CTRL) != 0;
    bool alt = (ev->mods & E200_MOD_ALT) != 0;

    switch (ev->key) {
    case E200_KEY_QUIT:
        return request_quit(app);
    case E200_KEY_MENU:
        e200_menu_open(&app->menu);
        app->mode = E200_APP_MENU;
        break;
    case E200_KEY_F1: return run_cmd(app, CMD_HELP);
    case E200_KEY_F2: return run_cmd(app, CMD_BOLD);
    case E200_KEY_F3: return run_cmd(app, CMD_UNDERLINE);
    case E200_KEY_F4: return run_cmd(app, shift ? CMD_FIND_AGAIN : CMD_FIND);
    case E200_KEY_F5: return run_cmd(app, CMD_REPLACE);
    case E200_KEY_F6:
        if (!shift && !ctrl && !alt && f6_reads(app)) return run_cmd(app, CMD_READ);
        return run_cmd(app, shift ? CMD_BACKLINKS : CMD_LINK);
    case E200_KEY_ESC:
        if (e200_reader_busy(app->reader)) read_aloud(app);
        break;
    case E200_KEY_F7: return run_cmd(app, CMD_PROMOTE);
    case E200_KEY_F8: return run_cmd(app, CMD_DEMOTE);
    case E200_KEY_F9: return run_cmd(app, shift ? CMD_INSERT : CMD_OPEN);
    case E200_KEY_F10:
        if (ctrl) break; /* Ctrl+F10 is the host's */
        if (shift) return run_cmd(app, CMD_SAVE_AS);
        save(app);
        break;
    case E200_KEY_CHAR:
        if (ctrl) {
            switch (ev->ch) {
            case 'q': case 'Q': return request_quit(app);
            case 's': case 'S': save(app); break;
            case 'o': case 'O': return run_cmd(app, shift ? CMD_HEADINGS : CMD_OPEN);
            case 'f': case 'F':
                if (shift) return run_cmd(app, CMD_SEARCH_NOTES);
                break;
            case 'l': case 'L': return run_cmd(app, CMD_CHECKBOX);
            case 'd': case 'D': return run_cmd(app, CMD_DICTATE);
            case 'r': case 'R': return run_cmd(app, CMD_READ);
            case 'z': case 'Z':
                if (!e200_editor_undo(ed)) set_msg(app, "No more undo");
                break;
            case 'y': case 'Y':
                if (!e200_editor_redo(ed)) set_msg(app, "No more redo");
                break;
            case 'a': case 'A': e200_editor_select_all(ed); break;
            case 'c': case 'C':
                if (e200_editor_copy(ed)) set_msg(app, "Copied");
                break;
            case 'x': case 'X': e200_editor_cut(ed); break;
            case 'v': case 'V': check(app, e200_editor_paste(ed)); break;
            default: break;
            }
        } else if (alt) {
            /* Alt and a menu's letter open that menu, as on a PC. */
            e200_menu_bar bar = menu_bar(app);
            if (e200_menu_open_letter(&bar, &app->menu, ev->ch)) app->mode = E200_APP_MENU;
        } else if (ev->ch >= 0x20) {
            char enc[4];
            int n = e200_utf8_encode(ev->ch, enc);
            if (n > 0)
                check(app, app->overtype ? e200_editor_overwrite(ed, enc, (size_t)n)
                                         : e200_editor_insert(ed, enc, (size_t)n));
        }
        break;
    case E200_KEY_INSERT:
        if (!ctrl && !alt && !shift) app->overtype = !app->overtype;
        break;
    case E200_KEY_ENTER:
        if (app->overtype && !e200_editor_selection(ed, NULL, NULL)) {
            /* Memo's typeover: Enter goes to the next line, Ctrl+Enter
             * breaks this one. */
            size_t end = e200_buf_line_end(&ed->buf, ed->cursor);
            if (!ctrl && end < e200_buf_len(&ed->buf)) {
                ed->cursor = end + 1;
                ed->typing_run = false;
                ed->goal_col = -1;
            } else {
                check(app, e200_editor_insert(ed, "\n", 1));
            }
        } else if (ctrl) {
            follow_link(app);
        } else {
            check(app, e200_editor_insert(ed, "\n", 1));
        }
        break;
    case E200_KEY_TAB: check(app, e200_editor_insert(ed, "\t", 1)); break;
    case E200_KEY_BACKSPACE:
        /* In typeover it only steps back, as on Memo. */
        if (app->overtype && !e200_editor_selection(ed, NULL, NULL))
            e200_editor_move(ed, v, E200_MOVE_LEFT, false);
        else
            check(app, e200_editor_backspace(ed));
        break;
    case E200_KEY_DELETE: check(app, e200_editor_delete(ed)); break;
    case E200_KEY_LEFT:
        if (alt)
            go_history(app, &app->back, &app->forward);
        else
            e200_editor_move(ed, v, ctrl ? E200_MOVE_WORD_LEFT : E200_MOVE_LEFT, shift);
        break;
    case E200_KEY_RIGHT:
        if (alt)
            go_history(app, &app->forward, &app->back);
        else
            e200_editor_move(ed, v, ctrl ? E200_MOVE_WORD_RIGHT : E200_MOVE_RIGHT, shift);
        break;
    case E200_KEY_UP: e200_editor_move(ed, v, E200_MOVE_UP, shift); break;
    case E200_KEY_DOWN: e200_editor_move(ed, v, E200_MOVE_DOWN, shift); break;
    case E200_KEY_PAGE_UP: e200_editor_move(ed, v, E200_MOVE_PAGE_UP, shift); break;
    case E200_KEY_PAGE_DOWN: e200_editor_move(ed, v, E200_MOVE_PAGE_DOWN, shift); break;
    case E200_KEY_HOME:
        e200_editor_move(ed, v, ctrl ? E200_MOVE_DOC_START : E200_MOVE_LINE_START, shift);
        break;
    case E200_KEY_END:
        e200_editor_move(ed, v, ctrl ? E200_MOVE_DOC_END : E200_MOVE_LINE_END, shift);
        break;
    default:
        break;
    }
    return true;
}

static bool handle_key(e200_app *app, const e200_key_event *ev)
{
    if (app->mode == E200_APP_CONFIRM_QUIT) return handle_confirm_quit(app, ev);

    e200_edit_view v;
    app_view(app, &v);
    int page = v.rows > 2 ? v.rows - 2 : 1; /* list rows, less the header */

    /* Closing the window always goes through the editor's quit handling. */
    if (ev->key == E200_KEY_QUIT && app->mode != E200_APP_EDIT) {
        if (app->mode == E200_APP_SWITCHER) switcher_close(app);
        if (app->mode == E200_APP_RESULTS) results_close(app);
        app->menu.open = false;
        app->mode = E200_APP_EDIT;
    }

    app->msg[0] = '\0';
    switch (app->mode) {
    case E200_APP_CONFIRM_CREATE:
        handle_confirm_create(app, ev);
        return true;
    case E200_APP_BROWSER:
        handle_browser(app, ev, page);
        return true;
    case E200_APP_NEW_NAME:
        handle_new_name(app, ev);
        return true;
    case E200_APP_SWITCHER:
        handle_switcher(app, ev, page);
        return true;
    case E200_APP_HELP:
        handle_help(app, ev);
        return true;
    case E200_APP_MENU:
        return handle_menu(app, ev);
    case E200_APP_DIALOG:
        handle_dialog(app, ev);
        return true;
    case E200_APP_RESULTS:
        handle_results(app, ev, page);
        return true;
    default:
        return handle_edit(app, ev, &v);
    }
}

static bool handle_any_key(e200_app *app, const e200_key_event *ev);

/* ---- The conversation pane ----------------------------------------------- */

static e200_chatpane *chat_pane(e200_app *app)
{
    if (app->chat) return app->chat;
    app->chat = malloc(sizeof *app->chat);
    if (!app->chat) {
        set_msg(app, "Out of memory");
        return NULL;
    }
    e200_chatpane_init(app->chat, app->root);
    e200_chatpane_set_japanese(app->chat, app->ime.kkc);
    return app->chat;
}

void e200_app_set_chat(e200_app *app, const char *hub_url, const char *key,
                       int64_t (*unix_time)(void), void (*random)(void *, size_t))
{
    e200_chatpane *p = chat_pane(app);
    if (!p) return;
    e200_chatpane_set_hub(p, hub_url, key);
    e200_chatpane_set_env(p, unix_time, random);
}

/* The clipboard goes with the keys from one pane to the other. */
static void pass_clip(e200_editor *from, e200_editor *to)
{
    if (!from->clip) return;
    free(to->clip);
    to->clip = from->clip;
    to->clip_len = from->clip_len;
    from->clip = NULL;
    from->clip_len = 0;
}

static void chat_focus(e200_app *app, bool focus)
{
    if (!app->chat || app->chat_focus == focus) return;
    e200_editor *pane = &app->chat->question;
    if (focus) {
        pass_clip(&app->ed, pane);
        app->chat->ime.on = app->ime.on && app->chat->ime.kkc;
    } else {
        pass_clip(pane, &app->ed);
        app->ime.on = app->chat->ime.on && app->ime.kkc;
    }
    app->chat_focus = focus;
}

void e200_app_show_chat(e200_app *app)
{
    if (!chat_pane(app)) return;
    app->chat_shown = true;
    chat_focus(app, true);
}

static bool chat_busy(const e200_app *app)
{
    return app->chat && e200_chatpane_busy(app->chat);
}

/* The note and the cursor's line, relative to the vault. */
static void note_where(const e200_app *app, char *out, size_t cap)
{
    const char *rel = e200_path_inside(app->root, app->path);
    if (!rel) rel = app->path;
    while (*rel == '/') rel++;
    size_t line = 1 + e200_buf_count(&app->ed.buf, 0, app->ed.cursor, '\n');
    snprintf(out, cap, "%s:%zu", rel, line);
}

static bool note_is_chat(const e200_app *app)
{
    char head[1024];
    size_t n = e200_buf_copy(&app->ed.buf, 0, sizeof head, head);
    return e200_chatlog_detect(head, n, NULL, 0, NULL, 0);
}

/* Continue the conversation the open note holds. */
static void chat_continue(e200_app *app)
{
    if (!note_is_chat(app)) {
        set_msg(app, "Not a chat");
        return;
    }
    if (app->ed.modified && !save(app)) return;
    e200_chatpane *p = chat_pane(app);
    char why[48];
    if (!p) return;
    if (!e200_chatpane_continue(p, app->path, why, sizeof why)) {
        set_msg(app, "Cannot read it");
        return;
    }
    app->chat_saves = p->saves;
    e200_app_show_chat(app);
}

static bool chat_tick(e200_app *app, uint64_t now_ms, bool online)
{
    if (!app->chat) return false;
    bool redraw = e200_chatpane_tick(app->chat, now_ms, online);
    /* The conversation saved over the note on screen (it was continued
     * from it): read the note again, if nothing in it is unsaved. */
    if (app->chat->saves != app->chat_saves) {
        app->chat_saves = app->chat->saves;
        if (strcmp(e200_chatpane_path(app->chat), app->path) == 0 && !app->ed.modified) {
            char path[E200_PATH_MAX];
            strcpy(path, app->path);
            size_t cursor = app->ed.cursor;
            load_document(app, path, false, cursor);
            redraw = true;
        }
    }
    return redraw;
}

static bool blank_line(const e200_buf *b, size_t ls)
{
    size_t le = e200_buf_line_end(b, ls);
    for (size_t i = ls; i < le; i++) {
        char c = e200_buf_at(b, i);
        if (c != ' ' && c != '\t' && c != '\r') return false;
    }
    return true;
}

/* The marked text, or the paragraph under the cursor, without the line
 * ends after it. False, with a message, if there is nothing. */
static bool marked_or_paragraph(e200_app *app, size_t *pfrom, size_t *pto)
{
    const e200_editor *ed = &app->ed;
    const e200_buf *b = &ed->buf;
    size_t from, to;
    if (!e200_editor_selection(ed, &from, &to)) {
        from = e200_buf_line_start(b, ed->cursor);
        if (blank_line(b, from)) {
            set_msg(app, "Nothing marked");
            return false;
        }
        while (from > 0) {
            size_t prev = e200_buf_line_start(b, from - 1);
            if (blank_line(b, prev)) break;
            from = prev;
        }
        to = e200_buf_line_end(b, ed->cursor);
        while (to < e200_buf_len(b) && !blank_line(b, to + 1)) to = e200_buf_line_end(b, to + 1);
    }
    while (to > from && (e200_buf_at(b, to - 1) == '\n' || e200_buf_at(b, to - 1) == '\r')) to--;
    if (to == from) {
        set_msg(app, "Nothing marked");
        return false;
    }
    *pfrom = from;
    *pto = to;
    return true;
}

/* Ctrl+F2 in the note: the marked text, or the paragraph under the cursor,
 * goes to the question as a quote, and the keys go with it. */
static void note_to_chat(e200_app *app)
{
    e200_editor *ed = &app->ed;
    const e200_buf *b = &ed->buf;
    size_t from, to;
    if (!marked_or_paragraph(app, &from, &to)) return;
    char *text = malloc(to - from);
    e200_chatpane *p = chat_pane(app);
    if (!text || !p) {
        free(text);
        set_msg(app, "Out of memory");
        return;
    }
    e200_buf_copy(b, from, to - from, text);
    const char *rel = e200_path_inside(app->root, app->path);
    if (!rel) rel = app->path;
    while (*rel == '/') rel++;
    int line = (int)(1 + e200_buf_count(b, 0, from, '\n'));
    bool ok = e200_chatpane_quote(p, rel, line, text, to - from);
    free(text);
    if (!ok) {
        set_msg(app, p->msg);
        return;
    }
    ed->selecting = false;
    e200_app_show_chat(app);
}

/* Ctrl+F2 in the conversation: the marked text, or the answer under the
 * cursor, goes into the note at its cursor or over its selection, as one
 * step that Ctrl+Z takes back; the keys go with it. */
static void chat_to_note(e200_app *app)
{
    size_t n;
    char *text = e200_chatpane_take(app->chat, &n);
    if (!text) return; /* the pane says why */
    e200_editor *ed = &app->ed;
    unsigned step = e200_editor_begin_step(ed);
    size_t at = ed->cursor, from, to;
    bool ok = true;
    if (e200_editor_selection(ed, &from, &to)) {
        ok = e200_editor_delete_at(ed, step, from, to - from);
        at = from;
    }
    ok = ok && e200_editor_insert_at(ed, step, at, text, n);
    free(text);
    ed->cursor = ok ? at + n : at;
    ed->selecting = false;
    ed->goal_col = -1;
    chat_focus(app, false);
    set_msg(app, ok ? "Inserted" : "Out of memory");
}

/* Keys for the conversation: Ctrl+F7 between the panes, and while the pane
 * has the keys, all but those Notes keeps (the menus, help, closing and
 * saving the note). True if the key was dealt with. */
static bool chat_key(e200_app *app, const e200_key_event *ev)
{
    bool ctrl = (ev->mods & E200_MOD_CTRL) != 0;
    bool alt = (ev->mods & E200_MOD_ALT) != 0;
    if (ev->key == E200_KEY_F7 && ctrl && !alt) {
        app->msg[0] = '\0';
        if (!app->chat || !app->chat_shown)
            e200_app_show_chat(app);
        else
            chat_focus(app, !app->chat_focus);
        return true;
    }
    if (ev->key == E200_KEY_F2 && ctrl && !alt) {
        app->msg[0] = '\0';
        if (app->chat && app->chat_shown && app->chat_focus)
            chat_to_note(app);
        else
            note_to_chat(app);
        return true;
    }
    if (!app->chat || !app->chat_shown || !app->chat_focus) return false;
    if (ev->key == E200_KEY_QUIT || ev->key == E200_KEY_MENU) return false;
    if (ev->key == E200_KEY_F1 && !ctrl && !alt) {
        open_help(app, "conversation");
        return true;
    }
    if (alt && ev->key == E200_KEY_CHAR && !e200_chatpane_composing(app->chat)) return false;
    if (ctrl && ev->key == E200_KEY_CHAR &&
        (ev->ch == 'q' || ev->ch == 'Q' || ev->ch == 's' || ev->ch == 'S' || ev->ch == 'o' ||
         ev->ch == 'O'))
        return false;
    app->msg[0] = '\0';
    char where[E200_PATH_MAX + 16];
    note_where(app, where, sizeof where);
    if (e200_chatpane_key(app->chat, ev, where) == E200_CHATPANE_KEY_LEAVE) chat_focus(app, false);
    return true;
}

bool e200_app_handle_key(e200_app *app, const e200_key_event *ev)
{
    bool stay = handle_any_key(app, ev);
    /* A conversion that was settled or dropped has been asked about for
     * the last time; the same kana typed later is asked about again. */
    if (!app->conv_busy && !e200_ime_active(&app->ime)) app->conv_kana_len = 0;
    return stay;
}

static bool handle_any_key(e200_app *app, const e200_key_event *ev)
{
    if (app->mode == E200_APP_EDIT && chat_key(app, ev)) return true;
    app->ai_touched = true;
    unsigned long edits = app->ed.edits;
    bool typing = app->mode == E200_APP_EDIT || app->mode == E200_APP_NEW_NAME ||
                  app->mode == E200_APP_SWITCHER ||
                  (app->mode == E200_APP_DIALOG && e200_dialog_typing(&app->dlg));
    if (typing && !app->ime.kkc && e200_ime_is_toggle(ev)) {
        ai_reset(app);
        set_msg(app, "No kana input");
        return true;
    }
    if (app->mode == E200_APP_EDIT && !e200_ime_active(&app->ime) && ghost_key(app, ev))
        return true;

    /* Any other key withdraws the suggestion. A new one is asked for after
     * a pause, and only if this key changed the text. */
    ai_reset(app);

    /* The input method sees a key before the app does. It may use it up,
     * hand back text to insert, or both. */
    if (typing && app->ime.kkc) {
        const e200_font *cf;
        int ccols;
        cand_view(app, &cf, &ccols);
        bool was_on = app->ime.on;
        bool used = e200_cand_key(&app->ime, ev, cf, ccols) || e200_ime_key(&app->ime, ev);
        ime_deliver(app);
        if (used) {
            app->msg[0] = '\0';
            if (app->ime.on && !was_on && !e200_kkc_has_dict(app->ime.kkc))
                set_msg(app, "Kana only");
            app->ai_armed = app->ai_on && app->mode == E200_APP_EDIT && app->ed.edits > edits;
            return true;
        }
    }
    bool stay = handle_key(app, ev);
    app->ai_armed = app->ai_on && app->mode == E200_APP_EDIT && app->ed.edits > edits;
    return stay;
}

/* ---- Drawing ------------------------------------------------------------ */

/* Shown in the info field while Japanese input is on. */
#define KANA_MARK "\xE3\x81\x82" /* あ */

/* The function keys while text is being composed. */
static const char *const ime_keys[E200_KEYBAR_MAX_KEYS] = {
    "", "", "", "", "", "\xE3\x81\x8B\xE3\x81\xAA" /* かな */,
    "\xE3\x82\xAB\xE3\x83\x8A" /* カナ */, "", "", "",
};

/* The function keys while a question waits: F10 is Yes and F9 Cancel, as in
 * the HP 200LX's dialogs. */
static const char *const quit_keys[E200_KEYBAR_MAX_KEYS] = {
    "", "", "Yes", "", "", "No", "", "", "Cancel", "OK",
};
static const char *const yes_no_keys[E200_KEYBAR_MAX_KEYS] = {
    "", "", "", "", "", "", "", "", "No", "Yes",
};
static const char *const overwrite_keys[E200_KEYBAR_MAX_KEYS] = {
    "", "", "Yes", "", "", "No", "", "", "", "",
};

/* Draw n bytes of text. Returns the number of cells used. */
static int put_span(const e200_grid *g, int col, int row, const char *text, size_t n,
                    int max_cells, unsigned attrs)
{
    char buf[E200_IME_TEXT_MAX + 1];
    if (n == 0 || max_cells <= 0) return 0;
    if (n > sizeof buf - 1) n = sizeof buf - 1;
    memcpy(buf, text, n);
    buf[n] = '\0';
    return e200_grid_put(g, col, row, buf, max_cells, attrs);
}

/* A sentence from the language model, on the candidates' row while the
 * list is not showing: Tab puts it in place of the phrases. */
static void draw_offer(const e200_app *app, const e200_grid *g, int col, int row, int cols)
{
    const char *text = e200_ime_offer_text(&app->ime);
    if (!text || e200_ime_candidates(&app->ime, NULL) > 0) return;
    e200_grid_fill(g, col, row, cols, 1, E200_ATTR_INVERSE);
    int x = e200_grid_put(g, col, row, "Tab ", cols, E200_ATTR_INVERSE);
    e200_grid_put(g, col + x, row, text, cols - x - 1, E200_ATTR_NORMAL);
}

/* The row of the window that the cursor is on, or -1. */
static int cursor_row(const e200_editor *ed, const e200_edit_view *v)
{
    size_t len = e200_buf_len(&ed->buf);
    e200_row r;
    e200_editor_row_from(ed, v, ed->top <= len ? ed->top : len, &r);
    for (int y = 0; y < v->rows; y++) {
        if (ed->cursor >= r.start && (r.next == E200_NO_ROW || ed->cursor < r.next)) return y;
        if (r.next == E200_NO_ROW) break;
        e200_editor_row_from(ed, v, r.next, &r);
    }
    return -1;
}

/* Memo's ruler: a dot a cell, a digit every ten (1 for 10, 2 for 20...),
 * a colon every five, and the right margin marked with ']' when the text
 * is narrower than the window. */
static void draw_ruler(const e200_grid *g, int col, int cols, int row, int text_cols)
{
    char line[E200_RULER_MAX + 1];
    int n = cols < E200_RULER_MAX ? cols : E200_RULER_MAX;
    for (int c = 1; c <= n; c++)
        line[c - 1] = (char)(c % 10 == 0 ? '0' + (c / 10) % 10 : c % 5 == 0 ? ':' : '.');
    if (text_cols < n) line[text_cols] = ']';
    line[n] = '\0';
    e200_grid_put(g, col, row, line, n, E200_ATTR_NORMAL);
    e200_rect r = e200_grid_rect(g, col, row, n, 1);
    e200_fb_hline(g->fb, r.x, r.y + r.h - 1, r.w, E200_BLACK);
}

/* The title of a server's note, host:/path, cut at the front of the
 * path rather than at its end when the status row is too narrow, so that
 * the note's own name shows: "box:.../notes/a.md". */
static void copy_title(const e200_app *app, const e200_grid *g, const char *info,
                       const char *rmark, char *out, size_t cap)
{
    char host[64], rpath[E200_PATH_MAX];
    if (!e200_rnote_parse(app->root, app->path, host, sizeof host, rpath, sizeof rpath)) return;
    const char *mod = app->ed.modified ? " *" : "";
    /* What e200_status_draw leaves the title (layout.c). */
    int icons = e200_indicator_cells();
    int room = g->cols - (icons + 2 <= g->cols / 2 ? icons + 1 : 0) - 3 -
               e200_text_cells(g->font, info);
    const char *tail = rpath;
    char buf[E200_PATH_MAX + 96];
    for (;;) {
        snprintf(buf, sizeof buf, "%s%s:%s%s%s", rmark, host, tail == rpath ? "" : "...", tail,
                 mod);
        if (e200_text_cells(g->font, buf) <= room) break;
        const char *next = strchr(tail + 1, '/');
        if (!next) {
            /* Not even host:.../name: the name alone, as for a note on the
             * card, rather than a name cut at its end. */
            snprintf(buf, sizeof buf, "%s%s%s", rmark, tail + 1, mod);
            break;
        }
        tail = next;
    }
    copy_fitting(out, cap, buf);
}

static void render_editor(e200_app *app, const e200_grid *g, const e200_layout *l)
{
    const text_area ta = text_area_of(app, g, l);
    const e200_region text = ta.r;
    e200_edit_view v = {ta.g.font, text.cols, text.rows};
    e200_editor *ed = &app->ed;
    ed->show_ends = app->show_ends;
    /* The conversation: beside the note, or in its place on a narrow
     * screen while it has the keys. */
    bool split = chat_split(app, l);
    bool pane_keys = app->chat && app->chat_shown && app->chat_focus;
    bool pane_only = pane_keys && !split;
    ed->no_cursor = pane_keys;

    /* Text being composed is put into the buffer for the length of the
     * draw, like a suggestion, so that it wraps as it will once settled.
     * The cursor is drawn after it. */
    char pre[E200_IME_TEXT_MAX];
    size_t focus_from, focus_to;
    /* In a dialog's field the text being composed is the dialog's. */
    size_t pre_len = app->mode == E200_APP_DIALOG || pane_keys
                         ? 0
                         : e200_ime_preedit(&app->ime, pre, sizeof pre, &focus_from, &focus_to);
    size_t cursor = ed->cursor;
    bool selecting = ed->selecting;
    bool composing = pre_len > 0 && e200_buf_insert(&ed->buf, cursor, pre, pre_len);
    if (composing) {
        ed->pre_from = cursor;
        ed->pre_to = cursor + pre_len;
        ed->pre_focus_from = cursor + focus_from;
        ed->pre_focus_to = cursor + focus_to;
        ed->cursor = cursor + pre_len;
        ed->selecting = false;
    }

    /* A suggestion is put into the text for the length of the draw, so that
     * it wraps and is styled exactly as it will be once accepted. */
    bool ghost = !composing && !pane_keys && app->ghost_len > 0 &&
                 e200_buf_insert(&ed->buf, ed->cursor, app->ghost, app->ghost_len);
    ed->ghost_len = ghost ? app->ghost_len : 0;
    e200_editor_scroll_to_cursor(ed, &v);
    /* The frame was cleared by e200_app_render, so the content needs no fill. */
    if (!pane_only) {
        ed->rows = &app->rows;
        e200_editor_draw(ed, &ta.g, text);
        ed->rows = NULL;
        if (ta.ruler >= 0) {
            /* Across the content, or the text's own grid. */
            bool own = ta.g.font != g->font;
            draw_ruler(&ta.g, own ? 0 : l->content.col, own ? ta.g.cols : l->content.cols,
                       ta.ruler, text.cols);
        }
    }
    if (ghost) e200_buf_delete(&ed->buf, ed->cursor, app->ghost_len);
    ed->ghost_len = 0;

    if (composing) {
        /* The candidates go on the row below the cursor, or above it at
         * the bottom of the window: rows of the interface's grid, which
         * in a larger font for the text are found by their pixels. */
        int crow = cursor_row(ed, &v);
        if (crow >= 0) {
            int th = ta.g.font->cell_h, uh = g->font->cell_h;
            int top = ta.g.origin_y + (text.row + crow) * th - g->origin_y;
            int end = ta.g.origin_y + (text.row + text.rows) * th - g->origin_y;
            int below = (top + th + uh - 1) / uh;
            int row = (below + 1) * uh <= end ? below : top / uh - 1;
            int ccol, ccols;
            cand_span(g, l, &ta, &ccol, &ccols);
            if (row >= l->content.row) {
                if (ta.g.font != g->font) {
                    /* The rows of text it covers part of are blanked
                     * whole under it, so that no glyph shows cut. */
                    e200_rect cr = e200_grid_rect(g, ccol, row, ccols, 1);
                    int y0 = ta.g.origin_y + text.row * th;
                    int a = (cr.y - y0) / th, b = (cr.y + cr.h - 1 - y0) / th;
                    if (a < 0) a = 0;
                    if (b > text.rows - 1) b = text.rows - 1;
                    if (cr.y >= y0 && a <= b)
                        e200_fb_fill_rect(g->fb,
                                          (e200_rect){cr.x, (int16_t)(y0 + a * th), cr.w,
                                                      (int16_t)((b - a + 1) * th)},
                                          E200_WHITE);
                }
                e200_cand_draw(&app->ime, g, ccol, row, ccols);
                draw_offer(app, g, ccol, row, ccols);
            }
        }
        e200_buf_delete(&ed->buf, cursor, pre_len);
        ed->cursor = cursor;
        ed->selecting = selecting;
        ed->pre_from = ed->pre_to = ed->pre_focus_from = ed->pre_focus_to = 0;
    }

    if (split || pane_only) {
        e200_region cr = chat_region(app, l);
        e200_chatpane_draw(app->chat, g, cr, pane_keys);
        if (split) {
            e200_rect sep = e200_grid_rect(g, cr.col - 1, cr.row, 1, cr.rows);
            e200_fb_vline(g->fb, (int16_t)(sep.x + sep.w / 2), sep.y, sep.h, E200_BLACK);
        }
    }

    /* The title is hidden on short screens, so the info field carries the
     * modified mark there. */
    char title[80], info[40];
    const char *kana = app->ime.on ? KANA_MARK " " : "";
    /* A server's note: an arrow while its changes wait to be sent, an
     * exclamation mark once they went beside it as a conflict copy. */
    const char *rmark = !app->is_copy                         ? ""
                        : app->remote_seen == E200_RNOTE_UNSENT ? "\xE2\x86\x91"
                        : app->remote_seen == E200_RNOTE_CONFLICT ? "!"
                                                                : "";
    snprintf(title, sizeof title, "%s%s%s", rmark, app->name, app->ed.modified ? " *" : "");
    if (app->msg[0]) {
        snprintf(info, sizeof info, "%s", app->msg);
    } else {
        size_t line;
        int col;
        e200_editor_position(&app->ed, ta.g.font, &line, &col);
        /* Memo's REPLACE while typing replaces; insert, the usual, shows
         * nothing. */
        if (l->status.rows > 0)
            snprintf(info, sizeof info, "%s%sLn %lu Col %d", kana,
                     app->overtype ? "REPLACE " : "", (unsigned long)line, col);
        else
            snprintf(info, sizeof info, "%s%s%s%sL%lu C%d", rmark, kana, app->overtype ? "R" : "",
                     app->ed.modified ? "*" : "", (unsigned long)line, col);
    }
    if (app->is_copy && l->status.rows > 0) copy_title(app, g, info, rmark, title, sizeof title);
    if (pane_keys) {
        const char *ctitle = app->chat->log ? e200_chatlog_title(app->chat->log) : "";
        snprintf(title, sizeof title, "%s", ctitle[0] ? ctitle : "Conversation");
        snprintf(info, sizeof info, "%s%s", app->chat->ime.on ? KANA_MARK " " : "",
                 app->msg[0] ? app->msg : e200_chatpane_status(app->chat));
    }
    e200_status_draw(g, l, title, info);

    static const char *const labels[E200_KEYBAR_MAX_KEYS] = {
        "Help", "Bold", "Underln", "Find", "Fnd&Rep", "Link", "Promote", "Demote", "Open", "Save",
    };
    static const char *const menu_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "OK",
    };
    static const char *const find_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "Prev", "Next", "", "", "", "", "Cancel", "OK",
    };
    static const char *const replace_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "FindNxt", "Replace", "Rep All", "", "", "Cancel", "",
    };
    static const char *const ok_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "", "OK",
    };
    const char *note_keys[E200_KEYBAR_MAX_KEYS];
    memcpy(note_keys, labels, sizeof note_keys);
    if (f6_reads(app)) note_keys[5] = e200_reader_busy(app->reader) ? "Stop" : "Read";
    const char *const *keys = note_keys;
    if (app->mode == E200_APP_MENU) keys = menu_keys;
    else if (app->mode == E200_APP_DIALOG)
        keys = app->dlg_kind == DLG_FIND        ? find_keys
               : app->dlg_kind == DLG_REPLACE   ? replace_keys
               : app->dlg_kind == DLG_OVERWRITE ? overwrite_keys
               : app->dlg_kind == DLG_NOT_FOUND ? ok_keys
                                                : menu_keys;
    if (app->mode == E200_APP_CONFIRM_QUIT) keys = quit_keys;
    else if (app->mode == E200_APP_CONFIRM_CREATE) keys = yes_no_keys;
    else if (composing) keys = ime_keys;
    static const char *const chat_keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "", "", "", "", "", "", "", "", "Send",
    };
    static const char *const chat_busy_keys[E200_KEYBAR_MAX_KEYS] = {
        "Help", "", "", "", "", "", "", "", "Stop", "Send",
    };
    if (pane_keys && app->mode == E200_APP_EDIT)
        keys = e200_chatpane_composing(app->chat) ? ime_keys
               : e200_chatpane_busy(app->chat)    ? chat_busy_keys
                                                  : chat_keys;
    e200_keybar_draw(g, l, keys);
    if (app->mode == E200_APP_MENU) {
        e200_menu_bar bar = menu_bar(app);
        e200_menu_draw(&bar, &app->menu, g, 0, l->keys.rows ? l->keys.row : g->rows);
    }
    if (app->mode == E200_APP_CONFIRM_QUIT) e200_dialog_draw(&app->dlg, g, l, NULL, NULL);
    if (app->mode == E200_APP_DIALOG) {
        /* Text being composed in a field shows there, its candidates on a
         * row the box leaves free. */
        char dpre[E200_IME_TEXT_MAX + 1];
        size_t ff, ft;
        size_t dn = e200_ime_preedit(&app->ime, dpre, sizeof dpre - 1, &ff, &ft);
        dpre[dn] = '\0';
        int free_row = l->content.row;
        e200_dialog_draw(&app->dlg, g, l, dpre, &free_row);
        if (dn > 0) e200_cand_draw(&app->ime, g, l->content.col, free_row, l->content.cols);
    }
}

/* A header row with an optional text field, then a scrolling list. */
static void render_list(e200_app *app, const e200_grid *g, const e200_layout *l,
                        const char *title, const char *prompt, const char *field,
                        size_t count, const char *const *labels)
{
    const e200_region c = l->content;
    e200_grid_fill(g, c.col, c.row, c.cols, c.rows, E200_ATTR_NORMAL);

    int used = e200_grid_put(g, c.col, c.row, prompt, c.cols, E200_ATTR_BOLD);
    bool composing = false;
    if (field) {
        /* The field is followed by the text being composed, underlined,
         * with the phrase in focus inverse. */
        char pre[E200_IME_TEXT_MAX + 1];
        size_t focus_from, focus_to;
        size_t pre_len = e200_ime_preedit(&app->ime, pre, sizeof pre - 1, &focus_from, &focus_to);
        pre[pre_len] = '\0';
        composing = pre_len > 0;

        /* Show the tail of the two when they are longer than the row. */
        int avail = c.cols - used - 1;
        const char *p = field, *end = field + strlen(field);
        const char *q = pre, *q_end = pre + pre_len;
        int total = e200_text_cells(g->font, field) + e200_text_cells(g->font, pre);
        while (total > avail && p < end) {
            uint32_t cp = e200_utf8_next(&p, end);
            total -= e200_font_cells(g->font, cp);
        }
        while (total > avail && q < q_end) {
            uint32_t cp = e200_utf8_next(&q, q_end);
            total -= e200_font_cells(g->font, cp);
        }
        if (avail > 0) used += e200_grid_put(g, c.col + used, c.row, p, avail, E200_ATTR_NORMAL);
        const char *cuts[4] = {q, pre + focus_from, pre + focus_to, q_end};
        for (int i = 0; i < 3; i++) {
            const char *from = cuts[i] > q ? cuts[i] : q;
            if (cuts[i + 1] <= from) continue;
            used += put_span(g, c.col + used, c.row, from, (size_t)(cuts[i + 1] - from),
                             c.cols - used - 1,
                             i == 1 ? E200_ATTR_INVERSE : E200_ATTR_UNDERLINE);
        }
        if (used < c.cols) e200_grid_put(g, c.col + used, c.row, " ", 1, E200_ATTR_INVERSE);
    }

    size_t rows = c.rows > 1 ? (size_t)c.rows - 1 : 0;
    if (app->sel >= count) app->sel = count ? count - 1 : 0;
    if (app->sel < app->scroll) app->scroll = app->sel;
    if (rows > 0 && app->sel >= app->scroll + rows) app->scroll = app->sel - rows + 1;

    for (size_t i = 0; i < rows && app->scroll + i < count; i++) {
        size_t item = app->scroll + i;
        char text[E200_PATH_MAX + 2];
        if (app->mode == E200_APP_SWITCHER) {
            snprintf(text, sizeof text, "%s", app->index.paths[app->matches[item]]);
        } else {
            const e200_dir_entry *entry = &app->list.items[item];
            snprintf(text, sizeof text, "%s%s", entry->name, entry->is_dir ? "/" : "");
        }
        unsigned attrs = item == app->sel ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        int row = c.row + 1 + (int)i;
        e200_grid_fill(g, c.col, row, c.cols, 1, attrs);
        e200_grid_put(g, c.col + 1, row, text, c.cols - 2, attrs);
    }
    if (count == 0 && rows > 0)
        e200_grid_put(g, c.col + 1, c.row + 1, "(nothing here)", c.cols - 2, E200_ATTR_NORMAL);

    /* The candidates take the last row of the list. */
    if (composing && c.rows > 1) e200_cand_draw(&app->ime, g, c.col, c.row + c.rows - 1, c.cols);

    char info[40];
    if (app->msg[0])
        snprintf(info, sizeof info, "%s", app->msg);
    else
        snprintf(info, sizeof info, "%s%lu/%lu", (field && app->ime.on) ? KANA_MARK " " : "",
                 (unsigned long)(count ? app->sel + 1 : 0), (unsigned long)count);
    e200_status_draw(g, l, title, info);
    if (app->mode == E200_APP_CONFIRM_CREATE) labels = yes_no_keys;
    else if (composing) labels = ime_keys;
    e200_keybar_draw(g, l, labels);
}

/* A row's text with the bytes [mark, mark + n) underlined. Returns the
 * cells used. */
static int put_marked(const e200_grid *g, int col, int row, const char *text, size_t mark,
                      size_t n, int max_cells, unsigned attrs)
{
    size_t len = strlen(text);
    if (mark > len) mark = len;
    if (n > len - mark) n = len - mark;
    int used = put_span(g, col, row, text, mark, max_cells, attrs);
    used += put_span(g, col + used, row, text + mark, n, max_cells - used,
                     attrs | E200_ATTR_UNDERLINE);
    used += put_span(g, col + used, row, text + mark + n, len - mark - n, max_cells - used,
                     attrs);
    return used;
}

/* The list of places: the notes found (each note's row bold, its lines
 * under it with the match underlined), the backlinks, or the headings. */
static void render_results(e200_app *app, const e200_grid *g, const e200_layout *l)
{
    const e200_region c = l->content;
    const e200_ns *ns = app->showing_heads ? &app->heads : &app->found;
    bool running = !app->showing_heads && !ns->done;
    e200_grid_fill(g, c.col, c.row, c.cols, c.rows, E200_ATTR_NORMAL);

    char prompt[E200_PATH_MAX + 32];
    const char *title;
    if (app->showing_heads) {
        title = "Headings";
        snprintf(prompt, sizeof prompt, "Headings: %s", app->name);
    } else if (app->found_kind == FOUND_LINKS) {
        title = "Backlinks";
        snprintf(prompt, sizeof prompt, "Links to: %s", app->found_what);
    } else {
        title = "Search notes";
        snprintf(prompt, sizeof prompt, "Notes with: %s", app->found_what);
    }
    e200_grid_put(g, c.col, c.row, prompt, c.cols, E200_ATTR_BOLD);

    size_t count = ns->count;
    size_t rows = c.rows > 1 ? (size_t)c.rows - 1 : 0;
    if (app->sel >= count) app->sel = count ? count - 1 : 0;
    if (app->sel < app->scroll) app->scroll = app->sel;
    if (rows > 0 && app->sel >= app->scroll + rows) app->scroll = app->sel - rows + 1;
    for (size_t i = 0; i < rows && app->scroll + i < count; i++) {
        size_t item = app->scroll + i;
        const e200_ns_row *r = &ns->rows[item];
        unsigned attrs = item == app->sel ? E200_ATTR_INVERSE : E200_ATTR_NORMAL;
        int row = c.row + 1 + (int)i;
        e200_grid_fill(g, c.col, row, c.cols, 1, attrs);
        if (app->showing_heads)
            e200_grid_put(g, c.col + 1, row, r->text, c.cols - 2, attrs);
        else if (r->line == 0)
            e200_grid_put(g, c.col + 1, row, r->text, c.cols - 2, attrs | E200_ATTR_BOLD);
        else
            put_marked(g, c.col + 3, row, r->text, r->mark, r->len, c.cols - 4, attrs);
    }
    if (count == 0 && rows > 0 && !running)
        e200_grid_put(g, c.col + 1, c.row + 1,
                      app->found_kind == FOUND_LINKS ? "(no note links here)" : "(not found)",
                      c.cols - 2, E200_ATTR_NORMAL);

    char info[40];
    if (app->msg[0])
        snprintf(info, sizeof info, "%s", app->msg);
    else if (running)
        snprintf(info, sizeof info, "Searching");
    else if (app->showing_heads)
        snprintf(info, sizeof info, "%lu/%lu", (unsigned long)(app->sel + 1), (unsigned long)count);
    else
        snprintf(info, sizeof info, "%lu%s found", (unsigned long)ns->hits,
                 ns->truncated ? "+" : "");
    e200_status_draw(g, l, title, info);
    static const char *const keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Close", "Go",
    };
    static const char *const stop_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Stop", "Go",
    };
    e200_keybar_draw(g, l, running ? stop_keys : keys);
}

void e200_app_render(e200_app *app, e200_fb *fb)
{
    const e200_font *font = ui_font(app);
    e200_fb_clear(fb);

    e200_grid g;
    e200_layout l;
    if (e200_grid_init(&g, fb, font) != 0) return;
    if (!app_layout(app, &g, &l)) {
        e200_grid_put(&g, 0, 0, "Screen too small", -1, E200_ATTR_NORMAL);
        return;
    }

    static const char *const browser_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "New", "", "", "", "", "Up", "", "Close", "Open",
    };
    static const char *const new_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Cancel", "OK",
    };
    static const char *const switcher_keys[E200_KEYBAR_MAX_KEYS] = {
        "", "", "", "", "", "", "", "", "Close", "Open",
    };

    /* A question asked from the new-note field stays on that screen. */
    e200_app_mode screen = app->mode;
    if (screen == E200_APP_CONFIRM_CREATE) screen = app->resume;

    char prompt[E200_PATH_MAX + 16];
    switch (screen) {
    case E200_APP_BROWSER: {
        const char *rel = strcmp(app->dir, app->root) == 0
                              ? ""
                              : e200_path_inside(app->root, app->dir);
        snprintf(prompt, sizeof prompt, "Files: /%s", rel ? rel : "");
        render_list(app, &g, &l, "Files", prompt, NULL, app->list.count, browser_keys);
        break;
    }
    case E200_APP_NEW_NAME:
        render_list(app, &g, &l, "New note", "New note: ", app->input, app->list.count,
                    new_keys);
        break;
    case E200_APP_SWITCHER:
        if (app->insert_file)
            render_list(app, &g, &l, "Insert note", "Insert: ", app->input, app->match_count,
                        switcher_keys);
        else
            render_list(app, &g, &l, "Open note", "Open: ", app->input, app->match_count,
                        switcher_keys);
        break;
    case E200_APP_HELP:
        e200_help_draw(&app->help, &g, &l);
        break;
    case E200_APP_RESULTS:
        render_results(app, &g, &l);
        break;
    default:
        render_editor(app, &g, &l);
        break;
    }
}
