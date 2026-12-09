#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "e200/app.h"
#include "e200/grid.h"
#include "e200/markdown.h"
#include "e200/notesearch.h"
#include "e200/session.h"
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
static uint8_t fb_storage[E200_FB_BYTES(640, 200)];

static bool press(e200_key k, uint32_t ch, uint8_t mods)
{
    e200_key_event ev = {k, ch, mods};
    bool keep = e200_app_handle_key(&app, &ev);
    e200_app_render(&app, &fb); /* every state must be drawable */
    return keep;
}

/* The file browser, from the menus: File, Files. */
static void open_files(void)
{
    press(E200_KEY_MENU, 0, 0);
    press(E200_KEY_CHAR, 'f', 0);
    press(E200_KEY_CHAR, 'f', 0);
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

    press(E200_KEY_LEFT, 0, E200_MOD_ALT);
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
    press(E200_KEY_LEFT, 0, E200_MOD_ALT);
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
    press(E200_KEY_LEFT, 0, E200_MOD_ALT);
    cursor_in("[file link]");
    press(E200_KEY_F6, 0, 0);
    CHECK(at_note(V "/sub/Deep Note.md"));
    press(E200_KEY_LEFT, 0, E200_MOD_ALT);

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
    press(E200_KEY_LEFT, 0, E200_MOD_ALT);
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
    press(E200_KEY_LEFT, 0, E200_MOD_ALT);
    CHECK(at_note(V "/Home.md"));

    /* The same for a path link, below a folder that is already there. */
    cursor_in("[leaf]");
    press(E200_KEY_F6, 0, 0);
    CHECK(strcmp(app.msg, "+Folder? Y/N") == 0);
    press(E200_KEY_CHAR, 'y', 0);
    CHECK(at_note(V "/sub/more/Leaf.md"));
    CHECK_EQ(e200_path_stat(V "/sub/more/Leaf.md"), E200_PATH_FILE);
    press(E200_KEY_LEFT, 0, E200_MOD_ALT);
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
    open_files();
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
    open_files();
    CHECK(strcmp(app.dir, V "/sub") == 0);
    press(E200_KEY_ESC, 0, 0);
    CHECK(at_note(V "/sub/Deep Note.md"));

    /* A plain text file opens too, without Markdown styling. */
    open_files();
    press(E200_KEY_HOME, 0, 0);
    press(E200_KEY_ENTER, 0, 0);
    CHECK(at_note(V "/sub/data.txt"));
    CHECK(!app.ed.markdown);

    /* New note from the browser: bad names are refused, a good one is
     * created in the folder being shown, with .md added. */
    open_files();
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
    open_files();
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
    open_files();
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
    open_files();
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

    press(E200_KEY_F9, 0, 0);
    type("deep note");
    CHECK_EQ(app.match_count, 1);
    press(E200_KEY_ESC, 0, 0);
    CHECK(at_note(V "/sub/Zeta.md"));

    /* Closing the window from a list leaves at once when nothing is unsaved,
     * and asks first when something is. */
    open_files();
    CHECK(!press(E200_KEY_QUIT, 0, 0));
    type("!");
    press(E200_KEY_F9, 0, 0);
    CHECK(press(E200_KEY_QUIT, 0, 0));
    CHECK_EQ(app.mode, E200_APP_CONFIRM_QUIT);
    CHECK(!press(E200_KEY_CHAR, 'n', 0));

    e200_app_close(&app);

    /* A vault folder that is not there: the note still opens, and the
     * browser and switcher report the problem. */
    CHECK(e200_app_open(&app, profile, V "/nope", V "/Home.md"));
    press(E200_KEY_F9, 0, 0);
    CHECK(strcmp(app.msg, "Cannot read") == 0);
    CHECK_EQ(app.mode, E200_APP_EDIT);
    open_files();
    CHECK(strcmp(app.msg, "Cannot read") == 0);
    CHECK_EQ(app.mode, E200_APP_EDIT);
    e200_app_close(&app);

    vault_remove();
    CHECK_EQ(e200_path_stat(V), E200_PATH_MISSING);
}

/* ---- Session and recovery copy ------------------------------------------ */

#define SESSION "tv_session.txt"

static bool note_text_is(const char *expect)
{
    size_t len = e200_buf_len(&app.ed.buf);
    char buf[256];
    if (len != strlen(expect) || len >= sizeof buf) return false;
    e200_buf_copy(&app.ed.buf, 0, len, buf);
    return memcmp(buf, expect, len) == 0;
}

static bool session_has_text(void)
{
    e200_session s;
    if (e200_session_read(SESSION, &s) != E200_SESSION_OK) return false;
    bool has = s.text != NULL;
    e200_session_free(&s);
    return has;
}

