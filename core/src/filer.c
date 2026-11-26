/* Filer's windows (filer.h). */
#include "e200/filer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/safefile.h"

void e200_filer_opts_init(e200_filer_opts *o)
{
    memset(o, 0, sizeof *o);
    o->sort = E200_FILER_BY_NAME;
    strcpy(o->filter, "*");
}

void e200_filer_pane_init(e200_filer_pane *p, const e200_fs *fs, const char *root)
{
    memset(p, 0, sizeof *p);
    p->fs = fs;
    p->root = root;
}

void e200_filer_pane_free(e200_filer_pane *p)
{
    free(p->items);
    free(p->names);
    p->items = NULL;
    p->names = NULL;
    p->count = p->cap = p->names_len = p->names_cap = 0;
}

const char *e200_filer_name(const e200_filer_pane *p, size_t i)
{
    return i < p->count ? p->names + p->items[i].name : "";
}

bool e200_filer_path(const e200_filer_pane *p, long i, char *out, size_t cap)
{
    char dir[E200_PATH_MAX];
    if (p->rel[0]) {
        if (!e200_path_join(dir, sizeof dir, p->root, p->rel)) return false;
    } else {
        if (strlen(p->root) >= sizeof dir) return false;
        strcpy(dir, p->root);
    }
    if (i < 0) {
        if (strlen(dir) >= cap) return false;
        strcpy(out, dir);
        return true;
    }
    if ((size_t)i >= p->count) return false;
    return e200_path_join(out, cap, dir, e200_filer_name(p, (size_t)i));
}

void e200_filer_shown_path(const e200_filer_pane *p, char *out, size_t cap)
{
    snprintf(out, cap, "/%s", p->rel);
}

bool e200_filer_resolve(const char *from, const char *typed, char *rel, size_t cap)
{
    char buf[E200_PATH_MAX];
    while (*typed == ' ') typed++;
    int n;
    if (typed[0] == '/')
        n = snprintf(buf, sizeof buf, "%s", typed + 1);
    else if (from[0])
        n = snprintf(buf, sizeof buf, "%s/%s", from, typed);
    else
        n = snprintf(buf, sizeof buf, "%s", typed);
    if (n < 0 || (size_t)n >= sizeof buf) return false;
    /* Trailing blanks are not part of a name typed. */
    while (n > 0 && buf[n - 1] == ' ') buf[--n] = '\0';
    if (buf[0] == '\0') {
        rel[0] = '\0';
        return cap > 0;
    }
    if (!e200_path_normalize(buf)) return false;
    if (strcmp(buf, ".") == 0) buf[0] = '\0';
    if (strlen(buf) >= cap) return false;
    strcpy(rel, buf);
    return true;
}

/* ---- Filter ---------------------------------------------------------------- */

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* '*' and '?' over [p, pe) against the whole of s. */
static bool glob(const char *p, const char *pe, const char *s)
{
    const char *star = NULL, *back = NULL;
    while (*s) {
        if (p < pe && *p == '*') {
            star = ++p;
            back = s;
        } else if (p < pe && (*p == '?' || lower(*p) == lower(*s))) {
            if (*p == '?') { /* one whole character, not one byte */
                s++;
                while ((*s & 0xC0) == 0x80) s++;
                p++;
                continue;
            }
            p++;
            s++;
        } else if (star) {
            p = star;
            s = ++back;
        } else {
            return false;
        }
    }
    while (p < pe && *p == '*') p++;
    return p == pe;
}

bool e200_filer_match(const char *filter, const char *name)
{
    const char *p = filter;
    bool any = false;
    while (*p) {
        while (*p == ';' || *p == ' ') p++;
        const char *e = p;
        while (*e && *e != ';' && *e != ' ') e++;
        if (e > p) {
            any = true;
            /* DOS's "*.*" means every file, with or without a dot. */
            if ((e - p == 3 && memcmp(p, "*.*", 3) == 0) || glob(p, e, name)) return true;
        }
        p = e;
    }
    return !any;
}

/* ---- Reading --------------------------------------------------------------- */

typedef struct {
    e200_filer_pane *p;
    const e200_filer_opts *o;
    bool leftovers;  /* an interrupted save's file was seen */
    bool failed;     /* memory ran out */
    char dir[E200_PATH_MAX];
} read_ctx;

static bool add(e200_filer_pane *p, const char *name, const e200_fs_info *info, bool up)
{
    if (p->count == p->cap) {
        size_t cap = p->cap ? p->cap * 2 : 64;
        e200_filer_entry *n = realloc(p->items, cap * sizeof *n);
        if (!n) return false;
        p->items = n;
        p->cap = cap;
    }
    size_t len = strlen(name) + 1;
    if (p->names_len + len > p->names_cap) {
        size_t cap = p->names_cap ? p->names_cap : 1024;
        while (p->names_len + len > cap) cap *= 2;
        char *n = realloc(p->names, cap);
        if (!n) return false;
        p->names = n;
        p->names_cap = cap;
    }
    memcpy(p->names + p->names_len, name, len);
    e200_filer_entry *e = &p->items[p->count++];
    memset(e, 0, sizeof *e);
    e->name = p->names_len;
    e->info = *info;
    e->up = up;
    p->names_len += len;
    return true;
}

