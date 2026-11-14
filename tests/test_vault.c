#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "e200/app.h"
#include "e200/grid.h"
#include "e200/markdown.h"
#include "e200/vault.h"

#define D E200_ATTR_DIM
#define B E200_ATTR_BOLD
#define U E200_ATTR_UNDERLINE

/* ---- Markdown ----------------------------------------------------------- */

/* Check a line's styling against a picture of it: one character per byte,
 * '.' plain, 'd' dim, 'b' bold, 'u' underline. */
static void expect_style(const char *line, bool in_code, const char *picture)
{
    size_t len = strlen(line);
    uint8_t attrs[256];
    char got[257];
    CHECK_EQ(strlen(picture), len);
    if (len >= sizeof attrs || strlen(picture) != len) return;
    e200_md_style_line(line, len, in_code, attrs);
    for (size_t i = 0; i < len; i++)
        got[i] = attrs[i] == 0 ? '.' : attrs[i] == D ? 'd' : attrs[i] == B ? 'b' :
                 attrs[i] == U ? 'u' : '?';
    got[len] = '\0';
    if (strcmp(got, picture) != 0) {
        check_failures++;
        fprintf(stderr, "FAIL style of \"%s\"\n  expected %s\n  got      %s\n", line, picture, got);
    }
    check_count++;
}

static void test_md_style(void)
{
    expect_style("# Title", false,          "dbbbbbb");
    expect_style("### Deep", false,         "dddbbbbb");
    expect_style("#hashtag", false,         "........");
    expect_style("####### seven", false,    ".............");
    expect_style("plain text", false,       "..........");
    expect_style("a **bold** b", false,     "..ddbbbbdd..");
    expect_style("a __bold__ b", false,     "..ddbbbbdd..");
    expect_style("an *em* word", false,     "...duud.....");
    expect_style("_em_ x", false,           "duud..");
    expect_style("snake_case_name", false,  "...............");
    expect_style("2 * 3 * 4", false,        ".........");
    expect_style("**open only", false,      "...........");
    expect_style("\\*not em\\*", false,     "..........");
    expect_style("a `c*d*e` b", false,      "..d.....d..");
    expect_style("- item", false,           "d.....");
    expect_style("* item *x*", false,       "d......dud");
    expect_style("  + item", false,         "..d.....");
    expect_style("12. item", false,         "ddd.....");
    expect_style("> quote", false,          "d......");
    expect_style("---", false,              "ddd");
    expect_style("* * *", false,            "ddddd");
    expect_style("--", false,               "..");
    expect_style("- [x] done", false,       "d.........");
    expect_style("[[Note|shown]] x", false, "dduuuuuuuuuudd..");
    expect_style("[t](u) x", false,         "dudd.d..");
    expect_style("[x] no link", false,      "...........");
    /* Multi-byte text is styled byte for byte: two kanji are six bytes. */
    expect_style("**\xE5\xA4\xAA\xE5\xAD\x97**", false, "ddbbbbbbdd");
    /* Inside a fenced block nothing is styled, the fence lines included. */
    expect_style("**x** [[y]]", true,       "...........");
    expect_style("```c", true,              "....");

    CHECK(e200_md_is_fence("```", 3));
    CHECK(e200_md_is_fence("~~~text", 7));
    CHECK(e200_md_is_fence("   ```", 6));
    CHECK(!e200_md_is_fence("    ```", 7)); /* four spaces: indented code */
    CHECK(!e200_md_is_fence("``", 2));
    CHECK(!e200_md_is_fence("", 0));
    CHECK(!e200_md_is_fence("`~`", 3));
}

static bool link_target(const char *line, size_t pos, e200_md_link_kind *kind, char *target,
                        size_t cap)
{
    e200_md_link link;
    if (!e200_md_link_at(line, strlen(line), pos, &link)) return false;
    if (link.target_len >= cap) return false;
    memcpy(target, line + link.target, link.target_len);
    target[link.target_len] = '\0';
    *kind = link.kind;
    return true;
}

