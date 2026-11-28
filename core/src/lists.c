/* The lists of Cash Flows and List Stat (lists.h). */
#include "e200/lists.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "e200/safefile.h"
#include "e200/vault.h"

void e200_list_init(e200_list *l)
{
    memset(l, 0, sizeof *l);
    l->file_mtime = -1;
}

void e200_list_free(e200_list *l)
{
    free(l->rows);
    e200_list_init(l);
}

static bool room(e200_list *l, int n)
{
    if (n > E200_LIST_MAX) return false;
    if (n <= l->cap) return true;
    int cap = l->cap ? l->cap * 2 : 32;
    while (cap < n) cap *= 2;
    e200_list_row *r = realloc(l->rows, (size_t)cap * sizeof *r);
    if (!r) return false;
    l->rows = r;
    l->cap = cap;
    return true;
}

static void note_file(e200_list *l, const char *path)
{
    struct stat st;
    if (path && stat(path, &st) == 0) {
        l->file_mtime = (long long)st.st_mtime;
        l->file_size = (long long)st.st_size;
    } else {
        l->file_mtime = l->file_size = -1;
    }
}

/* One field: a number, or "-" for a blank; false for anything else. */
static bool field(const char *s, e200_dec *v, bool *has)
{
    if (strcmp(s, "-") == 0) {
        *has = false;
        return true;
    }
    *has = !e200_dec_failed(e200_dec_parse(s, v));
    return *has;
}

bool e200_list_load(e200_list *l, const char *path)
{
    if (!path) return false;
    e200_safe_recover(path);
    FILE *f = fopen(path, "rb");
    if (!f) {
        bool missing = e200_path_stat(path) == E200_PATH_MISSING;
        if (missing) {
            l->n = 0;
            note_file(l, NULL);
        }
        return missing;
    }
    e200_list in;
    e200_list_init(&in);
    char line[160];
    bool ok = true;
    while (ok && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n#")] = '\0';
        char a[64], b[64];
        int k = sscanf(line, "%63s %63s", a, b);
        if (k < 1) continue;
        e200_list_row r = {{e200_dec_zero, e200_dec_zero}, 0};
        bool h0 = false, h1 = false;
        if (!field(a, &r.v[0], &h0) && strcmp(a, "-") != 0) continue; /* not a row */
        if (k == 2 && !field(b, &r.v[1], &h1)) h1 = false;
        r.has = (uint8_t)((h0 ? 1 : 0) | (h1 ? 2 : 0));
        if (!r.has) continue;
        ok = room(&in, in.n + 1);
        if (ok) in.rows[in.n++] = r;
    }
    ok = ok && !ferror(f);
    fclose(f);
    if (!ok) {
        free(in.rows);
        return false;
    }
    free(l->rows);
    l->rows = in.rows;
    l->n = in.n;
    l->cap = in.cap;
    note_file(l, path);
    return true;
}

bool e200_list_reload(e200_list *l, const char *path)
{
    struct stat st;
    long long m = -1, z = -1;
    if (path && stat(path, &st) == 0) {
        m = (long long)st.st_mtime;
        z = (long long)st.st_size;
    }
    if (m == l->file_mtime && z == l->file_size) return true;
    return e200_list_load(l, path);
}

bool e200_list_save(e200_list *l, const char *path)
{
    if (!path) return false;
    char dir[E200_PATH_MAX];
    const char *slash = strrchr(path, '/');
    if (slash && slash > path && (size_t)(slash - path) < sizeof dir) {
        memcpy(dir, path, (size_t)(slash - path));
        dir[slash - path] = '\0';
        if (!e200_path_make_dirs(dir)) return false;
    }
    FILE *f = e200_safe_begin(path);
    if (!f) return false;
    bool ok = true;
    for (int i = 0; i < l->n && ok; i++) {
        const e200_list_row *r = &l->rows[i];
        char a[E200_DEC_TEXT_MAX] = "-", b[E200_DEC_TEXT_MAX];
        if (r->has & 1) e200_dec_to_string(r->v[0], a, sizeof a);
        if (r->has & 2) {
            e200_dec_to_string(r->v[1], b, sizeof b);
            ok = fprintf(f, "%s %s\n", a, b) > 0;
        } else if (r->has & 1) {
            ok = fprintf(f, "%s\n", a) > 0;
        }
    }
    ok = e200_safe_finish(f, path, ok);
    note_file(l, path);
    return ok;
}

bool e200_list_set(e200_list *l, int i, int col, e200_dec v)
{
    if (i < 0 || i > l->n || col < 0 || col > 1) return false;
    if (i == l->n) {
        if (!room(l, l->n + 1)) return false;
        l->rows[l->n++] = (e200_list_row){{e200_dec_zero, e200_dec_zero}, 0};
    }
    l->rows[i].v[col] = v;
    l->rows[i].has |= (uint8_t)(1u << col);
    return true;
}

bool e200_list_insert(e200_list *l, int i)
{
    if (i < 0 || i > l->n || !room(l, l->n + 1)) return false;
    memmove(&l->rows[i + 1], &l->rows[i], (size_t)(l->n - i) * sizeof l->rows[0]);
    l->rows[i] = (e200_list_row){{e200_dec_zero, e200_dec_zero}, 0};
    l->n++;
    return true;
}

void e200_list_delete(e200_list *l, int i)
{
    if (i < 0 || i >= l->n) return;
    memmove(&l->rows[i], &l->rows[i + 1], (size_t)(l->n - i - 1) * sizeof l->rows[0]);
    l->n--;
}

void e200_list_clear(e200_list *l)
{
    l->n = 0;
}

void e200_list_swap(e200_list *l)
{
    for (int i = 0; i < l->n; i++) {
        e200_list_row *r = &l->rows[i];
        e200_dec t = r->v[0];
        r->v[0] = r->v[1];
        r->v[1] = t;
        r->has = (uint8_t)(((r->has & 1) << 1) | ((r->has & 2) >> 1));
    }
}

static int sort_col;

static int by_col(const void *pa, const void *pb)
{
    const e200_list_row *a = pa, *b = pb;
    bool ha = a->has & (1u << sort_col), hb = b->has & (1u << sort_col);
    if (ha != hb) return ha ? -1 : 1;
    if (!ha) return 0;
    return e200_dec_cmp(a->v[sort_col], b->v[sort_col]);
}

void e200_list_sort(e200_list *l, int col)
{
    /* Equal values keep their order: insertion sort, as lists are short. */
    sort_col = col & 1;
    for (int i = 1; i < l->n; i++) {
        e200_list_row r = l->rows[i];
        int j = i - 1;
        while (j >= 0 && by_col(&l->rows[j], &r) > 0) {
            l->rows[j + 1] = l->rows[j];
            j--;
        }
        l->rows[j + 1] = r;
    }
}

int e200_list_column(const e200_list *l, int col, bool both, e200_dec *out)
{
    int k = 0;
    unsigned need = both ? 3u : 1u << col;
    for (int i = 0; i < l->n; i++)
        if ((l->rows[i].has & need) == need) out[k++] = l->rows[i].v[col];
    return k;
}