static void open_with_session(const char *note, bool keep)
{
    const e200_display_profile *profile = e200_profile_find("640x200");
    CHECK(e200_app_open(&app, profile, V, note));
    e200_app_set_session(&app, SESSION);
    e200_app_resume(&app, keep);
}

static void test_session_file(void)
{
    remove(SESSION);
    e200_session s;
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_NONE);
    CHECK_EQ(e200_session_read(NULL, &s), E200_SESSION_NONE);

    CHECK(e200_session_write(SESSION, "sub/a.md", 7, false, 0, NULL));
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_OK);
    CHECK(strcmp(s.note, "sub/a.md") == 0);
    CHECK_EQ(s.cursor, 7);
    CHECK(!s.japanese);
    CHECK(s.text == NULL);
    e200_session_free(&s);
    CHECK(e200_session_write(SESSION, "sub/a.md", 7, true, 0, NULL));
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_OK);
    CHECK(s.japanese);
    e200_session_free(&s);
    /* A file from before the input line reads as English input. */
    put(SESSION, "esp200-session 1\nnote a.md\ncursor 2\ntext none\n");
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_OK);
    CHECK(!s.japanese && s.cursor == 2);
    e200_session_free(&s);
    put(SESSION, "esp200-session 1\nnote a.md\ncursor 2\ninput jp\ntext none\n");
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_BAD);
    /* Character Size: kept when given, 0 from a file without it. */
    CHECK(e200_session_write(SESSION, "a.md", 1, false, 24, NULL));
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_OK);
    CHECK_EQ(s.font_px, 24);
    CHECK(!s.japanese && s.cursor == 1 && !s.text);
    e200_session_free(&s);
    put(SESSION, "esp200-session 1\nnote a.md\ncursor 2\ninput ja\ntext none\n");
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_OK);
    CHECK_EQ(s.font_px, 0);
    e200_session_free(&s);
    put(SESSION, "esp200-session 1\nnote a.md\ncursor 2\ninput en\nsize 0\ntext none\n");
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_BAD);
    put(SESSION, "esp200-session 1\nnote a.md\ncursor 2\ninput en\nsize 16x\ntext none\n");
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_BAD);

    /* Text with a malformed byte and no line end round-trips as it is. */
    e200_buf b;
    e200_buf_init(&b);
    const char text[] = "line\n\xff\xe6\x97\xa5 end";
    CHECK(e200_buf_insert(&b, 0, text, sizeof text - 1));
    CHECK(e200_session_write(SESSION, "\xe6\x97\xa5.md", 3, true, 0, &b));
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_OK);
    CHECK(s.text && s.len == sizeof text - 1 && memcmp(s.text, text, s.len) == 0);
    CHECK(s.japanese);
    e200_session_free(&s);
    /* Empty unsaved text is still text. */
    e200_buf_delete(&b, 0, e200_buf_len(&b));
    CHECK(e200_session_write(SESSION, "a.md", 0, false, 0, &b));
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_OK);
    CHECK(s.text != NULL && s.len == 0);
    e200_session_free(&s);
    e200_buf_free(&b);

    /* Damage is noticed: a changed byte, a cut file, a bad header. */
    put(SESSION, "esp200-session 1\nnote a.md\ncursor 0\ntext 3 00000000\nabc");
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_BAD);
    put(SESSION, "esp200-session 1\nnote a.md\ncursor 0\ntext 3 1a47e90b\nab");
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_BAD);
    put(SESSION, "esp200-session 2\nnote a.md\ncursor 0\ntext none\n");
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_BAD);
    put(SESSION, "esp200-session 1\nnote a.md\ncursor x\ntext none\n");
    CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_BAD);
    CHECK(!e200_session_write(SESSION, "bad\nname.md", 0, false, 0, NULL));
    remove(SESSION);
}