static void test_md_links(void)
{
    char t[64];
    e200_md_link_kind k;
    const char *line = "a [[Note#Head|shown]] b [t](<my file.md> \"T\") `[[code]]` z";

    CHECK(!link_target(line, 0, &k, t, sizeof t));
    CHECK(!link_target(line, 1, &k, t, sizeof t));
    CHECK(link_target(line, 2, &k, t, sizeof t)); /* on the first bracket */
    CHECK(k == E200_MD_LINK_WIKI && strcmp(t, "Note") == 0);
    CHECK(link_target(line, 12, &k, t, sizeof t)); /* inside the shown text */
    CHECK(strcmp(t, "Note") == 0);
    CHECK(link_target(line, 20, &k, t, sizeof t)); /* on the last bracket */
    CHECK(!link_target(line, 21, &k, t, sizeof t)); /* just past it */
    CHECK(link_target(line, 25, &k, t, sizeof t));
    CHECK(k == E200_MD_LINK_INLINE && strcmp(t, "my file.md") == 0);
    CHECK(!link_target(line, 50, &k, t, sizeof t)); /* links in code do not count */

    CHECK(link_target("[[ spaced ]]", 3, &k, t, sizeof t));
    CHECK(strcmp(t, "spaced") == 0);
    CHECK(link_target("[[folder/Note]]", 3, &k, t, sizeof t));
    CHECK(strcmp(t, "folder/Note") == 0);
    CHECK(link_target("[[#heading only]]", 3, &k, t, sizeof t));
    CHECK(strcmp(t, "") == 0);
    CHECK(link_target("[a](b c)", 1, &k, t, sizeof t)); /* a title follows the target */
    CHECK(strcmp(t, "b") == 0);
    CHECK(link_target("[a]( padded )", 1, &k, t, sizeof t));
    CHECK(strcmp(t, "padded") == 0);
    CHECK(link_target("x [a](b) [[c]]", 11, &k, t, sizeof t)); /* the second of two */
    CHECK(k == E200_MD_LINK_WIKI && strcmp(t, "c") == 0);

    CHECK(!link_target("[[]]", 1, &k, t, sizeof t));
    CHECK(!link_target("[x] task", 1, &k, t, sizeof t));
    CHECK(!link_target("[x] (y)", 1, &k, t, sizeof t));
    CHECK(!link_target("[[unclosed", 3, &k, t, sizeof t));
    CHECK(!link_target("[a](unclosed", 1, &k, t, sizeof t));
    CHECK(!link_target("", 0, &k, t, sizeof t));
}

/* ---- Paths -------------------------------------------------------------- */

static bool norm(const char *in, const char *expect)
{
    char buf[128];
    strcpy(buf, in);
    if (!e200_path_normalize(buf)) return expect == NULL;
    return expect && strcmp(buf, expect) == 0;
}

static bool inside(const char *root, const char *path, const char *expect)
{
    const char *got = e200_path_inside(root, path);
    if (!got || !expect) return got == NULL && expect == NULL;
    return strcmp(got, expect) == 0;
}

