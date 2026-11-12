/* Render the demo screen for several panels and compare each result with a
 * reference image in tests/golden.
 *
 * To accept new output as the reference, run with E200_UPDATE_GOLDEN=1 and
 * review the changed images before committing them. */
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "e200/demo.h"

#ifndef E200_GOLDEN_DIR
#error "E200_GOLDEN_DIR must be defined by the build"
#endif

#define MAX_IMAGE (32 + (1024 / 8) * 768)

static uint8_t storage[(1024 / 8) * 768];
static uint8_t actual[MAX_IMAGE];
static uint8_t expected[MAX_IMAGE + 1];

static size_t render(const char *display, int font_px)
{
    e200_display_profile p;
    e200_fb fb;
    if (!e200_profile_parse(display, &p)) return 0;
    if (e200_fb_init(&fb, storage, sizeof storage, p.width, p.height) != 0) return 0;

    e200_demo_state st;
    e200_demo_state_init(&st, &p);
    st.font_px = font_px;
    /* A fixed state, so the image covers typed text and the key line. */
    static const char typed[] = "abc \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E"; /* abc + 3 kanji */
    memcpy(st.typed, typed, sizeof typed);
    st.typed_len = sizeof typed - 1;
    st.have_last_key = true;
    st.last_key = (e200_key_event){E200_KEY_F2, 0, E200_MOD_SHIFT};

    e200_demo_render(&fb, &p, &st);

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
        const char *display;
        int font_px;
    } cases[] = {
        {"640x200", 16}, {"640x200", 12}, {"640x480", 16},
        {"792x272", 16}, {"640x172", 14}, {"400x300", 16},
    };
    int update = getenv("E200_UPDATE_GOLDEN") != NULL;

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char name[64], golden[512], out[128];
        snprintf(name, sizeof name, "demo_%s_%d", cases[i].display, cases[i].font_px);
        snprintf(golden, sizeof golden, "%s/%s.pbm", E200_GOLDEN_DIR, name);
        snprintf(out, sizeof out, "%s.actual.pbm", name);

        size_t len = render(cases[i].display, cases[i].font_px);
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