static void test_app_session(void)
{
    vault_create();
    remove(SESSION);
    uint64_t t = 1000;

    /* Nothing to resume: the note asked for opens. */
    open_with_session(V "/Home.md", false);
    CHECK(at_note(V "/Home.md"));
    CHECK(app.msg[0] == '\0');

    /* Typing writes the session only after a pause, with the text. */
    app.ed.cursor = 0;
    type("Hi ");
    e200_app_tick(&app, t, false);
    CHECK_EQ(e200_path_stat(SESSION), E200_PATH_MISSING);
    e200_app_tick(&app, t + E200_APP_SESSION_PAUSE_MS - 1, false);
    CHECK_EQ(e200_path_stat(SESSION), E200_PATH_MISSING);
    e200_app_tick(&app, t + E200_APP_SESSION_PAUSE_MS, false);
    CHECK(session_has_text());
    CHECK(file_is(V "/Home.md", HOME_TEXT)); /* the note itself is untouched */

    /* Steady typing still writes, after the longest wait. */
    t += 10000;
    remove(SESSION);
    for (uint64_t ms = 0; ms <= E200_APP_SESSION_MAX_WAIT_MS; ms += 500) {
        type("x");
        e200_app_tick(&app, t + ms, false);
    }
    CHECK(session_has_text());
    t += E200_APP_SESSION_MAX_WAIT_MS + 10000;
    press(E200_KEY_BACKSPACE, 0, 0); /* undo is a change too */
    for (int i = 0; i < 61; i++) press(E200_KEY_BACKSPACE, 0, 0);
    press(E200_KEY_CHAR, 'z', E200_MOD_CTRL);
    e200_app_tick(&app, t, false);
    e200_app_tick(&app, t + E200_APP_SESSION_PAUSE_MS, false);
    size_t cursor = app.ed.cursor;
    size_t len = e200_buf_len(&app.ed.buf);
    char *unsaved = malloc(len + 1);
    e200_buf_copy(&app.ed.buf, 0, len, unsaved);
    unsaved[len] = '\0';
    {
        e200_session s;
        CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_OK);
        CHECK(s.text && s.len == len && memcmp(s.text, unsaved, len) == 0);
        CHECK(strcmp(s.note, "Home.md") == 0);
        e200_session_free(&s);
    }

    /* The power goes: the next start asks for another note, but the
     * unsaved text wins and comes back unsaved, at its cursor. */
    e200_app_close(&app);
    open_with_session(V "/Projects.md", true);
    CHECK(at_note(V "/Home.md"));
    CHECK(strcmp(app.msg, "Recovered") == 0);
    CHECK(app.ed.modified);
    CHECK(note_text_is(unsaved));
    CHECK_EQ(app.ed.cursor, cursor);
    CHECK(file_is(V "/Home.md", HOME_TEXT));
    /* One undo goes back to the note as saved. */
    press(E200_KEY_CHAR, 'z', E200_MOD_CTRL);
    CHECK(note_text_is(HOME_TEXT));
    press(E200_KEY_CHAR, 'y', E200_MOD_CTRL);
    CHECK(note_text_is(unsaved));
    /* Nothing changed since the file was read, so nothing is written. */
    remove(SESSION);
    e200_app_tick(&app, t + 100000, false);
    CHECK_EQ(e200_path_stat(SESSION), E200_PATH_MISSING);

    /* Character Size is kept too, and comes back at the next start. */
    t += 200000;
    app.font_px = 12;
    e200_app_tick(&app, t, false);
    e200_app_tick(&app, t + E200_APP_SESSION_PAUSE_MS, false);
    {
        e200_session s;
        CHECK_EQ(e200_session_read(SESSION, &s), E200_SESSION_OK);
        CHECK_EQ(s.font_px, 12);
        e200_session_free(&s);
    }
    e200_app_close(&app);
    open_with_session(V "/Home.md", true);
    CHECK_EQ(app.font_px, 12);
    CHECK(note_text_is(unsaved));

    /* Saving leaves a session without text, after the pause. */
    press(E200_KEY_CHAR, 's', E200_MOD_CTRL);
    CHECK(file_is(V "/Home.md", unsaved));
    t += 200000;
    e200_app_tick(&app, t, false);
    e200_app_tick(&app, t + E200_APP_SESSION_PAUSE_MS, false);
    CHECK_EQ(e200_path_stat(SESSION), E200_PATH_FILE);
    CHECK(!session_has_text());

    /* Another note, and a checkpoint with the cursor: the next start
     * without a note of its own opens there. */
    cursor_in("[[Projects]]");
    press(E200_KEY_F6, 0, 0);
    CHECK(at_note(V "/Projects.md"));
    app.ed.cursor = 5;
    CHECK(e200_app_checkpoint(&app));
    e200_app_close(&app);
    open_with_session(V "/untitled.md", false);
    CHECK(at_note(V "/Projects.md"));
    CHECK_EQ(app.ed.cursor, 5);
    CHECK(!app.ed.modified);
    CHECK(app.msg[0] == '\0');
    e200_app_close(&app);
    /* A note given by the caller is kept when there is no text. */
    open_with_session(V "/Zeta.md", true);
    CHECK(at_note(V "/Zeta.md"));
    free(unsaved);

    /* Quitting without saving throws the recovery copy away too. */
    type("q");
    t += 100000;
    e200_app_tick(&app, t, false);
    e200_app_tick(&app, t + E200_APP_SESSION_PAUSE_MS, false);
    CHECK(session_has_text());
    CHECK(press(E200_KEY_CHAR, 'q', E200_MOD_CTRL));
    CHECK(!press(E200_KEY_CHAR, 'n', 0));
    CHECK(!session_has_text());
    CHECK(file_is(V "/Zeta.md", "z\n"));
    /* The closed editor stays on the host, which checkpoints it before
     * deep standby: the text given up must not come back as unsaved (seen
     * on the CrowPanel, 2026-12-10). */
    CHECK(!app.ed.modified);
    CHECK(note_text_is("z\n"));
    CHECK(e200_app_checkpoint(&app));
    CHECK(!session_has_text());
    e200_app_reopen(&app);
    CHECK(at_note(V "/Zeta.md"));
    CHECK(note_text_is("z\n"));
    e200_app_close(&app);

    /* Unsaved text of a note never saved comes back too. */
    open_with_session(V "/idea.md", true);
    type("draft");
    CHECK(e200_app_checkpoint(&app));
    e200_app_close(&app);
    open_with_session(V "/Home.md", false);
    CHECK(at_note(V "/idea.md"));
    CHECK(note_text_is("draft"));
    CHECK(strcmp(app.msg, "Recovered") == 0);
    CHECK_EQ(e200_path_stat(V "/idea.md"), E200_PATH_MISSING);
    /* With no session file, a checkpoint fails only while there is unsaved
     * text, which standby would otherwise lose. */
    e200_app_set_session(&app, NULL);
    CHECK(!e200_app_checkpoint(&app));
    CHECK(strcmp(app.msg, "Backup failed") == 0);
    press(E200_KEY_CHAR, 's', E200_MOD_CTRL);
    CHECK(!app.ed.modified);
    CHECK(e200_app_checkpoint(&app));
    e200_app_close(&app);

    /* A session naming a note outside the vault is refused. */
    put(SESSION, "esp200-session 1\nnote ../tv_outside.md\ncursor 0\ntext 1 fd0c5087\nx");
    open_with_session(V "/Home.md", false);
    CHECK(at_note(V "/Home.md"));
    CHECK(strcmp(app.msg, "Recovery bad") == 0);
    CHECK(file_is("tv_outside.md", "outside\n"));
    e200_app_close(&app);

    /* A failed write says so once and tries again later. */
    remove(SESSION);
    open_with_session(V "/Home.md", true);
    e200_app_set_session(&app, V "/nope/dir/session.txt");
    type("w");
    t += 100000;
    e200_app_tick(&app, t, false);
    CHECK(e200_app_tick(&app, t + E200_APP_SESSION_PAUSE_MS, false));
    CHECK(strcmp(app.msg, "Backup failed") == 0);
    app.msg[0] = '\0';
    CHECK(!e200_app_tick(&app, t + E200_APP_SESSION_PAUSE_MS + E200_APP_SESSION_RETRY_MS, false));
    CHECK(app.msg[0] == '\0');
    e200_app_close(&app);

    /* A size there is no font of (a fonts file taken away) is left. */
    CHECK(e200_session_write(SESSION, "Home.md", 0, false, 24, NULL));
    open_with_session(V "/Home.md", true);
    CHECK_EQ(app.font_px, 16);
    CHECK(app.msg[0] == '\0');
    e200_app_close(&app);
    remove(SESSION);
}