static void test_paths(void)
{
    char out[32];
    CHECK(e200_path_join(out, sizeof out, "a", "b") && strcmp(out, "a/b") == 0);
    CHECK(e200_path_join(out, sizeof out, "a/", "b") && strcmp(out, "a/b") == 0);
    CHECK(e200_path_join(out, sizeof out, "a", "/b") && strcmp(out, "/b") == 0);
    CHECK(e200_path_join(out, sizeof out, "", "b") && strcmp(out, "b") == 0);
    CHECK(e200_path_join(out, sizeof out, "a", "") && strcmp(out, "a/") == 0);
    CHECK(!e200_path_join(out, 4, "ab", "cd")); /* "ab/cd" needs six bytes */
    CHECK(e200_path_join(out, 6, "ab", "cd"));

    e200_path_dir("a/b.md", out, sizeof out);
    CHECK(strcmp(out, "a") == 0);
    e200_path_dir("a/b/c.md", out, sizeof out);
    CHECK(strcmp(out, "a/b") == 0);
    e200_path_dir("b.md", out, sizeof out);
    CHECK(strcmp(out, ".") == 0);
    e200_path_dir("/b.md", out, sizeof out);
    CHECK(strcmp(out, "/") == 0);

    CHECK(norm("a//b/./c/../d", "a/b/d"));
    CHECK(norm("./a", "a"));
    CHECK(norm("a/", "a"));
    CHECK(norm("a/..", "."));
    CHECK(norm("", "."));
    CHECK(norm("a/b/../../c", "c"));
    CHECK(norm("/a/../b", "/b"));
    CHECK(norm("/", "/"));
    CHECK(norm("../a", NULL)); /* climbs out */
    CHECK(norm("a/../../b", NULL));
    CHECK(norm("/..", NULL));
    CHECK(norm("a/...", "a/...")); /* three dots is an ordinary name */

    CHECK(inside("vault", "vault/a.md", "a.md"));
    CHECK(inside("vault/", "vault/sub/a.md", "sub/a.md"));
    CHECK(inside("vault", "vaultx/a.md", NULL));
    CHECK(inside("vault", "vault", NULL));
    CHECK(inside("vault", "other/a.md", NULL));
    CHECK(inside(".", "a/b.md", "a/b.md"));
    CHECK(inside(".", "/abs/b.md", NULL));
    CHECK(inside("/", "/a.md", "a.md"));
    CHECK(inside("/v", "/v/a.md", "a.md"));

    CHECK(e200_path_is_note("a.md"));
    CHECK(e200_path_is_note("A.MD"));
    CHECK(e200_path_is_note("x.markdown"));
    CHECK(!e200_path_is_note("a.txt"));
    CHECK(!e200_path_is_note(".md"));
    CHECK(!e200_path_is_note("md"));
    CHECK(!e200_path_is_note("a.md.bak"));

    CHECK(e200_vault_match("sub/Deep Note.md", "deep"));
    CHECK(e200_vault_match("sub/Deep Note.md", "sub note"));
    CHECK(e200_vault_match("sub/Deep Note.md", ""));
    CHECK(e200_vault_match("sub/Deep Note.md", "   "));
    CHECK(!e200_vault_match("sub/Deep Note.md", "xyz"));
    CHECK(!e200_vault_match("sub/Deep Note.md", "deep xyz"));
    CHECK(!e200_vault_match("a", "ab"));
}

/* ---- A vault on disk ---------------------------------------------------- */

#define V "tv_vault"

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) {
        fwrite(text, 1, strlen(text), f);
        fclose(f);
    }
}

static bool file_is(const char *path, const char *expect)
{
    char buf[1024];
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return n == strlen(expect) && memcmp(buf, expect, n) == 0;
}

static const char *const vault_files[] = {
    V "/Home.md", V "/Projects.md", V "/Zeta.md", V "/apple.md", V "/Missing.md", V "/idea.md",
    V "/sub/Deep Note.md", V "/sub/Other.markdown", V "/sub/data.txt", V "/sub/Zeta.md",
    V "/.hidden/secret.md", "tv_outside.md", V "/new/deep/Note.md", V "/sub/more/Leaf.md",
    V "/Zeta.md/x/Note.md", V "/a/b.md", V "/sub/in.md",
};

static void vault_remove(void)
{
    for (size_t i = 0; i < sizeof vault_files / sizeof vault_files[0]; i++) remove(vault_files[i]);
    rmdir(V "/a");
    rmdir(V "/new/deep");
    rmdir(V "/new");
    rmdir(V "/sub/more");
    rmdir(V "/sub");
    rmdir(V "/.hidden");
    rmdir(V);
}

#define HOME_TEXT                                                         \
    "# Home\n"                                                            \
    "\n"                                                                  \
    "See [[Projects]] and [[sub/Deep Note]] and [[Missing]].\n"           \
    "A [file link](sub/Deep%20Note.md), a [web link](https://example.com)," \
    " [up](../tv_outside.md), [gone](sub/nope.txt).\n"                     \
    "New: [[new/deep/Note]], [leaf](sub/more/Leaf.md), [[Zeta.md/x/Note]].\n"

static void vault_create(void)
{
    vault_remove();
    mkdir(V, 0777);
    mkdir(V "/sub", 0777);
    mkdir(V "/.hidden", 0777);
    put(V "/Home.md", HOME_TEXT);
    put(V "/Projects.md", "Back to [[home]].\n");
    put(V "/Zeta.md", "z\n");
    put(V "/apple.md", "a\n");
    put(V "/sub/Deep Note.md", "deep\n");
    put(V "/sub/Other.markdown", "other\n");
    put(V "/sub/data.txt", "data\n");
    put(V "/sub/Zeta.md", "inner z\n");
    put(V "/.hidden/secret.md", "hidden\n");
    put("tv_outside.md", "outside\n");
}

