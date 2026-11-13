#include "e200/app.h"

#include <stdio.h>
#include <string.h>

#include "e200/grid.h"
#include "e200/layout.h"
#include "e200/utf8.h"

static void set_msg(e200_app *app, const char *text)
{
    size_t n = strlen(text);
    if (n >= sizeof app->msg) n = sizeof app->msg - 1;
    memcpy(app->msg, text, n);
    app->msg[n] = '\0';
}

static const e200_font *app_font(const e200_app *app)
{
    const e200_font *f = e200_font_by_px(app->font_px);
    return f ? f : &e200_font_shinonome16;
}

/* Work out the text window for the current panel and font. Returns false if
 * the screen is too small for the layout. */
static bool app_view(const e200_app *app, e200_edit_view *v)
{
    const e200_font *font = app_font(app);
    /* e200_layout_compute reads only the grid's size. */
    e200_grid g = {0};
    g.font = font;
    g.cols = (uint16_t)(app->profile.width / font->cell_w);
    g.rows = (uint16_t)(app->profile.height / font->cell_h);
    e200_layout l;
    bool ok = e200_layout_compute(&g, &l);
    v->font = font;
    v->cols = ok ? l.content.cols : E200_GRID_MIN_COLS;
    v->rows = ok ? l.content.rows : 1;
    return ok;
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

bool e200_app_open(e200_app *app, const e200_display_profile *profile, const char *path)
{
    memset(app, 0, sizeof *app);
    e200_editor_init(&app->ed);
    app->profile = *profile;
    app->font_px = e200_font_by_px(profile->default_font_px) ? profile->default_font_px : 16;
    app->mode = E200_APP_EDIT;

    if (!path || strlen(path) >= sizeof app->path) {
        set_msg(app, "Bad path");
        return false;
    }
    strcpy(app->path, path);
    copy_fitting(app->name, sizeof app->name, base_name(path));

    switch (e200_editor_load(&app->ed, app->path)) {
    case E200_BUF_OK: return true;
    case E200_BUF_NOT_FOUND:
        set_msg(app, "New file");
        return true;
    case E200_BUF_TOO_LARGE: set_msg(app, "File too large"); break;
    case E200_BUF_NO_MEMORY: set_msg(app, "Out of memory"); break;
    default: set_msg(app, "Cannot read"); break;
    }
    e200_editor_free(&app->ed);
    return false;
}

void e200_app_close(e200_app *app)
{
    e200_editor_free(&app->ed);
}

static bool save(e200_app *app)
{
    if (e200_editor_save(&app->ed, app->path) == E200_BUF_OK) {
        set_msg(app, "Saved");
        return true;
    }
    set_msg(app, "Save failed");
    return false;
}

/* Returns false when the app should exit now. */
static bool request_quit(e200_app *app)
{
    if (!app->ed.modified) return false;
    app->mode = E200_APP_CONFIRM_QUIT;
    set_msg(app, "Save? Y/N/Esc");
    return true;
}

static bool handle_confirm(e200_app *app, const e200_key_event *ev)
{
    if (ev->key == E200_KEY_CHAR && (ev->ch == 'y' || ev->ch == 'Y')) {
        if (save(app)) return false;
        app->mode = E200_APP_EDIT; /* stay, with "Save failed" showing */
        return true;
    }
    if (ev->key == E200_KEY_CHAR && (ev->ch == 'n' || ev->ch == 'N')) return false;
    if (ev->key == E200_KEY_ESC) {
        app->mode = E200_APP_EDIT;
        app->msg[0] = '\0';
        return true;
    }
    set_msg(app, "Save? Y/N/Esc"); /* any other key: keep asking */
    return true;
}

static void check(e200_app *app, bool ok)
{
    if (!ok) set_msg(app, "Out of memory");
}

bool e200_app_handle_key(e200_app *app, const e200_key_event *ev)
{
    if (app->mode == E200_APP_CONFIRM_QUIT) return handle_confirm(app, ev);

    app->msg[0] = '\0';
    e200_editor *ed = &app->ed;
    e200_edit_view v;
    app_view(app, &v);
    bool shift = (ev->mods & E200_MOD_SHIFT) != 0;
    bool ctrl = (ev->mods & E200_MOD_CTRL) != 0;

    switch (ev->key) {
    case E200_KEY_QUIT:
    case E200_KEY_F8:
        return request_quit(app);
    case E200_KEY_F2:
        save(app);
        break;
    case E200_KEY_F3:
        app->font_px = app->font_px == 16 ? 14 : app->font_px == 14 ? 12 : 16;
        break;
    case E200_KEY_CHAR:
        if (ctrl) {
            switch (ev->ch) {
            case 'q': case 'Q': return request_quit(app);
            case 's': case 'S': save(app); break;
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
        } else if (!(ev->mods & E200_MOD_ALT) && ev->ch >= 0x20) {
            char enc[4];
            int n = e200_utf8_encode(ev->ch, enc);
            if (n > 0) check(app, e200_editor_insert(ed, enc, (size_t)n));
        }
        break;
    case E200_KEY_ENTER: check(app, e200_editor_insert(ed, "\n", 1)); break;
    case E200_KEY_TAB: check(app, e200_editor_insert(ed, "\t", 1)); break;
    case E200_KEY_BACKSPACE: check(app, e200_editor_backspace(ed)); break;
    case E200_KEY_DELETE: check(app, e200_editor_delete(ed)); break;
    case E200_KEY_LEFT: e200_editor_move(ed, &v, E200_MOVE_LEFT, shift); break;
    case E200_KEY_RIGHT: e200_editor_move(ed, &v, E200_MOVE_RIGHT, shift); break;
    case E200_KEY_UP: e200_editor_move(ed, &v, E200_MOVE_UP, shift); break;
    case E200_KEY_DOWN: e200_editor_move(ed, &v, E200_MOVE_DOWN, shift); break;
    case E200_KEY_PAGE_UP: e200_editor_move(ed, &v, E200_MOVE_PAGE_UP, shift); break;
    case E200_KEY_PAGE_DOWN: e200_editor_move(ed, &v, E200_MOVE_PAGE_DOWN, shift); break;
    case E200_KEY_HOME:
        e200_editor_move(ed, &v, ctrl ? E200_MOVE_DOC_START : E200_MOVE_LINE_START, shift);
        break;
    case E200_KEY_END:
        e200_editor_move(ed, &v, ctrl ? E200_MOVE_DOC_END : E200_MOVE_LINE_END, shift);
        break;
    default:
        break;
    }
    return true;
}

void e200_app_render(e200_app *app, e200_fb *fb)
{
    const e200_font *font = app_font(app);
    e200_fb_clear(fb);

    e200_grid g;
    e200_layout l;
    if (e200_grid_init(&g, fb, font) != 0) return;
    if (!e200_layout_compute(&g, &l)) {
        e200_grid_put(&g, 0, 0, "Screen too small", -1, E200_ATTR_NORMAL);
        return;
    }

    e200_edit_view v = {font, l.content.cols, l.content.rows};
    e200_editor_scroll_to_cursor(&app->ed, &v);
    e200_editor_draw(&app->ed, &g, l.content);

    /* The title is hidden on short screens, so the info field carries the
     * modified mark there. */
    char title[80], info[32];
    snprintf(title, sizeof title, "%s%s", app->name, app->ed.modified ? " *" : "");
    if (app->msg[0]) {
        snprintf(info, sizeof info, "%s", app->msg);
    } else {
        size_t line;
        int col;
        e200_editor_position(&app->ed, font, &line, &col);
        if (l.status.rows > 0)
            snprintf(info, sizeof info, "Ln %lu Col %d", (unsigned long)line, col);
        else
            snprintf(info, sizeof info, "%sL%lu C%d", app->ed.modified ? "*" : "",
                     (unsigned long)line, col);
    }
    e200_status_draw(&g, &l, title, info);

    static const char *const labels[E200_KEYBAR_MAX_KEYS] = {
        "", "Save", "Font", "", "", "", "", "Quit", "", "",
    };
    e200_keybar_draw(&g, &l, labels);
}