/* ---- Headings, blocks and the places lists ------------------------------ */

static bool heading_is(const char *line, int level, const char *text)
{
    size_t t = 0, n = 0;
    int got = e200_md_heading(line, strlen(line), &t, &n);
    if (got != level) return false;
    return level == 0 || (n == strlen(text) && memcmp(line + t, text, n) == 0);
}

static bool matches(const char *heading, const char *frag)
{
    return e200_md_heading_matches(heading, strlen(heading), frag, strlen(frag));
}

static void test_md_parts(void)
{
    CHECK(heading_is("# Home", 1, "Home"));
    CHECK(heading_is("## Day 2 ##", 2, "Day 2"));
    CHECK(heading_is("   ### x", 3, "x"));
    CHECK(heading_is("# C#", 1, "C#")); /* a '#' that ends a word stays */
    CHECK(heading_is("#", 1, ""));
    CHECK(heading_is("#tag", 0, NULL));
    CHECK(heading_is("####### seven", 0, NULL));
    CHECK(heading_is("    # code", 0, NULL));

    CHECK(matches("Day 2", "Day 2"));
    CHECK(matches("Day 2", "day 2"));
    CHECK(matches("Day 2", " Day 2 "));
    CHECK(matches("Day 2", "day-2"));
    CHECK(matches("What's new?", "whats-new"));
    CHECK(matches("\xE6\x97\xA5\xE8\xA8\x98 1", "\xE6\x97\xA5\xE8\xA8\x98-1")); /* 日記 1 */
    CHECK(!matches("Day 2", "Day 3"));
    CHECK(!matches("Day 2", "day-2-x"));
    CHECK(!matches("Day 2", ""));

    e200_md_block b;
    CHECK(e200_md_block_start("- [ ] task", 10, &b));
    CHECK(b.item && !b.quote && b.box == 1 && b.box_at == 2 && b.text == 6 && b.marker == 0);
    CHECK(e200_md_block_start("  * [x] done", 12, &b));
    CHECK(b.item && b.box == 2 && b.box_at == 4 && b.text == 8 && b.marker == 2);
    CHECK(e200_md_block_start("- [X]", 5, &b));
    CHECK(b.box == 2 && b.text == 5);
    CHECK(e200_md_block_start("- [y] no", 8, &b));
    CHECK(b.item && b.box == 0 && b.text == 2);
    CHECK(e200_md_block_start("> quote", 7, &b));
    CHECK(b.quote && !b.item && b.text == 2);
    CHECK(e200_md_block_start("> > - a", 7, &b));
    CHECK(b.quote && b.item && b.marker == 4 && b.text == 6);
    CHECK(e200_md_block_start("12. x", 5, &b));
    CHECK(b.item && b.text == 4);
    CHECK(!e200_md_block_start("  plain", 7, &b));
    CHECK_EQ(b.text, 2);
    CHECK(!e200_md_block_start("- - -", 5, &b)); /* a rule */
    CHECK(!e200_md_block_start("-x", 2, &b));

    e200_md_link l;
    const char *w = "[[Note#Head|shown]]";
    CHECK(e200_md_link_at(w, strlen(w), 3, &l));
    CHECK(l.frag_len == 4 && memcmp(w + l.frag, "Head", 4) == 0);
    const char *in = "[a](b.md#c%20d)";
    CHECK(e200_md_link_at(in, strlen(in), 1, &l));
    CHECK(l.target_len == 10 && l.frag_len == 5 && memcmp(in + l.frag, "c%20d", 5) == 0);
    const char *many = "[[a]] `[[b]]` [c](d) [[e#f]]";
    CHECK(e200_md_next_link(many, strlen(many), 0, &l) && l.start == 0);
    CHECK(e200_md_next_link(many, strlen(many), l.end, &l) && l.start == 14);
    CHECK(e200_md_next_link(many, strlen(many), l.end, &l) && l.start == 21 && l.frag_len == 1);
    CHECK(!e200_md_next_link(many, strlen(many), l.end, &l));
    CHECK(e200_md_link_at("[[x]]", 5, 2, &l) && l.frag_len == 0);
}