static void test_vault_listing(void)
{
    vault_create();

    CHECK_EQ(e200_path_stat(V), E200_PATH_DIR);
    CHECK_EQ(e200_path_stat(V "/Home.md"), E200_PATH_FILE);
    CHECK_EQ(e200_path_stat(V "/nope"), E200_PATH_MISSING);

    /* Folders first, then files, ignoring letter case; hidden names left out. */
    e200_dir_list list;
    CHECK(e200_dir_read(V, &list));
    CHECK_EQ(list.count, 5);
    if (list.count == 5) {
        CHECK(list.items[0].is_dir && strcmp(list.items[0].name, "sub") == 0);
        CHECK(!list.items[1].is_dir && strcmp(list.items[1].name, "apple.md") == 0);
        CHECK(strcmp(list.items[2].name, "Home.md") == 0);
        CHECK(strcmp(list.items[3].name, "Projects.md") == 0);
        CHECK(strcmp(list.items[4].name, "Zeta.md") == 0);
    }
    e200_dir_free(&list);
    CHECK_EQ(list.count, 0);
    CHECK(!e200_dir_read(V "/nope", &list));
    CHECK_EQ(list.count, 0);

    /* The index holds notes only, from every folder. */
    e200_vault_index index;
    CHECK(e200_vault_scan(V, &index));
    CHECK_EQ(index.count, 7);
    CHECK(!index.truncated);
    if (index.count == 7) {
        CHECK(strcmp(index.paths[0], "apple.md") == 0);
        CHECK(strcmp(index.paths[1], "Home.md") == 0);
        CHECK(strcmp(index.paths[2], "Projects.md") == 0);
        CHECK(strcmp(index.paths[3], "sub/Deep Note.md") == 0);
        CHECK(strcmp(index.paths[4], "sub/Other.markdown") == 0);
        CHECK(strcmp(index.paths[5], "sub/Zeta.md") == 0);
        CHECK(strcmp(index.paths[6], "Zeta.md") == 0);

        CHECK_EQ(e200_vault_find(&index, "Projects", 8), 2);
        CHECK_EQ(e200_vault_find(&index, "projects", 8), 2); /* case is ignored */
        CHECK_EQ(e200_vault_find(&index, "Projects.md", 11), 2);
        CHECK_EQ(e200_vault_find(&index, "Deep Note", 9), 3); /* by file name */
        CHECK_EQ(e200_vault_find(&index, "sub/Deep Note", 13), 3); /* by path */
        CHECK_EQ(e200_vault_find(&index, "Other", 5), 4);
        CHECK_EQ(e200_vault_find(&index, "Zeta", 4), 6); /* a root path match wins */
        CHECK_EQ(e200_vault_find(&index, "sub/Zeta", 8), 5);
        CHECK_EQ(e200_vault_find(&index, "Note", 4), -1); /* not a whole name */
        CHECK_EQ(e200_vault_find(&index, "Missing", 7), -1);
        CHECK_EQ(e200_vault_find(&index, "", 0), -1);
    }
    e200_vault_index_free(&index);
    CHECK(!e200_vault_scan(V "/nope", &index));
    CHECK(!e200_vault_scan(V "/Home.md", &index)); /* a file is not a vault */
}

/* ---- The app on that vault ---------------------------------------------- */

static e200_app app;
static e200_fb fb;
static uint8_t fb_storage[(640 / 8) * 200];

static bool press(e200_key k, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {k, ch, mods};
    bool keep = e200_app_handle_key(&app, &ev);
    e200_app_render(&app, &fb); /* every state must be drawable */
    return keep;
}

static void type(const char *ascii)
{
    for (; *ascii; ascii++) press(E200_KEY_CHAR, (uint32_t)(unsigned char)*ascii, 0);
}

/* Put the cursor inside the first occurrence of `needle` in the note. */
static void cursor_in(const char *needle)
{
    size_t len = e200_buf_len(&app.ed.buf);
    char *text = malloc(len + 1);
    e200_buf_copy(&app.ed.buf, 0, len, text);
    text[len] = '\0';
    const char *at = strstr(text, needle);
    CHECK(at != NULL);
    if (at) app.ed.cursor = (size_t)(at - text) + 3;
    free(text);
}

