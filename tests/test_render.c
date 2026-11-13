/* Render fixed screens for several panels and compare each result with a
 * reference image in tests/golden.
 *
 * To accept new output as the reference, run with E200_UPDATE_GOLDEN=1 and
 * review the changed images before committing them. */
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "e200/app.h"
#include "e200/demo.h"

#ifndef E200_GOLDEN_DIR
#error "E200_GOLDEN_DIR must be defined by the build"
#endif

#define MAX_IMAGE (32 + (1024 / 8) * 768)

static uint8_t storage[(1024 / 8) * 768];
static uint8_t actual[MAX_IMAGE];
static uint8_t expected[MAX_IMAGE + 1];

typedef enum { SCREEN_DEMO, SCREEN_EDITOR } screen;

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
    "A very long word: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa end.\n";

static bool render_editor(e200_fb *fb, const e200_display_profile *p, int font_px)
{
    static e200_app app;
    e200_display_profile profile = *p;
    profile.default_font_px = (uint8_t)font_px;
    /* The path is never written: the document comes from editor_text. */
    if (!e200_app_open(&app, &profile, "render-fixture-not-on-disk.md")) return false;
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

    e200_app_render(&app, fb);
    e200_app_close(&app);
    return true;
}

static size_t render(screen kind, const char *display, int font_px)
{
    e200_display_profile p;
    e200_fb fb;
    if (!e200_profile_parse(display, &p)) return 0;
    if (e200_fb_init(&fb, storage, sizeof storage, p.width, p.height) != 0) return 0;

    if (kind == SCREEN_DEMO)
        render_demo(&fb, &p, font_px);
    else if (!render_editor(&fb, &p, font_px))
        return 0;

    int n = snprintf((char *)actual, 32, "P4\n%u %u\n", (unsigned)fb.width, (unsigned)fb.height);
    size_t body = (size_t)fb.stride * fb.height;
    memcpy(actual + n, fb.bits, body);
    return (size_t)n + body;
}

static int write_file(const char *path, const uint8_t *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int ok = fwrite(data, 1, len, f) == len;
    return (fclose(f) == 0 && ok) ? 0 : -1;
}

int main(void)
{
    static const struct {
        screen kind;
        const char *display;
        int font_px;
    } cases[] = {
        {SCREEN_DEMO, "640x200", 16},   {SCREEN_DEMO, "640x200", 12},
        {SCREEN_DEMO, "640x480", 16},   {SCREEN_DEMO, "792x272", 16},
        {SCREEN_DEMO, "640x172", 14},   {SCREEN_DEMO, "400x300", 16},
        {SCREEN_EDITOR, "640x200", 16}, {SCREEN_EDITOR, "640x480", 16},
        {SCREEN_EDITOR, "400x300", 16}, {SCREEN_EDITOR, "640x200", 12},
    };
    int update = getenv("E200_UPDATE_GOLDEN") != NULL;

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char name[64], golden[512], out[128];
        snprintf(name, sizeof name, "%s_%s_%d",
                 cases[i].kind == SCREEN_DEMO ? "demo" : "editor", cases[i].display,
                 cases[i].font_px);
        snprintf(golden, sizeof golden, "%s/%s.pbm", E200_GOLDEN_DIR, name);
        snprintf(out, sizeof out, "%s.actual.pbm", name);

        size_t len = render(cases[i].kind, cases[i].display, cases[i].font_px);
        CHECK(len > 0);
        if (len == 0) continue;

        if (update) {
            CHECK_EQ(write_file(golden, actual, len), 0);
            printf("updated %s\n", golden);
            continue;
        }

        FILE *f = fopen(golden, "rb");
        if (!f) {
            check_count++;
            check_failures++;
            fprintf(stderr, "FAIL %s: no reference image at %s\n", name, golden);
            write_file(out, actual, len);
            continue;
        }
        size_t got = fread(expected, 1, sizeof expected, f);
        fclose(f);
        if (got != len || memcmp(expected, actual, len) != 0) {
            check_count++;
            check_failures++;
            write_file(out, actual, len);
            fprintf(stderr, "FAIL %s: differs from %s; actual output written to %s\n", name,
                    golden, out);
        } else {
            check_count++;
        }
    }
    return check_report("test_render");
}