static void test_hanging_indent(void)
{
    e200_editor ed;
    e200_editor_init(&ed);
    ed.markdown = true;
    const char *text = "- [ ] aaaa bbbb cccc dddd\n> quote quote quote x\nplain plain plain ab";
    CHECK(e200_editor_insert(&ed, text, strlen(text)));
    e200_edit_view v = {&e200_font_shinonome16, 14, 10};
    e200_row r;
    /* A task goes on under its text, past "- [ ] ". */
    e200_editor_row_from(&ed, &v, 0, &r);
    CHECK_EQ(r.indent, 0);
    CHECK_EQ(r.next, 11);
    e200_editor_row_from(&ed, &v, r.next, &r);
    CHECK_EQ(r.indent, 6);
    CHECK_EQ(r.end, 16); /* "bbbb " from cell 6; "cccc" would not fit */
    e200_editor_row_of(&ed, &v, 21, &r);
    CHECK_EQ(r.indent, 6);
    CHECK(r.ends_line);
    /* A quote under its text, a paragraph from the edge. */
    e200_editor_row_of(&ed, &v, 26 + 16, &r);
    CHECK_EQ(r.indent, 2);
    e200_editor_row_of(&ed, &v, strlen(text) - 1, &r);
    CHECK_EQ(r.indent, 0);
    /* Down from the first cell of the task lands on the first character
     * of the next row, not in the indent. */
    ed.cursor = 0;
    ed.selecting = false;
    e200_editor_move(&ed, &v, E200_MOVE_DOWN, false);
    CHECK_EQ(ed.cursor, 11);
    e200_editor_move(&ed, &v, E200_MOVE_UP, false);
    CHECK_EQ(ed.cursor, 0);
    /* Only in a note; and not when the markers take half the row. */
    ed.markdown = false;
    e200_editor_row_from(&ed, &v, 11, &r);
    CHECK_EQ(r.indent, 0);
    ed.markdown = true;
    v.cols = 11;
    e200_editor_row_from(&ed, &v, 0, &r);
    e200_editor_row_from(&ed, &v, r.next, &r);
    CHECK_EQ(r.indent, 0);
    e200_editor_free(&ed);
}

#define P "tv_places"

static const char *const places_files[] = {
    P "/Home.md", P "/Trip.md", P "/sub/Notes.md", P "/sub/Other.md", P "/Tasks.md",
};

static void places_remove(void)
{
    for (size_t i = 0; i < sizeof places_files / sizeof places_files[0]; i++)
        remove(places_files[i]);
    rmdir(P "/sub");
    rmdir(P);
}