static bool at_note(const char *path)
{
    return strcmp(app.path, path) == 0 && app.mode == E200_APP_EDIT;
}

static void test_app_links(void)
{
    vault_create();
    const e200_display_profile *profile = e200_profile_find("640x200");
    CHECK_EQ(e200_fb_init(&fb, fb_storage, sizeof fb_storage, 640, 200), 0);

    CHECK(e200_app_open(&app, profile, "./" V "/", V "//Home.md")); /* untidy paths */
    CHECK(strcmp(app.root, V) == 0);
    CHECK(at_note(V "/Home.md"));
    CHECK(strcmp(app.name, "Home.md") == 0);
    CHECK(app.ed.markdown);

    press(E200_KEY_F7, 0, 0);
    CHECK(strcmp(app.msg, "No history") == 0);
    press(E200_KEY_F6, 0, 0); /* the cursor is on the heading */
    CHECK(strcmp(app.msg, "No link here") == 0);

    /* Wiki link by name, then one back by a differently cased name. */
    cursor_in("[[Projects]]");
    size_t home_cursor = app.ed.cursor;
    press(E200_KEY_F6, 0, 0);
    CHECK(at_note(V "/Projects.md"));
    CHECK_EQ(app.back.count, 1);
    cursor_in("[[home]]");
    size_t projects_cursor = app.ed.cursor;
    press(E200_KEY_ENTER, 0, E200_MOD_CTRL);
    CHECK(at_note(V "/Home.md"));
    CHECK_EQ(app.back.count, 2);
    CHECK_EQ(app.ed.cursor, 0); /* a followed link opens at the top */

    /* Back and forward restore the place in each note. */
    press(E200_KEY_LEFT, 0, E200_MOD_ALT);
    CHECK(at_note(V "/Projects.md"));
    CHECK_EQ(app.ed.cursor, projects_cursor);
    press(E200_KEY_F7, 0, 0);
    CHECK(at_note(V "/Home.md"));
    CHECK_EQ(app.ed.cursor, home_cursor);
    CHECK_EQ(app.back.count, 0);
    CHECK_EQ(app.forward.count, 2);
    press(E200_KEY_RIGHT, 0, E200_MOD_ALT);
    CHECK(at_note(V "/Projects.md"));
    press(E200_KEY_LEFT, 0, E200_MOD_ALT);
    CHECK(at_note(V "/Home.md"));

    /* A wiki link with a folder, and an inline link with an escaped space. */
    cursor_in("[[sub/Deep Note]]");
    press(E200_KEY_F6, 0, 0);
    CHECK(at_note(V "/sub/Deep Note.md"));
    CHECK(strcmp(app.name, "sub/Deep Note.md") == 0);
    CHECK_EQ(app.forward.count, 0); /* a new move drops the forward history */
    press(E200_KEY_F7, 0, 0);
    cursor_in("[file link]");
    press(E200_KEY_F6, 0, 0);
    CHECK(at_note(V "/sub/Deep Note.md"));
    press(E200_KEY_F7, 0, 0);

    /* Links that cannot be followed say why and change nothing. */
    cursor_in("[web link]");
    press(E200_KEY_F6, 0, 0);
    CHECK(strcmp(app.msg, "Web link") == 0);
    cursor_in("[up]");
    press(E200_KEY_F6, 0, 0);
    CHECK(strcmp(app.msg, "Outside vault") == 0);
    cursor_in("[gone]");
    press(E200_KEY_F6, 0, 0);
    CHECK(strcmp(app.msg, "Not found") == 0);
    CHECK(at_note(V "/Home.md"));

    /* A link to a missing note offers to create it. */
    cursor_in("[[Missing]]");
    press(E200_KEY_F6, 0, 0);
    CHECK_EQ(app.mode, E200_APP_CONFIRM_CREATE);
    CHECK(strcmp(app.msg, "Create? Y/N") == 0);
    press(E200_KEY_CHAR, 'x', 0); /* not an answer */
    CHECK_EQ(app.mode, E200_APP_CONFIRM_CREATE);
    press(E200_KEY_CHAR, 'n', 0);
    CHECK(at_note(V "/Home.md"));
    CHECK_EQ(e200_path_stat(V "/Missing.md"), E200_PATH_MISSING);
    press(E200_KEY_F6, 0, 0);
    press(E200_KEY_CHAR, 'y', 0);
    CHECK(at_note(V "/Missing.md"));
    CHECK(strcmp(app.msg, "Created") == 0);
    CHECK_EQ(e200_path_stat(V "/Missing.md"), E200_PATH_FILE);
    press(E200_KEY_F7, 0, 0);
    CHECK(at_note(V "/Home.md"));

    /* A link into a folder that does not exist says so, and Y makes the
     * folders as well as the note. */
    cursor_in("[[new/deep/Note]]");
    press(E200_KEY_F6, 0, 0);
    CHECK_EQ(app.mode, E200_APP_CONFIRM_CREATE);
    CHECK(strcmp(app.msg, "+Folder? Y/N") == 0);
    press(E200_KEY_CHAR, 'x', 0); /* not an answer */
    CHECK(strcmp(app.msg, "+Folder? Y/N") == 0);
    press(E200_KEY_CHAR, 'n', 0);
    CHECK(at_note(V "/Home.md"));
    CHECK_EQ(e200_path_stat(V "/new"), E200_PATH_MISSING);
    press(E200_KEY_F6, 0, 0);
    press(E200_KEY_CHAR, 'y', 0);
    CHECK(at_note(V "/new/deep/Note.md"));
    CHECK(strcmp(app.msg, "Created") == 0);
    CHECK_EQ(e200_path_stat(V "/new/deep"), E200_PATH_DIR);
    CHECK_EQ(e200_path_stat(V "/new/deep/Note.md"), E200_PATH_FILE);
    press(E200_KEY_F7, 0, 0);
    CHECK(at_note(V "/Home.md"));

    /* The same for a path link, below a folder that is already there. */
    cursor_in("[leaf]");
    press(E200_KEY_F6, 0, 0);
    CHECK(strcmp(app.msg, "+Folder? Y/N") == 0);
    press(E200_KEY_CHAR, 'y', 0);
    CHECK(at_note(V "/sub/more/Leaf.md"));
    CHECK_EQ(e200_path_stat(V "/sub/more/Leaf.md"), E200_PATH_FILE);
    press(E200_KEY_F7, 0, 0);
    CHECK(at_note(V "/Home.md"));

    /* A file where the folder should be: nothing is created. */
    cursor_in("[[Zeta.md/x/Note]]");
    press(E200_KEY_F6, 0, 0);
    press(E200_KEY_CHAR, 'y', 0);
    CHECK(strcmp(app.msg, "Folder failed") == 0);
    CHECK(at_note(V "/Home.md"));
    CHECK_EQ(e200_path_stat(V "/Zeta.md"), E200_PATH_FILE);

    /* Leaving a changed note saves it. The clipboard comes along. */
    press(E200_KEY_HOME, 0, E200_MOD_CTRL);
    press(E200_KEY_RIGHT, 0, E200_MOD_SHIFT);
    press(E200_KEY_CHAR, 'c', E200_MOD_CTRL); /* copies "#" */
    press(E200_KEY_HOME, 0, E200_MOD_CTRL);
    type("X");
    CHECK(app.ed.modified);
    cursor_in("[[Projects]]");
    press(E200_KEY_F6, 0, 0);
    CHECK(at_note(V "/Projects.md"));
    CHECK(file_is(V "/Home.md", "X" HOME_TEXT));
    CHECK(!app.ed.modified);
    press(E200_KEY_CHAR, 'v', E200_MOD_CTRL);
    press(E200_KEY_CHAR, 's', E200_MOD_CTRL);
    CHECK(file_is(V "/Projects.md", "#Back to [[home]].\n"));

    e200_app_close(&app);
}

