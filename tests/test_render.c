/* Render fixed screens for several panels and compare each result with a
 * reference image in tests/golden.
 *
 * The references are PNG, compared by their decoded pixels. Each screen is
 * also drawn into an RGB565 framebuffer, whose every pixel must read as
 * the same shade as in the 2-bit one (ADR-0006, decision 6).
 *
 * To accept new output as the reference, run with E200_UPDATE_GOLDEN=1 and
 * review the changed images before committing them. */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

#include "check.h"
#include "e200/app.h"
#include "e200/calc_app.h"
#include "e200/filer_app.h"
#include "e200/term_app.h"
#include "e200/demo.h"
#include "e200/dict.h"
#include "e200/indicator.h"
#include "e200/kkc.h"
#include "e200/launcher.h"
#include "e200/llmconv.h"
#include "e200/term_app.h"
#include "png.h"

#ifndef E200_TEST_DICT
#error "E200_TEST_DICT must be defined by the build"
#endif

#ifndef E200_TEST_FONTS
#error "E200_TEST_FONTS must be defined by the build"
#endif

#ifndef E200_GOLDEN_DIR
#error "E200_GOLDEN_DIR must be defined by the build"
#endif

static uint8_t storage[E200_FB_BYTES_GREY2(1024, 768)];
static uint16_t storage565[1024 * 768];
static uint8_t actual_rgb[1024 * 768 * 3];

typedef enum {
    SCREEN_DEMO, SCREEN_EDITOR, SCREEN_BROWSER, SCREEN_SWITCHER, SCREEN_GHOST, SCREEN_IME, SCREEN_OFFER,
    SCREEN_TERM_SETUP, SCREEN_TERM, SCREEN_TERM_HOSTS, SCREEN_HELP, SCREEN_TERM_END, SCREEN_LAUNCHER,
    SCREEN_TERM_HELP, SCREEN_CALC, SCREEN_CALC_REGS,
    SCREEN_CALC_ERROR, SCREEN_CALC_INFO, SCREEN_CALC_NOTE, SCREEN_CALC_TYPING, SCREEN_MENU, SCREEN_FIND, SCREEN_REPLACE, SCREEN_EXIT, SCREEN_VIEW, SCREEN_SIZE, SCREEN_CALC_MENU, SCREEN_CALC_FORMAT,
    SCREEN_LAUNCHER_MENU, SCREEN_FILER, SCREEN_FILER_COPY, SCREEN_FILER_VIEW, SCREEN_FILER_TREE,
    SCREEN_FILER_RESULTS, SCREEN_FILER_BACKUP, SCREEN_FILER_CONNECT, SCREEN_CALC_MATH,
    SCREEN_CALC_MODES, SCREEN_CALC_BUS, SCREEN_CALC_TVM, SCREEN_CALC_AMORT, SCREEN_CALC_ICONV,
    SCREEN_CALC_DATE,
    SCREEN_SOLVE_CATALOG,
    SCREEN_SOLVE_CALC,
    SCREEN_SOLVE_EDIT,
    SCREEN_SOLVE_SIDES,
    SCREEN_PLOT_CONDS,
    SCREEN_PLOT,
    SCREEN_PLOT_ROOT,
    SCREEN_CFLOW,
    SCREEN_CFLOW_PLOT,
    SCREEN_STAT_EDIT,
    SCREEN_STATS,
    SCREEN_FCAST,
    SCREEN_SUMS,
    SCREEN_STAT_PLOT,
    SCREEN_CONV_SELECT,
    SCREEN_CONV,
    SCREEN_CONV_CUR,
    SCREEN_CUR_EDIT,
    SCREEN_CONV_TEMP,
    SCREEN_CUSTOM_KEYS,
    SCREEN_STARTUP,
    SCREEN_CUSTOM,
    SCREEN_CHAT,
    SCREEN_CHAT_NOTE,
    SCREEN_CHAT_QUOTE
} screen;

static void render_demo(e200_fb *fb, const e200_display_profile *p, int font_px)
{
    e200_demo_state st;
    e200_demo_state_init(&st, p);
    st.font_px = font_px;
    /* A fixed state, so the image covers typed text and the key line. */
    static const char typed[] = "abc \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E"; /* abc + 3 kanji */
    memcpy(st.typed, typed, sizeof typed);
    st.typed_len = sizeof typed - 1;
    st.have_last_key = true;
    st.last_key = (e200_key_event){E200_KEY_F2, 0, E200_MOD_SHIFT};
    e200_demo_render(fb, p, &st);
}

/* A document that exercises wrapping of English and Japanese, a tab, a long
 * unbroken word, a selection across a wrap and the cursor. */
static const char editor_text[] =
    "# ESP200 メモ\n"
    "\n"
    "A pocket writing tool. このエディタは日本語と English を折り返して表示します。"
    "長い段落は画面の幅で自動的に折り返され、全角文字は途中で分割されません。\n"
    "\n"
    "- [ ] Markdown list item\n"
    "- [x] 完了した項目\n"
    "\tindented with a tab\n"
    "\n"
    "Text can be **bold**, *emphasised* or `code`; see [[Projects|the plan]] and "
    "[a file](notes/todo.md).\n"
    "> 引用: **太字**も使えます。\n"
    "```\n"
    "code is **not** styled\n"
    "```\n"
    "\n"
    "A very long word: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa end.\n";

/* Above 16 dots only the note's text takes the size: the rest of the
 * screen keeps the panel's 16 (ADR-0007), and the size is Character
 * Size's, a face of the test font (main). */
static void size_profile(e200_display_profile *profile, int font_px)
{
    profile->default_font_px = (uint8_t)(font_px > E200_FONT_BITMAP_MAX ? 16 : font_px);
}

static void set_size(e200_app *app, int font_px)
{
    if (font_px > E200_FONT_BITMAP_MAX) app->font_px = font_px;
}

static bool render_editor(e200_fb *fb, const e200_display_profile *p, int font_px, screen kind)
{
    static e200_app app;
    e200_display_profile profile = *p;
    size_profile(&profile, font_px);
    /* The path is never written: the document comes from editor_text. */
    if (!e200_app_open(&app, &profile, ".", "render-fixture-not-on-disk.md")) return false;
    set_size(&app, font_px);
    app.msg[0] = '\0';
    if (!e200_editor_insert(&app.ed, editor_text, sizeof editor_text - 1)) return false;

    /* Cursor to the third line, then select forward across a wrap. */
    e200_key_event ev = {E200_KEY_HOME, 0, E200_MOD_CTRL};
    e200_app_handle_key(&app, &ev);
    ev = (e200_key_event){E200_KEY_DOWN, 0, 0};
    e200_app_handle_key(&app, &ev);
    e200_app_handle_key(&app, &ev);
    ev = (e200_key_event){E200_KEY_RIGHT, 0, 0};
    for (int i = 0; i < 9; i++) e200_app_handle_key(&app, &ev);
    ev = (e200_key_event){E200_KEY_DOWN, 0, E200_MOD_SHIFT};
    e200_app_handle_key(&app, &ev);
    ev = (e200_key_event){E200_KEY_RIGHT, 0, E200_MOD_SHIFT};
    for (int i = 0; i < 6; i++) e200_app_handle_key(&app, &ev);

    if (kind == SCREEN_FIND || kind == SCREEN_REPLACE) {
        /* The dialog with "plan" typed, and for Replace a match found
         * and the second field half typed, its focus there. */
        ev = (e200_key_event){kind == SCREEN_FIND ? E200_KEY_F4 : E200_KEY_F5, 0, 0};
        e200_app_handle_key(&app, &ev);
        for (const char *c = "plan"; *c; c++) {
            ev = (e200_key_event){E200_KEY_CHAR, (uint32_t)*c, 0};
            e200_app_handle_key(&app, &ev);
        }
        if (kind == SCREEN_REPLACE) {
            ev = (e200_key_event){E200_KEY_F4, 0, 0};
            e200_app_handle_key(&app, &ev);
            ev = (e200_key_event){E200_KEY_TAB, 0, 0};
            e200_app_handle_key(&app, &ev);
            for (const char *c = "sch"; *c; c++) {
                ev = (e200_key_event){E200_KEY_CHAR, (uint32_t)*c, 0};
                e200_app_handle_key(&app, &ev);
            }
        }
    }
    if (kind == SCREEN_VIEW) {
        /* The ruler, the line ends and a right margin of 40. */
        app.ruler = true;
        app.show_ends = true;
        app.wrap_cols = 40;
    }
    if (kind == SCREEN_SIZE) { /* View, Character Size */
        static const uint32_t keys[] = {0, 'v', 'z'};
        for (size_t i = 0; i < 3; i++) {
            ev = i == 0 ? (e200_key_event){E200_KEY_MENU, 0, 0}
                        : (e200_key_event){E200_KEY_CHAR, keys[i], 0};
            e200_app_handle_key(&app, &ev);
        }
    }
    if (kind == SCREEN_EXIT) {
        /* Typeover on (REPLACE in the status row), then Ctrl+Q with the
         * note unsaved: Memo's exit box. */
        ev = (e200_key_event){E200_KEY_INSERT, 0, 0};
        e200_app_handle_key(&app, &ev);
        ev = (e200_key_event){E200_KEY_CHAR, 'q', E200_MOD_CTRL};
        e200_app_handle_key(&app, &ev);
    }
    if (kind == SCREEN_MENU) {
        /* The Edit menu, down past Redo (which cannot be chosen) to Cut. */
        static const e200_key keys[] = {E200_KEY_MENU, E200_KEY_RIGHT, E200_KEY_DOWN,
                                        E200_KEY_DOWN};
        for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
            ev = (e200_key_event){keys[i], 0, 0};
            e200_app_handle_key(&app, &ev);
        }
    }

    e200_app_render(&app, fb);
    e200_app_close(&app);
    return true;
}