#define PLACES_HOME                                                    \
    "# Home\n"                                                         \
    "\n"                                                               \
    "Intro text.\n"                                                    \
    "\n"                                                               \
    "## Plans\n"                                                       \
    "See [[Trip]] and [[trip#Day 2|day two]].\n"                       \
    "```\n"                                                            \
    "[[Trip]] in code\n"                                               \
    "# not a heading\n"                                                \
    "```\n"                                                            \
    "### Deep one ##\n"                                                \
    "Block line ^b1\n"                                                 \
    "Jump [[#Deep one]], [[#^b1]], [[Trip#Nowhere]], [x](#plans).\n"

static void places_create(void)
{
    places_remove();
    mkdir(P, 0777);
    mkdir(P "/sub", 0777);
    put(P "/Home.md", PLACES_HOME);
    put(P "/Trip.md", "# Trip\n\n## Day 1\nWalk.\n\n## Day 2\nBack [[Home]].\n"
                      "A [link](Home.md#plans).\n");
    put(P "/sub/Notes.md", "Nothing about it.\nThe trip was long\r\nTRIP again\n[up](../Trip.md)\n");
    put(P "/sub/Other.md", "[[sub/Notes]]\n");
}

static void run_search(e200_ns *s)
{
    for (int i = 0; i < 1000 && !s->done; i++) e200_ns_step(s, 16);
    CHECK(s->done);
}

static void test_notesearch(void)
{
    places_create();
    e200_ns s;
    CHECK(e200_ns_start_text(&s, P, "trip", false));
    run_search(&s);
    CHECK_EQ(s.notes, 3);
    CHECK_EQ(s.hits, 7);
    CHECK_EQ(s.count, 10);
    if (s.count == 10) {
        CHECK(s.rows[0].line == 0 && strcmp(s.rows[0].text, "Home.md") == 0);
        CHECK(s.rows[1].line == 6 && s.rows[1].col == 6 && s.rows[1].len == 4);
        CHECK(s.rows[2].line == 8); /* code is text too */
        CHECK(s.rows[3].line == 13);
        CHECK(s.rows[4].line == 0 && strcmp(e200_ns_path(&s, &s.rows[4]), "sub/Notes.md") == 0);
        CHECK(s.rows[5].line == 2 && s.rows[5].col == 4);
        CHECK(strcmp(s.rows[5].text, "The trip was long") == 0); /* no CR */
        CHECK_EQ(s.rows[5].mark, 4);
        CHECK(s.rows[6].line == 3 && s.rows[7].line == 4);
        CHECK(strcmp(s.rows[8].text, "Trip.md") == 0 && s.rows[9].line == 1);
    }
    e200_ns_free(&s);

    CHECK(e200_ns_start_text(&s, P, "TRIP", true));
    run_search(&s);
    CHECK_EQ(s.hits, 1);
    e200_ns_free(&s);
    CHECK(!e200_ns_start_text(&s, P, "", false));
    CHECK(!e200_ns_start_text(&s, P "/nope", "x", false));

    /* A long line shows from a little before its match. */
    put(P "/Tasks.md", "0123456789012345678901234567890123456789 needle here\n");
    CHECK(e200_ns_start_text(&s, P, "needle", false));
    run_search(&s);
    CHECK_EQ(s.hits, 1);
    if (s.count == 2) {
        CHECK(strncmp(s.rows[1].text, "...", 3) == 0);
        CHECK(strncmp(s.rows[1].text + s.rows[1].mark, "needle", 6) == 0);
    }
    e200_ns_free(&s);
    remove(P "/Tasks.md");

    /* Text given for the note open stands for its file. */
    CHECK(e200_ns_start_text(&s, P, "trip", false));
    e200_ns_give(&s, "home.md", "a trip\n", 7);
    run_search(&s);
    CHECK_EQ(s.hits, 5);
    if (s.count > 1) CHECK(s.rows[1].line == 1 && s.rows[1].col == 2);
    e200_ns_stop(&s);
    CHECK(!e200_ns_step(&s, 16)); /* stopped: nothing more is read */
    e200_ns_free(&s);

    /* Backlinks: wiki links as the editor resolves them, path links from
     * the note's folder, not in code, not from the note itself. */
    CHECK(e200_ns_start_links(&s, P, "Trip.md"));
    run_search(&s);
    CHECK_EQ(s.notes, 2);
    CHECK_EQ(s.hits, 3);
    if (s.count == 5) {
        CHECK(s.rows[1].line == 6 && s.rows[1].col == 4 && s.rows[1].len == 8);
        CHECK(s.rows[2].line == 13); /* [[Trip#Nowhere]] */
        CHECK(s.rows[4].line == 4 && s.rows[4].len == 16);
    }
    e200_ns_free(&s);
    CHECK(e200_ns_start_links(&s, P, "Home.md"));
    run_search(&s);
    CHECK_EQ(s.hits, 2); /* both of Trip's; Home's own [[#...]] are not */
    e200_ns_free(&s);
    CHECK(e200_ns_start_links(&s, P, "sub/Notes.md"));
    run_search(&s);
    CHECK_EQ(s.hits, 1);
    e200_ns_free(&s);

    /* Rows added by hand: cut to the limit at a character boundary. */
    e200_ns_init(&s);
    char longer[300];
    memset(longer, 'a', sizeof longer);
    memcpy(longer + E200_NS_ROW_TEXT - 2, "\xE3\x81\x82", 3); /* あ across the limit */
    CHECK(e200_ns_add(&s, E200_NS_HERE, 1, 0, 0, 1, longer, sizeof longer));
    CHECK_EQ(strlen(s.rows[0].text), E200_NS_ROW_TEXT - 2);
    CHECK(strcmp(e200_ns_path(&s, &s.rows[0]), "") == 0);
    e200_ns_free(&s);
}