static bool is_part(const char *name)
{
    size_t n = strlen(name), s = strlen(E200_FILER_PART);
    return name[0] == '.' && n > s + 1 && strcmp(name + n - s, E200_FILER_PART) == 0;
}

static bool on_entry(void *arg, const char *name, const e200_fs_info *info)
{
    read_ctx *c = arg;
    if (is_part(name)) {
        /* Left by a copy that a cut or a reset stopped. */
        char full[E200_PATH_MAX];
        if (e200_path_join(full, sizeof full, c->dir, name)) c->p->fs->remove(c->p->fs->ctx, full);
        return true;
    }
    if (e200_safe_leftover(name)) {
        c->leftovers = true;
        return true;
    }
    if (name[0] == '.' && !c->o->hidden) return true;
    if (info->kind != E200_FS_DIR && info->kind != E200_FS_FILE) return true;
    if (info->kind == E200_FS_FILE && !e200_filer_match(c->o->filter, name)) return true;
    if (c->p->count >= E200_FILER_MAX_ENTRIES + 1) {
        c->p->truncated = true;
        return false;
    }
    if (!add(c->p, name, info, false)) {
        c->failed = true;
        return false;
    }
    return true;
}

static const char *sort_names; /* for the comparison below */
static const e200_filer_opts *sort_opts;

static int cmp_name(const char *a, const char *b)
{
    for (;; a++, b++) {
        char x = lower(*a), y = lower(*b);
        if (x != y || !x) return (unsigned char)x - (unsigned char)y;
    }
}

static const char *ext_of(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot && dot != name ? dot + 1 : "";
}

static int cmp_entry(const void *va, const void *vb)
{
    const e200_filer_entry *a = va, *b = vb;
    if (a->up != b->up) return a->up ? -1 : 1;
    bool da = a->info.kind == E200_FS_DIR, db = b->info.kind == E200_FS_DIR;
    if (da != db) return da ? -1 : 1;
    const char *na = sort_names + a->name, *nb = sort_names + b->name;
    int r = 0;
    switch (sort_opts->sort) {
    case E200_FILER_BY_EXT: r = cmp_name(ext_of(na), ext_of(nb)); break;
    case E200_FILER_BY_DATE: r = a->info.mtime < b->info.mtime ? -1 : a->info.mtime > b->info.mtime; break;
    case E200_FILER_BY_SIZE:
        r = a->info.size < b->info.size ? -1 : a->info.size > b->info.size;
        break;
    default: break;
    }
    if (r == 0) r = cmp_name(na, nb);
    if (r == 0) r = strcmp(na, nb);
    return sort_opts->descending ? -r : r;
}

e200_fs_err e200_filer_read(e200_filer_pane *p, const e200_filer_opts *o, const char *select)
{
    /* What was chosen and tagged, by name, to find again. */
    char chosen[E200_PATH_MAX] = "";
    if (select)
        snprintf(chosen, sizeof chosen, "%s", select);
    else if (p->sel < p->count)
        snprintf(chosen, sizeof chosen, "%s", e200_filer_name(p, p->sel));
    size_t ntag = e200_filer_tagged(p);
    char *old_names = NULL;
    size_t *tags = NULL;
    if (ntag) {
        old_names = p->names;
        tags = malloc(ntag * sizeof *tags);
        size_t k = 0;
        for (size_t i = 0; tags && i < p->count; i++)
            if (p->items[i].tagged) tags[k++] = p->items[i].name;
        p->names = NULL;
        p->names_cap = 0;
    }
    p->count = 0;
    p->names_len = 0;
    p->truncated = false;

    read_ctx c;
    memset(&c, 0, sizeof c);
    c.p = p;
    c.o = o;
    e200_fs_err err = E200_FS_OK;
    if (!e200_filer_path(p, -1, c.dir, sizeof c.dir)) err = E200_FS_BAD_NAME;
    if (p->rel[0]) {
        e200_fs_info up = {E200_FS_DIR, 0, 0};
        if (!add(p, "..", &up, true)) err = E200_FS_NO_MEMORY;
    }
    size_t base = p->count;
    for (int pass = 0; err == E200_FS_OK && pass < 2; pass++) {
        p->count = base;
        p->truncated = false;
        c.leftovers = false;
        err = p->fs->list(p->fs->ctx, c.dir, on_entry, &c);
        if (c.failed) err = E200_FS_NO_MEMORY;
        if (err != E200_FS_OK || !c.leftovers || p->fs != &e200_fs_local) break;
        /* Put an interrupted save right, as the editor's listing does,
         * then list again. */
        e200_dir_list l;
        if (e200_dir_read(c.dir, &l)) e200_dir_free(&l);
    }
    if (err != E200_FS_OK) p->count = base;

    sort_names = p->names;
    sort_opts = o;
    if (p->count > 1) qsort(p->items, p->count, sizeof *p->items, cmp_entry);

    for (size_t k = 0; k < ntag && tags; k++)
        for (size_t i = 0; i < p->count; i++)
            if (!p->items[i].up && strcmp(e200_filer_name(p, i), old_names + tags[k]) == 0)
                p->items[i].tagged = true;
    free(tags);
    free(old_names);

    p->sel = 0;
    for (size_t i = 0; chosen[0] && i < p->count; i++)
        if (strcmp(e200_filer_name(p, i), chosen) == 0) p->sel = i;
    if (p->top > p->sel) p->top = p->sel;
    return err;
}