/* The conversation with Hermes: a saved one taken up again, a question
 * being typed and Hermes searching, beside the note or in its place. */
#define RC "render-chat-vault"
#define RC_FILE RC "/chat/2026-12-01 1041 What is Opus.md"
static const char chat_file[] =
    "---\ntype: esp200-chat\nconversation: 0190f3a2-7b1c-7d4e-8f00-123456789abc\n"
    "hermes_session: api-cb603ed4deb1a148\nstarted: 2026-12-01T10:41:00+09:00\n---\n\n"
    "# What is Opus\n\nContinue on Discord: `/resume --all api-cb603ed4deb1a148`\n\n"
    "**You** 10:41\n\n> ideas.md:3\n>\n> ESP200 の録音は Opus で\n\nWhat is Opus?\n\n"
    "**Hermes** 10:41\n\nOpus is an open audio codec. It is good for speech at **16 kbit/s**, "
    "which is what the ESP200 records.\n\n- low delay\n- 日本語の音声にも向いています。\n\n"
    "**You** 10:43\n\nAnd the wiki?\n\n"
    "**Hermes** 10:43\n\nThe wiki page *ESP200* says the recordings are cut every ten "
    "minutes.\n\n*(Stopped: Hermes's answer was cut off)*\n\n";

static bool render_chat(e200_fb *fb, const e200_display_profile *p, int font_px, screen kind)
{
    static e200_app app;
    e200_display_profile profile = *p;
    profile.default_font_px = (uint8_t)font_px;
    mkdir(RC, 0777);
    mkdir(RC "/chat", 0777);
    FILE *f = fopen(RC_FILE, "wb");
    if (!f) return false;
    fputs(chat_file, f);
    fclose(f);
    bool ok = e200_app_open(&app, &profile, RC, RC "/ideas.md");
    if (ok) {
        app.msg[0] = '\0';
        e200_editor_insert(&app.ed, editor_text, sizeof editor_text - 1);
        e200_app_set_chat(&app, "", "", NULL, NULL);
        char why[32];
        ok = e200_chatpane_continue(app.chat, RC_FILE, why, sizeof why);
        e200_app_show_chat(&app);
        for (const char *c = "Which bitrate for memos?"; ok && *c; c++) {
            e200_key_event ev = {E200_KEY_CHAR, (uint32_t)*c, 0};
            e200_app_handle_key(&app, &ev);
        }
        app.chat->state = E200_CHATPANE_SEARCHING;
        if (kind == SCREEN_CHAT_QUOTE) {
            /* The paragraph at the note's start and a word from it, as
             * Ctrl+F2 sends them, waiting above the question. */
            app.chat->state = E200_CHATPANE_READY;
            e200_key_event ev = {E200_KEY_F7, 0, E200_MOD_CTRL};
            e200_app_handle_key(&app, &ev);
            ev = (e200_key_event){E200_KEY_HOME, 0, E200_MOD_CTRL};
            e200_app_handle_key(&app, &ev);
            ev = (e200_key_event){E200_KEY_DOWN, 0, 0};
            e200_app_handle_key(&app, &ev);
            e200_app_handle_key(&app, &ev);
            ev = (e200_key_event){E200_KEY_F2, 0, E200_MOD_CTRL};
            e200_app_handle_key(&app, &ev);
        }
        if (kind == SCREEN_CHAT_NOTE) {
            e200_key_event ev = {E200_KEY_F7, 0, E200_MOD_CTRL};
            e200_app_handle_key(&app, &ev);
        }
        e200_app_render(&app, fb);
        app.chat->state = E200_CHATPANE_READY;
        e200_app_close(&app);
    }
    remove(RC_FILE);
    remove(RC "/.esp200/chat-draft.txt");
    rmdir(RC "/.esp200");
    rmdir(RC "/chat");
    rmdir(RC);
    return ok;
}

/* A suggestion after the cursor: dimmed, wrapped with the paragraph it
 * continues, pushing the following line down, and styled as Markdown. */
static bool render_ghost(e200_fb *fb, const e200_display_profile *p, int font_px)
{
    static e200_app app;
    static const char text[] =
        "# Ghost text\n"
        "\n"
        "The suggestion continues the paragraph and wraps with it:\n"
        "\n"
        "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE\xE6\x96\x87\n"; /* 日本語の文 */
    static const char ghost[] =
        " it is drawn dimmed until **Tab** accepts it, and the line below moves down to "
        "make room. \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x82\x82\xE5\x90\x8C"
        "\xE3\x81\x98\xE3\x81\xA7\xE3\x81\x99\xE3\x80\x82"; /* 日本語も同じです。 */
    e200_display_profile profile = *p;
    profile.default_font_px = (uint8_t)font_px;
    if (!e200_app_open(&app, &profile, ".", "render-fixture-not-on-disk.md")) return false;
    app.msg[0] = '\0';
    if (!e200_editor_insert(&app.ed, text, sizeof text - 1)) return false;

    e200_key_event ev = {E200_KEY_HOME, 0, E200_MOD_CTRL};
    e200_app_handle_key(&app, &ev);
    ev = (e200_key_event){E200_KEY_DOWN, 0, 0};
    e200_app_handle_key(&app, &ev);
    e200_app_handle_key(&app, &ev);
    ev = (e200_key_event){E200_KEY_END, 0, 0};
    e200_app_handle_key(&app, &ev);
    memcpy(app.ghost, ghost, sizeof ghost);
    app.ghost_len = sizeof ghost - 1;

    e200_app_render(&app, fb);
    e200_app_close(&app);
    return true;
}

/* Japanese input in the middle of a conversion: the text being composed is
 * underlined inside the paragraph, the phrase in focus is inverse, and the
 * candidate list sits on the row below. Uses the test dictionary.
 *
 * With `offer`, the list is closed and a sentence from the language model
 * is offered on that row instead. */