static size_t line_of(size_t pos)
{
    size_t line = 1;
    for (size_t p = 0; p < pos; p++)
        if (e200_buf_at(&app.ed.buf, p) == '\n') line++;
    return line;
}

static bool note_is(const char *text)
{
    size_t len = e200_buf_len(&app.ed.buf);
    char *got = malloc(len + 1);
    e200_buf_copy(&app.ed.buf, 0, len, got);
    got[len] = '\0';
    bool same = strcmp(got, text) == 0;
    if (!same) fprintf(stderr, "note: \"%s\"\n", got);
    free(got);
    return same;
}

static void settle_search(void)
{
    for (int i = 0; i < 1000 && e200_app_wants_tick(&app); i++) e200_app_tick(&app, 1000, false);
}

static void test_app_places(void)
{
    places_create();
    const e200_display_profile *profile = e200_profile_find("640x200");
    CHECK_EQ(e200_fb_init(&fb, fb_storage, sizeof fb_storage, 640, 200), 0);
    CHECK(e200_app_open(&app, profile, P, P "/Home.md"));

    /* Goto Heading: the headings outside code, the one above the cursor
     * chosen; Enter goes to it. */
    press(E200_KEY_CHAR, 'O', E200_MOD_CTRL | E200_MOD_SHIFT);
    CHECK_EQ(app.mode, E200_APP_RESULTS);
    CHECK_EQ(app.heads.count, 3);
    CHECK_EQ(app.sel, 0);
    if (app.heads.count == 3) CHECK(strcmp(app.heads.rows[2].text, "    Deep one") == 0);
    press(E200_KEY_DOWN, 0, 0);
    press(E200_KEY_ENTER, 0, 0);
    CHECK(at_note(P "/Home.md"));
    CHECK_EQ(line_of(app.ed.cursor), 5);
    CHECK_EQ(app.heads.count, 0);
    press(E200_KEY_CHAR, 'o', E200_MOD_CTRL | E200_MOD_SHIFT);
    CHECK_EQ(app.sel, 1); /* under Plans */
    press(E200_KEY_ESC, 0, 0);
    CHECK_EQ(app.mode, E200_APP_EDIT);

    /* Links into headings and blocks, here and in another note. */
    cursor_in("day two");
    press(E200_KEY_F6, 0, 0);
    CHECK(at_note(P "/Trip.md"));
    CHECK_EQ(line_of(app.ed.cursor), 6);
    cursor_in("link](Home.md#plans)");
    press(E200_KEY_F6, 0, 0);
    CHECK(at_note(P "/Home.md"));
    CHECK_EQ(line_of(app.ed.cursor), 5);
    cursor_in("#Deep one]]");
    size_t from = app.ed.cursor;
    press(E200_KEY_F6, 0, 0);
    CHECK_EQ(line_of(app.ed.cursor), 11);
    press(E200_KEY_LEFT, 0, E200_MOD_ALT); /* Back returns to the link */
    CHECK_EQ(app.ed.cursor, from);
    cursor_in("#^b1");
    press(E200_KEY_F6, 0, 0);
    CHECK_EQ(line_of(app.ed.cursor), 12);
    cursor_in("x](#plans)");
    press(E200_KEY_F6, 0, 0);
    CHECK_EQ(line_of(app.ed.cursor), 5);
    cursor_in("Trip#Nowhere");
    press(E200_KEY_F6, 0, 0);
    CHECK(at_note(P "/Trip.md"));
    CHECK(strcmp(app.msg, "No heading") == 0);
    CHECK_EQ(app.ed.cursor, 0);

    /* Backlinks of Trip, then of Home. */
    press(E200_KEY_F6, 0, E200_MOD_SHIFT);
    settle_search();
    CHECK_EQ(app.mode, E200_APP_RESULTS);
    CHECK_EQ(app.found.hits, 3);
    CHECK(strcmp(app.found_what, "Trip.md") == 0);
    press(E200_KEY_ENTER, 0, 0); /* a note's row: its first place */
    CHECK(at_note(P "/Home.md"));
    CHECK_EQ(line_of(app.ed.cursor), 6);
    CHECK(e200_editor_selection(&app.ed, NULL, NULL)); /* the link, selected */

    /* Search Notes, from the dialog; the note open is searched as shown. */
    press(E200_KEY_HOME, 0, E200_MOD_CTRL);
    type("trip ");
    press(E200_KEY_CHAR, 'f', E200_MOD_CTRL | E200_MOD_SHIFT);
    CHECK_EQ(app.mode, E200_APP_DIALOG);
    type("TRIP");
    press(E200_KEY_ENTER, 0, 0);
    settle_search();
    CHECK_EQ(app.mode, E200_APP_RESULTS);
    CHECK(app.found.done);
    CHECK_EQ(app.found.hits, 8);
    CHECK(app.found.count > 1 && app.found.rows[1].line == 1); /* the unsaved "trip " */
    /* To sub/Notes.md's second line: the match selected. */
    size_t want = 0;
    for (size_t i = 0; i < app.found.count; i++)
        if (app.found.rows[i].line == 2 && app.found.rows[i].note >= 0 &&
            strcmp(e200_ns_path(&app.found, &app.found.rows[i]), "sub/Notes.md") == 0)
            want = i;
    CHECK(want > 0);
    for (size_t i = 0; i < want; i++) press(E200_KEY_DOWN, 0, 0);
    press(E200_KEY_F10, 0, 0);
    CHECK(at_note(P "/sub/Notes.md"));
    size_t a, b;
    CHECK(e200_editor_selection(&app.ed, &a, &b));
    CHECK(a == 22 && b == 26);
    CHECK(file_is(P "/Home.md", "trip " PLACES_HOME)); /* saved on leaving */
    /* Search Results comes back to the list as it was left. */
    press(E200_KEY_MENU, 0, 0);
    press(E200_KEY_CHAR, 's', 0);
    press(E200_KEY_CHAR, 't', 0);
    CHECK_EQ(app.mode, E200_APP_RESULTS);
    CHECK_EQ(app.sel, want);
    press(E200_KEY_F9, 0, 0);
    CHECK_EQ(app.mode, E200_APP_EDIT);
    /* The dialog starts from the selection (the match), else from the
     * last text searched for. */
    press(E200_KEY_CHAR, 'f', E200_MOD_CTRL | E200_MOD_SHIFT);
    CHECK(strcmp(e200_dialog_text(&app.dlg, 0), "trip") == 0);
    press(E200_KEY_ESC, 0, 0);
    press(E200_KEY_RIGHT, 0, 0);
    press(E200_KEY_CHAR, 'f', E200_MOD_CTRL | E200_MOD_SHIFT);
    CHECK(strcmp(e200_dialog_text(&app.dlg, 0), "TRIP") == 0);
    press(E200_KEY_ESC, 0, 0);
    CHECK_EQ(app.mode, E200_APP_EDIT);

    /* Ctrl+L: a line becomes a task, the box is ticked and cleared, an
     * item gets a box; a selection does every line, as one undo step. */
    put(P "/Tasks.md", "buy milk\n- eggs\n\n> quoted");
    CHECK(e200_app_open_file(&app, P "/Tasks.md"));
    press(E200_KEY_HOME, 0, E200_MOD_CTRL);
    press(E200_KEY_CHAR, 'l', E200_MOD_CTRL);
    CHECK(note_is("- [ ] buy milk\n- eggs\n\n> quoted"));
    CHECK_EQ(app.ed.cursor, 6);
    press(E200_KEY_CHAR, 'L', E200_MOD_CTRL);
    CHECK(note_is("- [x] buy milk\n- eggs\n\n> quoted"));
    press(E200_KEY_CHAR, 'l', E200_MOD_CTRL);
    CHECK(note_is("- [ ] buy milk\n- eggs\n\n> quoted"));
    e200_editor_select_all(&app.ed);
    press(E200_KEY_CHAR, 'l', E200_MOD_CTRL);
    CHECK(note_is("- [x] buy milk\n- [ ] eggs\n\n> - [ ] quoted"));
    press(E200_KEY_CHAR, 'z', E200_MOD_CTRL);
    CHECK(note_is("- [ ] buy milk\n- eggs\n\n> quoted"));
    press(E200_KEY_HOME, 0, E200_MOD_CTRL);
    type("# H");
    press(E200_KEY_ENTER, 0, 0);
    press(E200_KEY_UP, 0, 0);
    press(E200_KEY_CHAR, 'l', E200_MOD_CTRL);
    CHECK(strcmp(app.msg, "Not a list") == 0);

    e200_app_close(&app);
    places_remove();
}

int main(void)
{
    test_md_style();
    test_md_links();
    test_paths();
    test_vault_listing();
    test_app_links();
    test_app_browser_and_switcher();
    test_session_file();
    test_app_session();
    test_md_parts();
    test_hanging_indent();
    test_notesearch();
    test_app_places();
    return check_report("test_vault");
}