static void test_app_browser_and_switcher(void)
{
    vault_create();
    const e200_display_profile *profile = e200_profile_find("640x200");
    CHECK(e200_app_open(&app, profile, V, V "/Home.md"));

    /* The browser opens beside the current note, with it selected. */
    press(E200_KEY_F4, 0, 0);
    CHECK_EQ(app.mode, E200_APP_BROWSER);
    CHECK(strcmp(app.dir, V) == 0);
    CHECK_EQ(app.list.count, 5);
    CHECK_EQ(app.sel, 2); /* sub, apple.md, Home.md */
    press(E200_KEY_BACKSPACE, 0, 0); /* already at the vault root: stays */
    CHECK(strcmp(app.dir, V) == 0);

    press(E200_KEY_HOME, 0, 0);
    press(E200_KEY_ENTER, 0, 0); /* into sub */
    CHECK(strcmp(app.dir, V "/sub") == 0);
    CHECK_EQ(app.list.count, 4);
    press(E200_KEY_END, 0, 0);
    CHECK_EQ(app.sel, 3);
    press(E200_KEY_DOWN, 0, 0); /* stops at the last entry */
    CHECK_EQ(app.sel, 3);
    press(E200_KEY_BACKSPACE, 0, 0); /* up, landing on the folder we left */
    CHECK(strcmp(app.dir, V) == 0);
    CHECK_EQ(app.sel, 0);

    press(E200_KEY_RIGHT, 0, 0);
    press(E200_KEY_DOWN, 0, 0); /* data.txt, Deep Note.md, ... */
    press(E200_KEY_ENTER, 0, 0);
    CHECK(at_note(V "/sub/Deep Note.md"));
    CHECK_EQ(app.back.count, 1);

    /* Esc closes the browser and changes nothing. */
    press(E200_KEY_F4, 0, 0);
    CHECK(strcmp(app.dir, V "/sub") == 0);
    press(E200_KEY_ESC, 0, 0);
    CHECK(at_note(V "/sub/Deep Note.md"));

    /* A plain text file opens too, without Markdown styling. */
    press(E200_KEY_F4, 0, 0);
    press(E200_KEY_HOME, 0, 0);
    press(E200_KEY_ENTER, 0, 0);
    CHECK(at_note(V "/sub/data.txt"));
    CHECK(!app.ed.markdown);

    /* New note from the browser: bad names are refused, a good one is
     * created in the folder being shown, with .md added. */
    press(E200_KEY_F4, 0, 0);
    press(E200_KEY_BACKSPACE, 0, 0);
    press(E200_KEY_CHAR, 'n', 0);
    CHECK_EQ(app.mode, E200_APP_NEW_NAME);
    press(E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(app.msg, "Bad name") == 0);
    CHECK_EQ(app.mode, E200_APP_NEW_NAME);
    type(".x");
    press(E200_KEY_ENTER, 0, 0);
    CHECK(strcmp(app.msg, "Bad name") == 0);
    press(E200_KEY_BACKSPACE, 0, 0);
    press(E200_KEY_BACKSPACE, 0, 0);
    static const char *const bad[] = {"/a", "a/", "a//b", "a/.b", "../x", "a/../b"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        type(bad[i]);
        press(E200_KEY_ENTER, 0, 0);
        CHECK(strcmp(app.msg, "Bad name") == 0);
        CHECK_EQ(app.mode, E200_APP_NEW_NAME);
        while (app.input_len > 0) press(E200_KEY_BACKSPACE, 0, 0);
    }

    /* A name with a folder that does not exist asks first. No returns to
     * the name field with the name still there; Yes makes both. */
    type("a/b");
    press(E200_KEY_ENTER, 0, 0);
    CHECK_EQ(app.mode, E200_APP_CONFIRM_CREATE);
    CHECK(strcmp(app.msg, "+Folder? Y/N") == 0);
    press(E200_KEY_CHAR, 'n', 0);
    CHECK_EQ(app.mode, E200_APP_NEW_NAME);
    CHECK(strcmp(app.input, "a/b") == 0);
    CHECK_EQ(e200_path_stat(V "/a"), E200_PATH_MISSING);
    press(E200_KEY_ENTER, 0, 0);
    press(E200_KEY_CHAR, 'y', 0);
    CHECK_EQ(app.mode, E200_APP_EDIT);
    CHECK(at_note(V "/a/b.md"));
    CHECK_EQ(e200_path_stat(V "/a/b.md"), E200_PATH_FILE);

    /* A file in the way: back to the name field with the reason. */
    press(E200_KEY_F4, 0, 0);
    press(E200_KEY_BACKSPACE, 0, 0);
    press(E200_KEY_F2, 0, 0);
    type("Zeta.md/x");
    press(E200_KEY_ENTER, 0, 0);
    press(E200_KEY_CHAR, 'y', 0);
    CHECK(strcmp(app.msg, "Folder failed") == 0);
    CHECK_EQ(app.mode, E200_APP_NEW_NAME);
    while (app.input_len > 0) press(E200_KEY_BACKSPACE, 0, 0);

    /* A folder that is already there needs no question. */
    type("sub/in");
    press(E200_KEY_ENTER, 0, 0);
    CHECK(at_note(V "/sub/in.md"));
    CHECK_EQ(e200_path_stat(V "/sub/in.md"), E200_PATH_FILE);
    press(E200_KEY_F4, 0, 0);
    press(E200_KEY_BACKSPACE, 0, 0);
    press(E200_KEY_F2, 0, 0);
    press(E200_KEY_ESC, 0, 0);
    CHECK_EQ(app.mode, E200_APP_BROWSER);
    press(E200_KEY_F2, 0, 0);
    CHECK_EQ(app.input_len, 0); /* the field starts empty each time */
    type("idea");
    press(E200_KEY_ENTER, 0, 0);
    CHECK(at_note(V "/idea.md"));
    CHECK_EQ(e200_path_stat(V "/idea.md"), E200_PATH_FILE);
    CHECK(app.ed.markdown);

    /* Naming a note that exists opens it. */
    press(E200_KEY_F4, 0, 0);
    press(E200_KEY_CHAR, 'N', 0);
    type("Zeta.md");
    press(E200_KEY_ENTER, 0, 0);
    CHECK(at_note(V "/Zeta.md"));
    CHECK(file_is(V "/Zeta.md", "z\n"));

    /* The switcher lists every note and narrows as you type. */
    press(E200_KEY_CHAR, 'o', E200_MOD_CTRL);
    CHECK_EQ(app.mode, E200_APP_SWITCHER);
    CHECK_EQ(app.index.count, 10);
    CHECK_EQ(app.match_count, 10);
    type("zzz");
    CHECK_EQ(app.match_count, 0);
    press(E200_KEY_ENTER, 0, 0); /* nothing selected: stays open */
    CHECK_EQ(app.mode, E200_APP_SWITCHER);
    for (int i = 0; i < 3; i++) press(E200_KEY_BACKSPACE, 0, 0);
    CHECK_EQ(app.match_count, 10);
    type("ZETA");
    CHECK_EQ(app.match_count, 2); /* sub/Zeta.md and Zeta.md */
    press(E200_KEY_DOWN, 0, 0);
    press(E200_KEY_DOWN, 0, 0);
    CHECK_EQ(app.sel, 1);
    press(E200_KEY_UP, 0, 0);
    press(E200_KEY_ENTER, 0, 0);
    CHECK(at_note(V "/sub/Zeta.md"));
    CHECK_EQ(app.index.count, 0); /* the index is let go when the switcher closes */

    press(E200_KEY_F5, 0, 0);
    type("deep note");
    CHECK_EQ(app.match_count, 1);
    press(E200_KEY_ESC, 0, 0);
    CHECK(at_note(V "/sub/Zeta.md"));

    /* Closing the window from a list leaves at once when nothing is unsaved,
     * and asks first when something is. */
    press(E200_KEY_F4, 0, 0);
    CHECK(!press(E200_KEY_QUIT, 0, 0));
    type("!");
    press(E200_KEY_F5, 0, 0);
    CHECK(press(E200_KEY_QUIT, 0, 0));
    CHECK_EQ(app.mode, E200_APP_CONFIRM_QUIT);
    CHECK(!press(E200_KEY_CHAR, 'n', 0));

    e200_app_close(&app);

    /* A vault folder that is not there: the note still opens, and the
     * browser and switcher report the problem. */
    CHECK(e200_app_open(&app, profile, V "/nope", V "/Home.md"));
    press(E200_KEY_F5, 0, 0);
    CHECK(strcmp(app.msg, "Cannot read") == 0);
    CHECK_EQ(app.mode, E200_APP_EDIT);
    press(E200_KEY_F4, 0, 0);
    CHECK(strcmp(app.msg, "Cannot read") == 0);
    CHECK_EQ(app.mode, E200_APP_EDIT);
    e200_app_close(&app);

    vault_remove();
    CHECK_EQ(e200_path_stat(V), E200_PATH_MISSING);
}

int main(void)
{
    test_md_style();
    test_md_links();
    test_paths();
    test_vault_listing();
    test_app_links();
    test_app_browser_and_switcher();
    return check_report("test_vault");
}