static bool render_ime(e200_fb *fb, const e200_display_profile *p, int font_px, bool offer)
{
    static e200_app app;
    static const char text[] = "# 日本語入力\n\nRomaji becomes kana, and Space converts: \n\nthe end\n";
    e200_display_profile profile = *p;
    size_profile(&profile, font_px);
    e200_dict *dict = e200_dict_open(E200_TEST_DICT);
    e200_kkc *kkc = e200_kkc_new(dict);
    if (!dict || !kkc) return false;
    if (!e200_app_open(&app, &profile, ".", "render-fixture-not-on-disk.md")) return false;
    set_size(&app, font_px);
    app.msg[0] = '\0';
    if (!e200_editor_insert(&app.ed, text, sizeof text - 1)) return false;
    e200_app_set_japanese(&app, kkc);

    e200_key_event ev = {E200_KEY_HOME, 0, E200_MOD_CTRL};
    e200_app_handle_key(&app, &ev);
    ev = (e200_key_event){E200_KEY_DOWN, 0, 0};
    e200_app_handle_key(&app, &ev);
    e200_app_handle_key(&app, &ev);
    ev = (e200_key_event){E200_KEY_END, 0, 0};
    e200_app_handle_key(&app, &ev);
    ev = (e200_key_event){E200_KEY_KANA, 0, 0};
    e200_app_handle_key(&app, &ev);
    /* Convert, move to the second phrase and open its candidates. */
    for (const char *c = offer ? "watashinokishagategamiwokakimashita. "
                               : "watashinokishagategamiwokakimashita.  ";
         *c; c++) {
        if (c[0] == ' ' && c[1] == ' ') {
            ev = (e200_key_event){E200_KEY_CHAR, ' ', 0};
            e200_app_handle_key(&app, &ev);
            ev = (e200_key_event){E200_KEY_RIGHT, 0, 0};
            e200_app_handle_key(&app, &ev);
            continue;
        }
        ev = (e200_key_event){E200_KEY_CHAR, (uint32_t)*c, 0};
        e200_app_handle_key(&app, &ev);
    }
    bool ok = e200_ime_candidates(&app.ime, NULL) > 0;
    if (offer) {
        static const char reply[] = "私の|わたしの\n貴社が|きしゃが\n手紙を|てがみを\n"
                                    "書きました。|かきました。";
        static e200_kkc_sentence sentence;
        ok = e200_llmconv_parse(reply, sizeof reply - 1, app.ime.kana, app.ime.kana_len,
                                &sentence);
        e200_ime_offer(&app.ime, app.ime.kana, app.ime.kana_len, &sentence);
        ok = ok && e200_ime_offer_text(&app.ime) != NULL;
    }

    e200_app_render(&app, fb);
    e200_app_close(&app);
    e200_kkc_free(kkc);
    e200_dict_close(dict);
    return ok;
}

/* The terminal: its connect screen, or a session with a shell, wide
 * characters, line drawing, a coloured status bar and kana being converted.
 * No SSH is involved: the session's bytes are fed straight in. */
static bool render_term(e200_fb *fb, const e200_display_profile *p, int font_px, bool session,
                        bool hosts, bool ask_end, bool help)
{
    static e200_term_app ta;
    e200_display_profile profile = *p;
    profile.default_font_px = (uint8_t)font_px;
    e200_term_app_init(&ta, &profile, NULL, hosts ? NULL : "me@example.org", NULL, NULL);
    bool ok = ta.term != NULL;
    if (hosts) {
        FILE *f = fopen("tr_ssh_config", "w");
        if (!f) return false;
        fputs("Host home\n  HostName 192.0.2.10\n  User me\n"
              "Host work\n  HostName work.example.org\n  User alice\n  Port 2222\n"
              "Host pi\n  HostName raspberrypi.local\n"
              "Host far\n  ProxyJump home\n", f);
        fclose(f);
        e200_term_app_set_aliases(&ta, "tr_ssh_config");
        remove("tr_ssh_config");
        e200_key_event down = {E200_KEY_DOWN, 0, 0};
        e200_term_app_handle_key(&ta, &down);
        e200_term_app_handle_key(&ta, &down);
        ok = ok && strcmp(ta.input, "work") == 0;
    }
    e200_dict *dict = NULL;
    e200_kkc *kkc = NULL;
    if (session && ok) {
        /* Size the terminal as drawing will. */
        e200_term_app_render(&ta, fb);
        e200_ssh_parse_target("me@example.org", &ta.target);
        ta.mode = E200_TERM_APP_OPEN;
        static const char shell[] =
            "\033]0;me@host: ~/notes\007"
            "me@host:~/notes$ ls\r\n"
            "\033[1;34mjournal\033[0m  Home.md  \xE8\xB2\xB7\xE3\x81\x84\xE7\x89\xA9.md\r\n"
            "me@host:~/notes$ cat table\r\n"
            "\xE2\x94\x8C\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xAC"
            "\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x90\r\n"            /* ┌────┬───┐ */
            "\xE2\x94\x82\xE6\x97\xA5\xE6\x9C\xAC\xE2\x94\x82\033[7mok \033[m"
            "\xE2\x94\x82\r\n"                                                     /* │日本│ok │ */
            "\033(0mqqqqvqqqj\033(B\r\n"                                             /* └────┴───┘ */
            "\xE2\x96\x81\xE2\x96\x82\xE2\x96\x83\xE2\x96\x84\xE2\x96\x85"
            "\xE2\x96\x86\xE2\x96\x87\xE2\x96\x88 \xE2\x96\x91\xE2\x96\x92"
            "\xE2\x96\x93\r\n"                                                     /* ▁▂▃▄▅▆▇█ ░▒▓ */
            "me@host:~/notes$ echo ";
        e200_term_feed(ta.term, shell, sizeof shell - 1);
        char bar[64];
        snprintf(bar, sizeof bar, "\0337\033[%d;1H\033[42m[0] bash\033[K\033[m\0338",
                 e200_term_rows(ta.term));
        e200_term_feed(ta.term, bar, strlen(bar));

        if (help) {
            /* Help over the session, at its page for a session; Down,
             * which goes no further on so short a page. */
            e200_key_event ev = {E200_KEY_F1, 0, E200_MOD_CTRL};
            e200_term_app_handle_key(&ta, &ev);
            e200_term_app_render(&ta, fb);
            ev = (e200_key_event){E200_KEY_DOWN, 0, 0};
            e200_term_app_handle_key(&ta, &ev);
            ok = ok && ta.help && strcmp(e200_help_page_id(&ta.pages), "session") == 0;
            e200_term_app_render(&ta, fb);
            e200_term_app_close(&ta);
            return ok;
        }
        if (ask_end) {
            /* The question when the program closes (set as the Quit key
             * would with a session there). */
            ta.ask_end = true;
            snprintf(ta.msg, sizeof ta.msg, "End session?");
            e200_term_app_render(&ta, fb);
            e200_term_app_close(&ta);
            return ok;
        }
        dict = e200_dict_open(E200_TEST_DICT);
        kkc = e200_kkc_new(dict);
        e200_term_app_set_japanese(&ta, kkc);
        e200_key_event ev = {E200_KEY_CHAR, ' ', E200_MOD_CTRL};
        e200_term_app_handle_key(&ta, &ev);
        for (const char *c = "kisha"; *c; c++) {
            ev = (e200_key_event){E200_KEY_CHAR, (uint32_t)*c, 0};
            e200_term_app_handle_key(&ta, &ev);
        }
        ev = (e200_key_event){E200_KEY_CHAR, ' ', 0};
        e200_term_app_handle_key(&ta, &ev);
        e200_term_app_handle_key(&ta, &ev);
        ok = e200_ime_candidates(&ta.ime, NULL) > 0;
    }
    e200_term_app_render(&ta, fb);
    e200_term_app_close(&ta);
    e200_kkc_free(kkc);
    e200_dict_close(dict);
    return ok;
}

/* A small vault on disk for the list screens. */
#define RV "tr_vault"
static const char *const rv_files[] = {
    RV "/Home.md", RV "/Projects.md", RV "/買い物リスト.md", RV "/notes/todo.md",
    RV "/notes/Reading list.md", RV "/notes/sketch.txt", RV "/journal/2026-01-05.md",
};

static void rv_remove(void)
{
    for (size_t i = 0; i < sizeof rv_files / sizeof rv_files[0]; i++) remove(rv_files[i]);
    rmdir(RV "/notes");
    rmdir(RV "/journal");
    rmdir(RV);
}

/* The launcher's view of the device: fixed, for a stable image. */
static void fixed_status(e200_launcher_status *out)
{
    memset(out, 0, sizeof *out);
    out->time = 1795167300; /* 2026-11-20 09:35 UTC */
    out->battery = 85;
    out->charging = true;
    out->net = (e200_net_status){E200_WIFI_UP, -62, E200_TAILNET_UP};
    out->has_net = true;
    out->has_memory = true;
    out->free_bytes = 162 * 1024;
    out->total_bytes = 320 * 1024;
}