e200_fs_err e200_filer_go(e200_filer_pane *p, const e200_filer_opts *o, const char *rel,
                          const char *select)
{
    char old[E200_PATH_MAX];
    strcpy(old, p->rel);
    if (strlen(rel) >= sizeof p->rel) return E200_FS_BAD_NAME;
    char full[E200_PATH_MAX];
    e200_fs_info info;
    strcpy(p->rel, rel);
    bool ok = e200_filer_path(p, -1, full, sizeof full);
    e200_fs_err err = ok ? p->fs->stat(p->fs->ctx, full, &info) : E200_FS_BAD_NAME;
    if (err == E200_FS_OK && info.kind != E200_FS_DIR) err = E200_FS_MISSING;
    if (err != E200_FS_OK) {
        strcpy(p->rel, old);
        return err;
    }
    e200_filer_tag_all(p, false);
    p->sel = p->top = 0;
    p->count = 0;
    err = e200_filer_read(p, o, select ? select : "");
    if (err != E200_FS_OK) {
        strcpy(p->rel, old);
        e200_filer_read(p, o, NULL);
    }
    return err;
}

bool e200_filer_up(e200_filer_pane *p, const e200_filer_opts *o)
{
    if (!p->rel[0]) return false;
    char parent[E200_PATH_MAX], child[E200_PATH_MAX];
    const char *slash = strrchr(p->rel, '/');
    snprintf(child, sizeof child, "%s", slash ? slash + 1 : p->rel);
    if (slash) {
        size_t n = (size_t)(slash - p->rel);
        memcpy(parent, p->rel, n);
        parent[n] = '\0';
    } else {
        parent[0] = '\0';
    }
    return e200_filer_go(p, o, parent, child) == E200_FS_OK;
}

/* ---- Tags and counts --------------------------------------------------------- */

void e200_filer_tag(e200_filer_pane *p, size_t i, bool on)
{
    if (i < p->count && !p->items[i].up) p->items[i].tagged = on;
}

void e200_filer_tag_all(e200_filer_pane *p, bool on)
{
    for (size_t i = 0; i < p->count; i++) e200_filer_tag(p, i, on);
}

size_t e200_filer_tagged(const e200_filer_pane *p)
{
    size_t n = 0;
    for (size_t i = 0; i < p->count; i++) n += p->items[i].tagged;
    return n;
}

void e200_filer_count(const e200_filer_pane *p, bool tagged_only, e200_filer_counts *out)
{
    memset(out, 0, sizeof *out);
    for (size_t i = 0; i < p->count; i++) {
        const e200_filer_entry *e = &p->items[i];
        if (e->up || (tagged_only && !e->tagged)) continue;
        if (e->info.kind == E200_FS_DIR) {
            out->dirs++;
        } else {
            out->files++;
            out->bytes += e->info.size;
        }
    }
}

bool e200_filer_seek(e200_filer_pane *p, const char *prefix, size_t from)
{
    size_t n = strlen(prefix);
    if (n == 0) return false;
    for (size_t k = 0; k < p->count; k++) {
        size_t i = (from + k) % p->count;
        if (p->items[i].up) continue;
        const char *name = e200_filer_name(p, i);
        size_t j = 0;
        while (j < n && name[j] && lower(name[j]) == lower(prefix[j])) j++;
        if (j == n) {
            p->sel = i;
            return true;
        }
    }
    return false;
}

void e200_filer_thousands(unsigned long long n, char *out, size_t cap)
{
    char digits[32];
    int len = snprintf(digits, sizeof digits, "%llu", n);
    size_t k = 0;
    for (int i = 0; i < len && k + 1 < cap; i++) {
        out[k++] = digits[i];
        int left = len - 1 - i;
        if (left > 0 && left % 3 == 0 && k + 1 < cap) out[k++] = ',';
    }
    if (cap) out[k < cap ? k : cap - 1] = '\0';
}