/* The launcher with the editor and the terminal, the terminal chosen. */
static bool render_launcher(e200_fb *fb, const e200_display_profile *p, int font_px, bool menu)
{
    static e200_app app;
    static e200_term_app ta;
    static e200_launcher launcher;
    e200_display_profile profile = *p;
    profile.default_font_px = (uint8_t)font_px;
    if (!e200_app_open(&app, &profile, ".", "render-fixture-not-on-disk.md")) return false;
    e200_term_app_init(&ta, &profile, NULL, "me@example.org", NULL, NULL);
    e200_host host;
    e200_host_init(&host);
    e200_host_add(&host, &e200_editor_host_app, &app);
    e200_host_add(&host, &e200_term_host_app, &ta);
    static e200_calc_app calc;
    e200_calc_app_init(&calc, &profile);
    e200_host_add(&host, &e200_calc_host_app, &calc);
    static e200_filer_app filer;
    e200_filer_app_init(&filer, &profile, &host, ".");
    e200_host_add(&host, &e200_filer_host_app, &filer);
    e200_launcher_init(&launcher, &host, &profile, fixed_status);
    e200_host_add(&host, &e200_launcher_host_app, &launcher);
    e200_key_event ev = {E200_KEY_APPS, 0, 0};
    e200_host_handle_key(&host, &ev);
    ev = (e200_key_event){E200_KEY_RIGHT, 0, 0};
    e200_host_handle_key(&host, &ev);
    bool ok = host.front == host.home && launcher.sel == 1;
    if (menu) { /* Application, dropped down */
        ev = (e200_key_event){E200_KEY_CHAR, 'a', E200_MOD_ALT};
        e200_host_handle_key(&host, &ev);
        ok = ok && launcher.menu.open;
    }
    setenv("TZ", "UTC0", 1);
    tzset();
    e200_host_render(&host, fb);
    e200_app_close(&app);
    e200_term_app_close(&ta);
    e200_filer_app_close(&filer);
    e200_calc_app_free(&calc);
    return ok;
}

static bool render_lists(e200_fb *fb, const e200_display_profile *p, int font_px, screen kind)
{
    static e200_app app;
    e200_display_profile profile = *p;
    profile.default_font_px = (uint8_t)font_px;

    rv_remove();
    mkdir(RV, 0777);
    mkdir(RV "/notes", 0777);
    mkdir(RV "/journal", 0777);
    for (size_t i = 0; i < sizeof rv_files / sizeof rv_files[0]; i++) {
        FILE *f = fopen(rv_files[i], "wb");
        if (!f) return false;
        fputs("x\n", f);
        fclose(f);
    }

    if (!e200_app_open(&app, &profile, RV, RV "/Home.md")) return false;
    e200_key_event ev = {kind == SCREEN_BROWSER ? E200_KEY_MENU
                         : kind == SCREEN_HELP  ? E200_KEY_F1
                                                : E200_KEY_F9,
                         0, 0};
    e200_app_handle_key(&app, &ev);
    if (kind == SCREEN_BROWSER) { /* File, Files */
        for (const char *c = "ff"; *c; c++) {
            ev = (e200_key_event){E200_KEY_CHAR, (uint32_t)*c, 0};
            e200_app_handle_key(&app, &ev);
        }
    }
    if (kind == SCREEN_SWITCHER) {
        for (const char *c = "no"; *c; c++) {
            ev = (e200_key_event){E200_KEY_CHAR, (uint32_t)*c, 0};
            e200_app_handle_key(&app, &ev);
        }
        ev = (e200_key_event){E200_KEY_DOWN, 0, 0};
        e200_app_handle_key(&app, &ev);
    }
    bool ok = app.mode == (kind == SCREEN_BROWSER ? E200_APP_BROWSER
                           : kind == SCREEN_HELP  ? E200_APP_HELP
                                                  : E200_APP_SWITCHER);
    e200_app_render(&app, fb);
    e200_app_close(&app);
    rv_remove();
    return ok;
}

/* Filer on the vault of render_lists, with fixed times: two windows (or
 * one), a file tagged; then the Copy box, or File View. */
static bool render_filer(e200_fb *fb, const e200_display_profile *p, int font_px, screen kind)
{
    e200_display_profile profile = *p;
    profile.default_font_px = (uint8_t)font_px;
    rv_remove();
    mkdir(RV, 0777);
    mkdir(RV "/notes", 0777);
    mkdir(RV "/journal", 0777);
    struct utimbuf t = {1795000000, 1795000000}; /* 2026-11-18 */
    for (size_t i = 0; i < sizeof rv_files / sizeof rv_files[0]; i++) {
        FILE *f = fopen(rv_files[i], "wb");
        if (!f) return false;
        fprintf(f, "# %s\n\nA line of text long enough to be wrapped in File View, "
                   "and 日本語の文も少し。\n\tA tab.\n", rv_files[i]);
        fclose(f);
        utime(rv_files[i], &t);
    }
    utime(RV "/notes", &t);
    utime(RV "/journal", &t);
    setenv("TZ", "UTC0", 1);
    tzset();
    static e200_filer_app a;
    e200_filer_app_init(&a, &profile, NULL, RV);
    /* Two hosts for Connect, from an alias file outside the root. */
    const char *aliases = "render_filer_ssh_config";
    FILE *af = fopen(aliases, "w");
    if (!af) return false;
    fputs("Host box\n  HostName example.org\n  User me\n"
          "Host work\n  HostName work.example.org\n  User alice\n  Port 2222\n", af);
    fclose(af);
    e200_filer_app_set_ssh(&a, NULL, NULL, NULL, aliases);
    e200_filer_host_app.shown(&a);
    static const e200_key_event list_keys[] = {
        {E200_KEY_DOWN, 0, 0}, {E200_KEY_ENTER, 0, 0}, {E200_KEY_DOWN, 0, 0},
        {E200_KEY_CHAR, ' ', 0}, {E200_KEY_TAB, 0, 0}, {E200_KEY_TAB, 0, 0}};
    /* The tree, synced, on notes; Text Search for "line" in notes; the
     * Backup box. */
    static const e200_key_event tree_keys[] = {
        {E200_KEY_F9, 0, 0}, {E200_KEY_DOWN, 0, 0}, {E200_KEY_F8, 0, 0}};
    static const e200_key_event search_keys[] = {
        {E200_KEY_DOWN, 0, 0}, {E200_KEY_ENTER, 0, 0}, {E200_KEY_CHAR, 'o', E200_MOD_ALT},
        {E200_KEY_CHAR, 'e', 0}, {E200_KEY_CHAR, 'l', 0}, {E200_KEY_CHAR, 'i', 0},
        {E200_KEY_CHAR, 'n', 0}, {E200_KEY_CHAR, 'e', 0}, {E200_KEY_F10, 0, 0}};
    static const e200_key_event backup_keys[] = {{E200_KEY_CHAR, 'f', E200_MOD_ALT},
                                                 {E200_KEY_CHAR, 'b', 0}};
    static const e200_key_event connect_keys[] = {{E200_KEY_F10, 0, 0}, {E200_KEY_DOWN, 0, 0},
                                                  {E200_KEY_DOWN, 0, 0}};
    const e200_key_event *keys = list_keys;
    size_t nkeys = sizeof list_keys / sizeof list_keys[0];
    if (kind == SCREEN_FILER_TREE) {
        keys = tree_keys;
        nkeys = sizeof tree_keys / sizeof tree_keys[0];
    } else if (kind == SCREEN_FILER_RESULTS) {
        keys = search_keys;
        nkeys = sizeof search_keys / sizeof search_keys[0];
    } else if (kind == SCREEN_FILER_BACKUP) {
        keys = backup_keys;
        nkeys = sizeof backup_keys / sizeof backup_keys[0];
    } else if (kind == SCREEN_FILER_CONNECT) {
        keys = connect_keys;
        nkeys = sizeof connect_keys / sizeof connect_keys[0];
    }
    for (size_t i = 0; i < nkeys; i++) e200_filer_host_app.key(&a, &keys[i]);
    for (uint64_t now = 1000; e200_filer_host_app.wants_tick(&a) && now < 100000; now += 20)
        e200_filer_host_app.tick(&a, now, false);
    e200_key_event ev = {kind == SCREEN_FILER_COPY ? E200_KEY_F2 : E200_KEY_F8, 0, 0};
    if (kind == SCREEN_FILER_COPY || kind == SCREEN_FILER_VIEW) e200_filer_host_app.key(&a, &ev);
    bool ok = a.mode == (kind == SCREEN_FILER || kind == SCREEN_FILER_TREE ? E200_FILER_MAIN
                         : kind == SCREEN_FILER_COPY || kind == SCREEN_FILER_BACKUP
                             ? E200_FILER_DIALOG
                         : kind == SCREEN_FILER_RESULTS ? E200_FILER_RESULTS
                         : kind == SCREEN_FILER_CONNECT ? E200_FILER_CONNECT
                                                        : E200_FILER_VIEW);
    if (kind == SCREEN_FILER_TREE) ok = ok && a.sync;
    e200_filer_host_app.render(&a, fb);
    e200_filer_app_close(&a);
    remove(aliases);
    rv_remove();
    return ok;
}

/* The calculator with numbers on the stack and in the registers, an
 * exponent being typed; with `regs`, F5 pressed and STO+ waiting. */
static int64_t calc_clock(void)
{
    return 1795867200; /* 2026-11-28 12:00 UTC */
}

/* The calculator after `keys`: E is Enter, F is F5, ! the menu key, # is
 * Ctrl+M (Math), $ Ctrl+T (TVM), & Ctrl+B (Business%), ~ Ctrl+D (dates),
 * ` Ctrl+S (the Solver), { Ctrl+F (Cash Flows), } Ctrl+L (List Stat), |
 * Ctrl+O (Conversions), ; Alt+O (the Options menu), a tab Tab, [
 * and ] Up and Down, < and > Left and Right, @
 * and a digit a function key (@0 is F10), a blank is nothing, anything
 * else is that character. */
static void render_calc(e200_fb *fb, const e200_display_profile *p, int font_px, const char *keys)
{
    static e200_calc_app a;
    e200_display_profile profile = *p;
    profile.default_font_px = (uint8_t)font_px;
    e200_calc_app_init(&a, &profile);
    a.clock = calc_clock;
    setenv("TZ", "UTC0", 1);
    tzset();
    for (const char *k = keys; *k; k++) {
        e200_key_event ev = {E200_KEY_CHAR, (uint32_t)(unsigned char)*k, 0};
        if (*k == 'E') ev = (e200_key_event){E200_KEY_ENTER, 0, 0};
        if (*k == 'F') ev = (e200_key_event){E200_KEY_F5, 0, 0};
        if (*k == '!') ev = (e200_key_event){E200_KEY_MENU, 0, 0};
        if (*k == '#') ev = (e200_key_event){E200_KEY_CHAR, 'm', E200_MOD_CTRL};
        if (*k == '$') ev = (e200_key_event){E200_KEY_CHAR, 't', E200_MOD_CTRL};
        if (*k == '&') ev = (e200_key_event){E200_KEY_CHAR, 'b', E200_MOD_CTRL};
        if (*k == '~') ev = (e200_key_event){E200_KEY_CHAR, 'd', E200_MOD_CTRL};
        if (*k == '`') ev = (e200_key_event){E200_KEY_CHAR, 's', E200_MOD_CTRL};
        if (*k == '{') ev = (e200_key_event){E200_KEY_CHAR, 'f', E200_MOD_CTRL};
        if (*k == '}') ev = (e200_key_event){E200_KEY_CHAR, 'l', E200_MOD_CTRL};
        if (*k == '|') ev = (e200_key_event){E200_KEY_CHAR, 'o', E200_MOD_CTRL};
        if (*k == ';') ev = (e200_key_event){E200_KEY_CHAR, 'o', E200_MOD_ALT};
        if (*k == '\t') ev = (e200_key_event){E200_KEY_TAB, 0, 0};
        if (*k == '[') ev = (e200_key_event){E200_KEY_UP, 0, 0};
        if (*k == ']') ev = (e200_key_event){E200_KEY_DOWN, 0, 0};
        if (*k == '<') ev = (e200_key_event){E200_KEY_LEFT, 0, 0};
        if (*k == '>') ev = (e200_key_event){E200_KEY_RIGHT, 0, 0};
        if (*k == '@' && k[1] >= '0' && k[1] <= '9') {
            int f = k[1] == '0' ? 10 : k[1] - '0';
            ev = (e200_key_event){(e200_key)(E200_KEY_F1 + f - 1), 0, 0};
            k++;
        }
        if (*k == ' ') continue;
        e200_calc_host_app.key(&a, &ev);
    }
    e200_calc_host_app.render(&a, fb);
    e200_calc_app_free(&a);
}

#define CALC_KEYS "1623N3 2E1.25/ 85.3E27%N+2 1.5eL3"
/* The Solver's catalog with a named equation and another. */
#define SOLVE_KEYS "`PPSY*L*W/9=COST@0<CarpetE>]V=L*W*H@0"
/* The plot conditions of the Guide's example. */
#define PLOT_KEYS "`x^2+10*x=75@0@0"
/* Set Custom Keys: F2 CFlows, F3 Solver, F5 PI, F6 RND. */
#define CUSTOM_KEYS ";c\tc\ts\t\tp\trr"
/* Cash Flows and List Stat with the Guide's examples. */
#define CF_KEYS "{1@9 80000LE5000E4500E5500E4000E115000E 10.5@8"
#define ST_KEYS "}@4 2E1400E1E920E3E1100E5E2265E5E2890E4E2200E"

/* The network states the icons are drawn in, by number; 0 is none. 6 and
 * 7 add the power state's icon, short idle and deep standby; 8 and 9 a
 * Bluetooth keyboard connected. */
static const struct {
    e200_net_status net;
    uint64_t now_ms; /* picks the step of joining's animation */
    e200_power_icon power;
    bool keyboard;
} nets[] = {
    {{E200_WIFI_NONE, 0, E200_TAILNET_NONE}, 0, E200_POWER_AWAKE, false},
    {{E200_WIFI_UP, -62, E200_TAILNET_UP}, 0, E200_POWER_AWAKE, false},
    {{E200_WIFI_LOST, 0, E200_TAILNET_JOINING}, 0, E200_POWER_AWAKE, false},
    {{E200_WIFI_OFF, 0, E200_TAILNET_NONE}, 0, E200_POWER_AWAKE, false},
    {{E200_WIFI_CONNECTING, 0, E200_TAILNET_FAILED}, 400, E200_POWER_AWAKE, false},
    {{E200_WIFI_UP, -50, E200_TAILNET_NONE}, 0, E200_POWER_AWAKE, false},
    {{E200_WIFI_UP, -62, E200_TAILNET_NONE}, 0, E200_POWER_IDLE, false},
    {{E200_WIFI_OFF, 0, E200_TAILNET_NONE}, 0, E200_POWER_STANDBY, false},
    {{E200_WIFI_UP, -62, E200_TAILNET_UP}, 0, E200_POWER_AWAKE, true},
    {{E200_WIFI_UP, -62, E200_TAILNET_NONE}, 0, E200_POWER_IDLE, true},
};

static bool render(screen kind, const char *display, int font_px, int net, e200_fb_format format,
                   e200_fb *out)
{
    e200_indicator_update(NULL, 0);
    e200_indicator_power(E200_POWER_AWAKE);
    if (net > 0) {
        e200_indicator_update(&nets[net].net, nets[net].now_ms);
        e200_indicator_power(nets[net].power);
        e200_indicator_keyboard(nets[net].keyboard);
    }
    e200_display_profile p;
    e200_fb fb;
    if (!e200_profile_parse(display, &p)) return 0;
    if (format == E200_FB_FORMAT_GREY2
            ? e200_fb_init_format(&fb, format, storage, sizeof storage, p.width, p.height) != 0
            : e200_fb_init_format(&fb, format, (uint8_t *)storage565, sizeof storage565, p.width,
                                  p.height) != 0)
        return 0;

    if (kind == SCREEN_DEMO)
        render_demo(&fb, &p, font_px);
    else if (kind == SCREEN_EDITOR) {
        if (!render_editor(&fb, &p, font_px, kind)) return 0;
    } else if (kind == SCREEN_MENU || kind == SCREEN_FIND || kind == SCREEN_REPLACE ||
               kind == SCREEN_EXIT || kind == SCREEN_VIEW || kind == SCREEN_SIZE) {
        if (!render_editor(&fb, &p, font_px, kind)) return 0;
    } else if (kind == SCREEN_GHOST) {
        if (!render_ghost(&fb, &p, font_px)) return 0;
    } else if (kind == SCREEN_IME) {
        if (!render_ime(&fb, &p, font_px, false)) return 0;
    } else if (kind == SCREEN_OFFER) {
        if (!render_ime(&fb, &p, font_px, true)) return 0;
    } else if (kind == SCREEN_TERM_SETUP || kind == SCREEN_TERM || kind == SCREEN_TERM_HOSTS ||
               kind == SCREEN_TERM_END || kind == SCREEN_TERM_HELP) {
        if (!render_term(&fb, &p, font_px,
                         kind == SCREEN_TERM || kind == SCREEN_TERM_END || kind == SCREEN_TERM_HELP,
                         kind == SCREEN_TERM_HOSTS, kind == SCREEN_TERM_END,
                         kind == SCREEN_TERM_HELP))
            return 0;
    } else if (kind == SCREEN_LAUNCHER) {
        if (!render_launcher(&fb, &p, font_px, false)) return 0;
    } else if (kind == SCREEN_LAUNCHER_MENU) {
        if (!render_launcher(&fb, &p, font_px, true)) return 0;
    } else if (kind == SCREEN_FILER || kind == SCREEN_FILER_COPY || kind == SCREEN_FILER_VIEW ||
               kind == SCREEN_FILER_TREE || kind == SCREEN_FILER_RESULTS ||
               kind == SCREEN_FILER_BACKUP || kind == SCREEN_FILER_CONNECT) {
        if (!render_filer(&fb, &p, font_px, kind)) return 0;
    } else if (kind == SCREEN_CALC_MENU) {
        render_calc(&fb, &p, font_px, CALC_KEYS " !o");
    } else if (kind == SCREEN_CALC_FORMAT) {
        render_calc(&fb, &p, font_px, CALC_KEYS " !on");
    } else if (kind == SCREEN_CALC) {
        render_calc(&fb, &p, font_px, CALC_KEYS);
    } else if (kind == SCREEN_CALC_REGS) {
        render_calc(&fb, &p, font_px, CALC_KEYS " !omtEn+"); /* no Show Stack */
    } else if (kind == SCREEN_CALC_ERROR) {
        render_calc(&fb, &p, font_px, CALC_KEYS " E2Lz");
    } else if (kind == SCREEN_CALC_INFO) {
        render_calc(&fb, &p, font_px, "9e99E*");
    } else if (kind == SCREEN_CALC_NOTE) {
        render_calc(&fb, &p, font_px, CALC_KEYS " E42N7");
    } else if (kind == SCREEN_CALC_MATH) { /* page 3 with its values */
        render_calc(&fb, &p, font_px, CALC_KEYS " E#@0@0 3@6 4@7 @8");
    } else if (kind == SCREEN_CALC_BUS) {
        render_calc(&fb, &p, font_px, CALC_KEYS " E&100@3 110@4 @5");
    } else if (kind == SCREEN_CALC_TVM) { /* the Guide's car loan */
        render_calc(&fb, &p, font_px, CALC_KEYS " E$36@6 10.5@7 8750@8 0@0 @9");
    } else if (kind == SCREEN_CALC_AMORT) { /* a year of the Guide's mortgage */
        render_calc(&fb, &p, font_px, CALC_KEYS " E$360@6 12.5@7 65000@8 0@0 @9@2@2");
    } else if (kind == SCREEN_CALC_ICONV) {
        render_calc(&fb, &p, font_px, CALC_KEYS " E$@3 365@3 13.6@4");
    } else if (kind == SCREEN_CALC_DATE) {
        render_calc(&fb, &p, font_px, CALC_KEYS " E~1996.0704@3 1997.0923@4 @5");
    } else if (kind == SCREEN_SOLVE_CATALOG) {
        render_calc(&fb, &p, font_px, SOLVE_KEYS);
    } else if (kind == SCREEN_SOLVE_CALC) { /* the Guide's carpet */
        render_calc(&fb, &p, font_px, SOLVE_KEYS "[@9 22.5@2 12@3 9@4 @5");
    } else if (kind == SCREEN_SOLVE_EDIT) {
        render_calc(&fb, &p, font_px, SOLVE_KEYS "]Y=@2@2X");
    } else if (kind == SCREEN_SOLVE_SIDES) { /* least, not 0 */
        render_calc(&fb, &p, font_px, SOLVE_KEYS "]B=X*X-2*X+2@0@9 0@2 2.2@3 @3");
    } else if (kind == SCREEN_PLOT_CONDS) { /* the Guide's x^2 + 10x = 75 (19-39) */
        render_calc(&fb, &p, font_px, PLOT_KEYS);
    } else if (kind == SCREEN_PLOT) { /* Auto */
        render_calc(&fb, &p, font_px, PLOT_KEYS "@3");
    } else if (kind == SCREEN_PLOT_ROOT) { /* Z-Out, the cursor left, Solve */
        render_calc(&fb, &p, font_px, PLOT_KEYS "@3@4<<<<<<<<@9");
    } else if (kind == SCREEN_CFLOW) { /* the Guide's 15-4, IRR%/YR */
        render_calc(&fb, &p, font_px, CF_KEYS "@4");
    } else if (kind == SCREEN_CFLOW_PLOT) {
        render_calc(&fb, &p, font_px, CF_KEYS "@0@3");
    } else if (kind == SCREEN_STAT_EDIT) { /* the Guide's 17-6 */
        render_calc(&fb, &p, font_px, ST_KEYS "[[");
    } else if (kind == SCREEN_STATS) {
        render_calc(&fb, &p, font_px, ST_KEYS "@9@3");
    } else if (kind == SCREEN_FCAST) {
        render_calc(&fb, &p, font_px, ST_KEYS "@8 7@2@3");
    } else if (kind == SCREEN_SUMS) {
        render_calc(&fb, &p, font_px, ST_KEYS "@8@8");
    } else if (kind == SCREEN_STAT_PLOT) {
        render_calc(&fb, &p, font_px, ST_KEYS "@8@9@3");
    } else if (kind == SCREEN_CONV_SELECT) {
        render_calc(&fb, &p, font_px, "|");
    } else if (kind == SCREEN_CONV) { /* the Guide's 16-4: a mile */
        render_calc(&fb, &p, font_px, "|lE1@2");
    } else if (kind == SCREEN_CONV_CUR) { /* the Guide's 16-2: 20 Pounds */
        render_calc(&fb, &p, font_px, "|cE20@8");
    } else if (kind == SCREEN_CUR_EDIT) {
        render_calc(&fb, &p, font_px, "|cE@2]]");
    } else if (kind == SCREEN_CONV_TEMP) {
        render_calc(&fb, &p, font_px, "|tE100@3");
    } else if (kind == SCREEN_CUSTOM_KEYS) {
        render_calc(&fb, &p, font_px, CUSTOM_KEYS);
    } else if (kind == SCREEN_STARTUP) {
        render_calc(&fb, &p, font_px, ";s]]]");
    } else if (kind == SCREEN_CUSTOM) {
        render_calc(&fb, &p, font_px, CUSTOM_KEYS "@0 2@5@6");
    } else if (kind == SCREEN_CALC_MODES) {
        render_calc(&fb, &p, font_px, CALC_KEYS " #!om");
    } else if (kind == SCREEN_CHAT || kind == SCREEN_CHAT_NOTE || kind == SCREEN_CHAT_QUOTE) {
        if (!render_chat(&fb, &p, font_px, kind)) return 0;
    } else if (kind == SCREEN_CALC_TYPING) {
        render_calc(&fb, &p, font_px, "1234567.5L");
    } else if (!render_lists(&fb, &p, font_px, kind))
        return 0;

    e200_indicator_update(NULL, 0);
    e200_indicator_power(E200_POWER_AWAKE);
    *out = fb;
    return true;
}

/* Pixels whose shade differs between two framebuffers of the same size. */
static long shade_diff(const e200_fb *a, const e200_fb *b)
{
    long n = 0;
    for (int y = 0; y < a->height; y++)
        for (int x = 0; x < a->width; x++)
            n += e200_fb_get_shade(a, x, y) != e200_fb_get_shade(b, x, y);
    return n;
}

int main(void)
{
    static const struct {
        screen kind;
        const char *display;
        int font_px;
        int net; /* the network icons: an index into nets, 0 for none */
    } cases[] = {
        {SCREEN_MENU, "640x200", 16, 0},   {SCREEN_MENU, "320x240", 16, 0},
        {SCREEN_MENU, "640x200", 8, 0},    {SCREEN_MENU, "800x480", 16, 0},
        {SCREEN_FIND, "640x200", 16, 0},   {SCREEN_FIND, "320x240", 16, 0},
        {SCREEN_REPLACE, "640x200", 16, 0}, {SCREEN_REPLACE, "320x240", 16, 0},
        {SCREEN_REPLACE, "800x480", 12, 0},
        {SCREEN_EXIT, "640x200", 16, 0},   {SCREEN_EXIT, "320x240", 16, 0},
        {SCREEN_VIEW, "640x200", 16, 0},   {SCREEN_VIEW, "320x240", 16, 0},
        {SCREEN_VIEW, "800x480", 12, 0},   {SCREEN_SIZE, "320x240", 16, 0},
        {SCREEN_CALC_MENU, "320x240", 16, 0}, {SCREEN_CALC_FORMAT, "320x240", 16, 0},
        {SCREEN_CALC_FORMAT, "640x200", 16, 0}, {SCREEN_LAUNCHER_MENU, "320x240", 16, 0},
        {SCREEN_HELP, "800x480", 12, 0},
        {SCREEN_FILER, "640x200", 16, 0}, {SCREEN_FILER, "320x240", 16, 0},
        {SCREEN_FILER, "800x480", 16, 0}, {SCREEN_FILER, "640x200", 8, 0},
        {SCREEN_FILER_COPY, "640x200", 16, 0}, {SCREEN_FILER_COPY, "320x240", 16, 0},
        {SCREEN_FILER_VIEW, "320x240", 16, 0}, {SCREEN_FILER_VIEW, "640x200", 16, 0},
        {SCREEN_FILER_TREE, "640x200", 16, 0}, {SCREEN_FILER_TREE, "320x240", 16, 0},
        {SCREEN_FILER_TREE, "800x480", 16, 0}, {SCREEN_FILER_RESULTS, "640x200", 16, 0},
        {SCREEN_FILER_RESULTS, "320x240", 16, 0}, {SCREEN_FILER_BACKUP, "320x240", 16, 0},
        {SCREEN_FILER_BACKUP, "640x200", 16, 0},
        {SCREEN_FILER_CONNECT, "640x200", 16, 0}, {SCREEN_FILER_CONNECT, "320x240", 16, 0},
        {SCREEN_DEMO, "640x200", 16, 0},   {SCREEN_DEMO, "640x200", 12, 0},
        {SCREEN_DEMO, "640x480", 16, 0},   {SCREEN_DEMO, "792x272", 16, 0},
        {SCREEN_DEMO, "640x172", 14, 0},   {SCREEN_DEMO, "400x300", 16, 0},
        {SCREEN_EDITOR, "640x200", 16, 0}, {SCREEN_EDITOR, "640x480", 16, 0},
        {SCREEN_EDITOR, "400x300", 16, 0}, {SCREEN_EDITOR, "640x200", 12, 0},
        {SCREEN_EDITOR, "640x480", 12, 0}, {SCREEN_BROWSER, "640x200", 16, 0},
        {SCREEN_SWITCHER, "640x200", 16, 0}, {SCREEN_BROWSER, "400x300", 16, 0},
        {SCREEN_GHOST, "640x200", 16, 0},  {SCREEN_GHOST, "640x200", 12, 0},
        {SCREEN_GHOST, "400x300", 16, 0},
        {SCREEN_DEMO, "640x200", 8, 0},    {SCREEN_EDITOR, "640x200", 8, 0},
        {SCREEN_BROWSER, "640x200", 8, 0}, {SCREEN_SWITCHER, "640x200", 8, 0},
        {SCREEN_GHOST, "640x200", 8, 0},   {SCREEN_EDITOR, "400x300", 8, 0},
        {SCREEN_DEMO, "640x200", 10, 0},   {SCREEN_EDITOR, "640x200", 10, 0},
        {SCREEN_BROWSER, "640x200", 10, 0}, {SCREEN_SWITCHER, "640x200", 10, 0},
        {SCREEN_GHOST, "640x200", 10, 0},
        {SCREEN_DEMO, "800x480", 16, 0},   {SCREEN_EDITOR, "800x480", 16, 0},
        {SCREEN_EDITOR, "800x480", 12, 0},
        {SCREEN_IME, "640x200", 16, 0},    {SCREEN_IME, "640x200", 12, 0},
        {SCREEN_IME, "640x200", 8, 0},     {SCREEN_IME, "400x300", 16, 0},
        {SCREEN_OFFER, "640x200", 16, 0},  {SCREEN_OFFER, "640x200", 8, 0},
        {SCREEN_OFFER, "400x300", 16, 0},
        {SCREEN_TERM_SETUP, "640x200", 16, 0}, {SCREEN_TERM_SETUP, "400x300", 16, 0},
        {SCREEN_TERM, "640x200", 16, 0},   {SCREEN_TERM, "640x200", 12, 0},
        {SCREEN_TERM, "640x200", 8, 0},    {SCREEN_TERM, "400x300", 16, 0},
        {SCREEN_TERM, "800x480", 16, 0},
        {SCREEN_TERM_HOSTS, "640x200", 16, 0}, {SCREEN_TERM_HOSTS, "640x200", 8, 0},
        {SCREEN_TERM_HOSTS, "400x300", 16, 0},
        {SCREEN_DEMO, "320x240", 16, 0},   {SCREEN_EDITOR, "320x240", 16, 0},
        {SCREEN_EDITOR, "320x240", 12, 0}, {SCREEN_BROWSER, "320x240", 16, 0},
        {SCREEN_IME, "320x240", 16, 0},    {SCREEN_OFFER, "320x240", 16, 0},
        {SCREEN_TERM, "320x240", 16, 0},   {SCREEN_SWITCHER, "320x240", 16, 0},
        {SCREEN_HELP, "320x240", 16, 0},   {SCREEN_HELP, "640x200", 16, 0},
        {SCREEN_TERM_SETUP, "320x240", 16, 0},
        {SCREEN_TERM_END, "320x240", 16, 0}, {SCREEN_TERM_END, "640x200", 16, 0},
        {SCREEN_LAUNCHER, "320x240", 16, 0}, {SCREEN_LAUNCHER, "640x200", 16, 0},
        {SCREEN_LAUNCHER, "640x480", 16, 0}, {SCREEN_LAUNCHER, "640x200", 8, 0},
        {SCREEN_EDITOR, "320x240", 16, 1}, {SCREEN_EDITOR, "320x240", 16, 2},
        {SCREEN_TERM, "320x240", 16, 1},   {SCREEN_LAUNCHER, "320x240", 16, 1},
        {SCREEN_EDITOR, "640x200", 8, 3},  {SCREEN_EDITOR, "640x480", 12, 4},
        {SCREEN_TERM, "640x200", 16, 5},   {SCREEN_EDITOR, "640x200", 10, 1},
        {SCREEN_EDITOR, "800x480", 14, 2}, {SCREEN_HELP, "640x200", 16, 5},
        {SCREEN_EDITOR, "792x272", 16, 6}, {SCREEN_EDITOR, "792x272", 16, 7},
        {SCREEN_EDITOR, "640x480", 12, 7}, {SCREEN_EDITOR, "640x480", 12, 6},
        {SCREEN_EDITOR, "792x272", 16, 8}, {SCREEN_EDITOR, "792x272", 16, 9},
        {SCREEN_EDITOR, "640x480", 12, 8}, {SCREEN_EDITOR, "640x480", 8, 8},
        {SCREEN_TERM_HELP, "320x240", 16, 1}, {SCREEN_TERM_HELP, "640x200", 16, 0},
        {SCREEN_CALC, "320x240", 16, 1},   {SCREEN_CALC, "640x200", 16, 0},
        {SCREEN_CALC, "400x300", 16, 0},   {SCREEN_CALC, "640x200", 8, 0},
        {SCREEN_CALC, "800x480", 16, 0},   {SCREEN_CALC_REGS, "320x240", 16, 0},
        {SCREEN_CALC_REGS, "640x200", 16, 0}, {SCREEN_CALC_ERROR, "320x240", 16, 0},
        {SCREEN_CALC_ERROR, "640x200", 16, 0}, {SCREEN_CALC_INFO, "640x200", 16, 0},
        {SCREEN_CALC_NOTE, "320x240", 16, 0},  {SCREEN_CALC_TYPING, "320x240", 16, 0},
        {SCREEN_CALC_MATH, "320x240", 16, 0},  {SCREEN_CALC_MATH, "640x200", 16, 0},
        {SCREEN_CALC_MATH, "800x480", 16, 0},  {SCREEN_CALC_MODES, "320x240", 16, 0},
        {SCREEN_CALC_BUS, "320x240", 16, 0},   {SCREEN_CALC_BUS, "640x200", 16, 0},
        {SCREEN_CALC_TVM, "320x240", 16, 0},   {SCREEN_CALC_TVM, "640x200", 16, 0},
        {SCREEN_CALC_AMORT, "320x240", 16, 0}, {SCREEN_CALC_AMORT, "800x480", 16, 0},
        {SCREEN_CALC_ICONV, "320x240", 16, 0}, {SCREEN_CALC_DATE, "320x240", 16, 0},
        {SCREEN_CALC_DATE, "640x200", 16, 0},
        {SCREEN_SOLVE_CATALOG, "320x240", 16, 0}, {SCREEN_SOLVE_CATALOG, "640x200", 16, 0},
        {SCREEN_SOLVE_CALC, "320x240", 16, 0}, {SCREEN_SOLVE_CALC, "640x200", 16, 0},
        {SCREEN_SOLVE_CALC, "800x480", 16, 0}, {SCREEN_SOLVE_EDIT, "320x240", 16, 0},
        {SCREEN_SOLVE_SIDES, "320x240", 16, 0},
        {SCREEN_PLOT_CONDS, "320x240", 16, 0}, {SCREEN_PLOT_CONDS, "800x480", 16, 0},
        {SCREEN_PLOT, "320x240", 16, 0},   {SCREEN_PLOT, "640x200", 16, 0},
        {SCREEN_PLOT, "800x480", 16, 0},   {SCREEN_PLOT_ROOT, "320x240", 16, 0},
        {SCREEN_PLOT_ROOT, "640x200", 16, 0},
        {SCREEN_CFLOW, "320x240", 16, 0},  {SCREEN_CFLOW, "800x480", 16, 0},
        {SCREEN_CFLOW, "640x200", 16, 0},  {SCREEN_CFLOW_PLOT, "320x240", 16, 0},
        {SCREEN_STAT_EDIT, "320x240", 16, 0}, {SCREEN_STAT_EDIT, "640x200", 16, 0},
        {SCREEN_STATS, "320x240", 16, 0},  {SCREEN_FCAST, "800x480", 16, 0},
        {SCREEN_FCAST, "320x240", 16, 0},  {SCREEN_SUMS, "320x240", 16, 0},
        {SCREEN_STAT_PLOT, "320x240", 16, 0},
        {SCREEN_CONV_SELECT, "320x240", 16, 0}, {SCREEN_CONV, "320x240", 16, 0},
        {SCREEN_CONV, "800x480", 16, 0},   {SCREEN_CONV_CUR, "320x240", 16, 0},
        {SCREEN_CONV_CUR, "640x200", 16, 0}, {SCREEN_CUR_EDIT, "800x480", 16, 0},
        {SCREEN_CUR_EDIT, "320x240", 16, 0}, {SCREEN_CONV_TEMP, "320x240", 16, 0},
        {SCREEN_CUSTOM_KEYS, "320x240", 16, 0}, {SCREEN_CUSTOM_KEYS, "640x200", 16, 0},
        {SCREEN_STARTUP, "320x240", 16, 0}, {SCREEN_CUSTOM, "320x240", 16, 0},
        {SCREEN_CUSTOM, "800x480", 16, 0},
        {SCREEN_CHAT, "320x240", 16, 1},   {SCREEN_CHAT, "640x200", 16, 1},
        {SCREEN_CHAT, "800x480", 16, 1},   {SCREEN_CHAT_NOTE, "800x480", 16, 1},
        {SCREEN_CHAT_QUOTE, "320x240", 16, 1},
        /* The Tab5's profile (1280x720 drawn with doubled pixels). */
        {SCREEN_DEMO, "640x360", 16, 0},   {SCREEN_EDITOR, "640x360", 16, 0},
        {SCREEN_EDITOR, "640x360", 12, 0}, {SCREEN_MENU, "640x360", 16, 0},
        {SCREEN_FIND, "640x360", 16, 0},   {SCREEN_REPLACE, "640x360", 16, 0},
        {SCREEN_VIEW, "640x360", 16, 0},   {SCREEN_HELP, "640x360", 16, 0},
        {SCREEN_SWITCHER, "640x360", 16, 0}, {SCREEN_BROWSER, "640x360", 16, 0},
        {SCREEN_GHOST, "640x360", 16, 0},  {SCREEN_IME, "640x360", 16, 0},
        {SCREEN_LAUNCHER, "640x360", 16, 1}, {SCREEN_FILER, "640x360", 16, 0},
        {SCREEN_TERM, "640x360", 16, 0},   {SCREEN_CALC, "640x360", 16, 0},
        {SCREEN_CALC_MATH, "640x360", 16, 0}, {SCREEN_PLOT, "640x360", 16, 0},
        {SCREEN_CHAT, "640x360", 16, 1},
        /* The note's text at 20 dots, the test font's face; the bars, the
         * dialogs and the candidates at 16. */
        {SCREEN_EDITOR, "320x240", 20, 0}, {SCREEN_VIEW, "640x200", 20, 0},
        {SCREEN_SIZE, "320x240", 20, 0},   {SCREEN_IME, "320x240", 20, 0},
        {SCREEN_IME, "640x360", 20, 0},    {SCREEN_FIND, "640x360", 20, 0},
    };
    static const char *const kind_names[] = {"demo", "editor", "files", "switcher", "ghost", "ime", "offer",
                                           "termsetup", "term", "termhosts", "help", "termend", "launcher",
                                           "termhelp", "calc", "calcregs", "calcerror",
                                           "calcinfo", "calcnote", "calctyping", "menu", "find", "replace", "exit", "view", "size", "calcmenu", "calcformat", "launchermenu", "filer", "filercopy", "filerview", "filertree", "filerresults", "filerbackup", "filerconnect", "calcmath", "calcmodes", "calcbus", "calctvm", "calcamort", "calciconv", "calcdate", "solvecat", "solvecalc", "solveedit", "solvesides", "plotconds", "plot", "plotroot", "cflow", "cflowplot", "statedit", "stats", "fcast", "sums", "statplot", "convselect", "conv", "convcur", "curedit", "convtemp", "customkeys", "startup", "custom", "chat", "chatnote", "chatquote"};
    int update = getenv("E200_UPDATE_GOLDEN") != NULL;
    /* The test font's faces, for the sizes above 16 only, so that the
     * other screens are the bitmap fonts' alone. */
    static e200_fonts fonts;
    void *font_file = NULL;
    FILE *ff = fopen(E200_TEST_FONTS, "rb");
    long font_len = -1;
    if (ff && fseek(ff, 0, SEEK_END) == 0) font_len = ftell(ff);
    if (ff && font_len > 0 && fseek(ff, 0, SEEK_SET) == 0 && (font_file = malloc((size_t)font_len)))
        if (fread(font_file, 1, (size_t)font_len, ff) != (size_t)font_len) font_len = -1;
    if (ff) fclose(ff);
    CHECK(font_file && font_len > 0 &&
          e200_fonts_load(&fonts, font_file, (size_t)font_len, E200_FONTS_CHECK_CRC, 0) == 0);

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        e200_font_use(cases[i].font_px > E200_FONT_BITMAP_MAX ? &fonts : NULL);
        char name[64], golden[512], out[128];
        snprintf(name, sizeof name, "%s_%s_%d",
                 kind_names[cases[i].kind], cases[i].display,
                 cases[i].font_px);
        if (cases[i].net > 0)
            snprintf(name + strlen(name), sizeof name - strlen(name), "_net%d", cases[i].net);
        snprintf(golden, sizeof golden, "%s/%s.png", E200_GOLDEN_DIR, name);
        snprintf(out, sizeof out, "%s.actual.png", name);

        e200_fb fb, fb565;
        bool ok = render(cases[i].kind, cases[i].display, cases[i].font_px, cases[i].net,
                         E200_FB_FORMAT_RGB565, &fb565);
        CHECK(ok);
        ok = ok && render(cases[i].kind, cases[i].display, cases[i].font_px, cases[i].net,
                          E200_FB_FORMAT_GREY2, &fb);
        CHECK(ok);
        if (!ok) continue;
        long mixed = shade_diff(&fb, &fb565);
        if (mixed) fprintf(stderr, "FAIL %s: %ld pixels of another shade in RGB565\n", name, mixed);
        CHECK_EQ(mixed, 0);

        if (update) {
            CHECK_EQ(e200_png_write(&fb, golden), 0);
            printf("updated %s\n", golden);
            continue;
        }

        int gw = 0, gh = 0;
        uint8_t *expected = NULL;
        check_count++;
        if (e200_png_read_rgb(golden, &gw, &gh, &expected) != 0) {
            check_failures++;
            fprintf(stderr, "FAIL %s: no reference image at %s\n", name, golden);
            e200_png_write(&fb, out);
            continue;
        }
        e200_png_fb_rgb(&fb, actual_rgb);
        long differ = 0;
        if (gw == fb.width && gh == fb.height)
            for (size_t k = 0, n = (size_t)gw * (size_t)gh; k < n; k++)
                differ += memcmp(expected + 3 * k, actual_rgb + 3 * k, 3) != 0;
        free(expected);
        if (gw != fb.width || gh != fb.height || differ) {
            check_failures++;
            e200_png_write(&fb, out);
            fprintf(stderr, "FAIL %s: %ld pixels differ from %s; actual output written to %s\n",
                    name, differ, golden, out);
        }
    }
    e200_font_use(NULL);
    e200_fonts_free(&fonts);
    free(font_file);
    return check_report("test_render");
}
