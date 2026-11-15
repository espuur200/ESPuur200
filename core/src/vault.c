#define _POSIX_C_SOURCE 200809L

#include "e200/vault.h"

#include "e200/safefile.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* ---- Small helpers ------------------------------------------------------ */

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int cmp_nocase(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned char x = (unsigned char)lower(*a), y = (unsigned char)lower(*b);
        if (x != y) return x < y ? -1 : 1;
        if (x == 0) return strcmp(a, b); /* never reached with a difference */
    }
}

/* Compare ignoring case, then by exact bytes so the order is total. */
static int cmp_names(const char *a, const char *b)
{
    int c = cmp_nocase(a, b);
    return c ? c : strcmp(a, b);
}

static bool eq_nocase_n(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

static char *dup_str(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

/* ---- Paths -------------------------------------------------------------- */

bool e200_path_join(char *out, size_t cap, const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    if (b[0] == '/' || la == 0) {
        if (lb >= cap) return false;
        memcpy(out, b, lb + 1);
        return true;
    }
    bool slash = a[la - 1] != '/';
    if (la + (slash ? 1 : 0) + lb >= cap) return false;
    memcpy(out, a, la);
    if (slash) out[la++] = '/';
    memcpy(out + la, b, lb + 1);
    return true;
}

void e200_path_dir(const char *path, char *out, size_t cap)
{
    const char *slash = strrchr(path, '/');
    size_t n = slash ? (size_t)(slash - path) : 0;
    if (!slash) {
        path = ".";
        n = 1;
    } else if (n == 0) {
        n = 1; /* "/file" is in "/" */
    }
    if (n >= cap) n = cap - 1;
    memcpy(out, path, n);
    out[n] = '\0';
}

bool e200_path_normalize(char *path)
{
    bool absolute = path[0] == '/';
    size_t len = strlen(path);
    /* Offsets in the output where each kept part starts. */
    size_t starts[E200_PATH_MAX / 2];
    size_t depth = 0, out = absolute ? 1 : 0, i = absolute ? 1 : 0;

    while (i < len) {
        size_t j = i;
        while (j < len && path[j] != '/') j++;
        size_t n = j - i;
        if (n == 0 || (n == 1 && path[i] == '.')) {
            /* empty or "." part: drop */
        } else if (n == 2 && path[i] == '.' && path[i + 1] == '.') {
            if (depth == 0) return false;
            out = starts[--depth];
        } else {
            if (depth >= sizeof starts / sizeof starts[0]) return false;
            starts[depth++] = out;
            if (out > (absolute ? 1u : 0u)) path[out++] = '/';
            memmove(path + out, path + i, n);
            out += n;
        }
        i = j + 1;
    }
    if (out == 0) path[out++] = '.';
    path[out] = '\0';
    return true;
}

const char *e200_path_inside(const char *root, const char *path)
{
    size_t n = strlen(root);
    while (n > 1 && root[n - 1] == '/') n--;
    if (n == 1 && root[0] == '.') {
        /* The current directory holds every relative path. */
        if (path[0] == '/') return NULL;
        return (path[0] == '.' && path[1] == '/') ? path + 2 : path;
    }
    if (strncmp(root, path, n) != 0) return NULL;
    if (n == 1 && root[0] == '/') return path + 1;
    if (path[n] != '/') return NULL;
    return path + n + 1;
}

bool e200_path_is_note(const char *name)
{
    size_t n = strlen(name);
    if (n > 3 && eq_nocase_n(name + n - 3, ".md", 3)) return true;
    if (n > 9 && eq_nocase_n(name + n - 9, ".markdown", 9)) return true;
    return false;
}

e200_path_kind e200_path_stat(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return E200_PATH_MISSING;
    if (S_ISDIR(st.st_mode)) return E200_PATH_DIR;
    if (S_ISREG(st.st_mode)) return E200_PATH_FILE;
    return E200_PATH_OTHER;
}

bool e200_path_make_dirs(const char *path)
{
    char part[E200_PATH_MAX];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof part) return false;
    memcpy(part, path, n + 1);
    /* Cut the path at each '/' in turn, so parents are made before children. */
    for (size_t i = 1; i <= n; i++) {
        if (part[i] != '/' && part[i] != '\0') continue;
        char keep = part[i];
        part[i] = '\0';
        e200_path_kind kind = e200_path_stat(part);
        if (kind == E200_PATH_MISSING) {
            if (mkdir(part, 0777) != 0) return false;
        } else if (kind != E200_PATH_DIR) {
            return false; /* a file is in the way */
        }
        part[i] = keep;
    }
    return true;
}

/* ---- Directory listing -------------------------------------------------- */

static int cmp_entries(const void *pa, const void *pb)
{
    const e200_dir_entry *a = pa, *b = pb;
    if (a->is_dir != b->is_dir) return a->is_dir ? -1 : 1;
    return cmp_names(a->name, b->name);
}

void e200_dir_free(e200_dir_list *list)
{
    for (size_t i = 0; i < list->count; i++) free(list->items[i].name);
    free(list->items);
    list->items = NULL;
    list->count = 0;
}

/* Find one leftover of an interrupted save in `dir` and recover its file.
 * Returns false when there is none, or it cannot be named or recovered
 * (it then stays hidden, and is tried again at the next listing). The
 * folder is closed before anything in it is renamed. */
static bool recover_one(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return false;
    char base[E200_PATH_MAX];
    bool found = false;
    struct dirent *de;
    while (!found && (de = readdir(d)) != NULL) {
        size_t n = e200_safe_leftover(de->d_name);
        if (n == 0) continue;
        char full[E200_PATH_MAX];
        if (!e200_path_join(full, sizeof full, dir, de->d_name)) continue;
        size_t cut = strlen(full) - (strlen(de->d_name) - n);
        memcpy(base, full, cut);
        base[cut] = '\0';
        found = true;
    }
    closedir(d);
    return found && e200_safe_recover(base);
}

static bool read_dir(const char *dir, e200_dir_list *out, bool recover)
{
    out->items = NULL;
    out->count = 0;
    DIR *d = opendir(dir);
    if (!d) return false;

    size_t cap = 0;
    bool ok = true;
    bool leftovers = false;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        if (e200_safe_leftover(de->d_name)) {
            leftovers = true;
            continue;
        }
        char full[E200_PATH_MAX];
        if (!e200_path_join(full, sizeof full, dir, de->d_name)) continue;
        e200_path_kind kind = e200_path_stat(full);
        if (kind != E200_PATH_DIR && kind != E200_PATH_FILE) continue;
        if (out->count == cap) {
            size_t new_cap = cap ? cap * 2 : 32;
            e200_dir_entry *p = realloc(out->items, new_cap * sizeof *p);
            if (!p) {
                ok = false;
                break;
            }
            out->items = p;
            cap = new_cap;
        }
        char *name = dup_str(de->d_name);
        if (!name) {
            ok = false;
            break;
        }
        out->items[out->count].name = name;
        out->items[out->count].is_dir = kind == E200_PATH_DIR;
        out->count++;
    }
    closedir(d);
    if (!ok) {
        e200_dir_free(out);
        return false;
    }
    if (leftovers && recover) {
        /* Each recovery removes or renames at least one leftover; the
         * bound only guards against one that cannot be removed. Then list
         * again, since a recovered note may have been missing from this
         * list. */
        for (int i = 0; i < 64 && recover_one(dir); i++) {
        }
        e200_dir_free(out);
        return read_dir(dir, out, false);
    }
    if (out->count > 1) qsort(out->items, out->count, sizeof *out->items, cmp_entries);
    return true;
}

bool e200_dir_read(const char *dir, e200_dir_list *out)
{
    return read_dir(dir, out, true);
}

/* ---- Note index --------------------------------------------------------- */

void e200_vault_index_free(e200_vault_index *index)
{
    for (size_t i = 0; i < index->count; i++) free(index->paths[i]);
    free(index->paths);
    index->paths = NULL;
    index->count = 0;
    index->truncated = false;
}

typedef struct {
    e200_vault_index *index;
    size_t cap;
    const char *root;
} scan_ctx;

/* Scan root/rel. Returns false only when memory runs out. */
static bool scan_dir(scan_ctx *ctx, const char *rel, int depth)
{
    char dir[E200_PATH_MAX];
    if (!e200_path_join(dir, sizeof dir, ctx->root, rel)) {
        ctx->index->truncated = true;
        return true;
    }
    e200_dir_list list;
    if (!e200_dir_read(rel[0] ? dir : ctx->root, &list)) return true; /* unreadable: skip */

    bool ok = true;
    for (size_t i = 0; ok && i < list.count; i++) {
        char child[E200_PATH_MAX];
        if (!e200_path_join(child, sizeof child, rel, list.items[i].name)) {
            ctx->index->truncated = true;
            continue;
        }
        if (list.items[i].is_dir) {
            if (depth >= E200_VAULT_MAX_DEPTH)
                ctx->index->truncated = true;
            else
                ok = scan_dir(ctx, child, depth + 1);
        } else if (e200_path_is_note(list.items[i].name)) {
            if (ctx->index->count >= E200_VAULT_MAX_NOTES) {
                ctx->index->truncated = true;
                break;
            }
            if (ctx->index->count == ctx->cap) {
                size_t new_cap = ctx->cap ? ctx->cap * 2 : 64;
                char **p = realloc(ctx->index->paths, new_cap * sizeof *p);
                if (!p) {
                    ok = false;
                    break;
                }
                ctx->index->paths = p;
                ctx->cap = new_cap;
            }
            char *copy = dup_str(child);
            if (!copy) {
                ok = false;
                break;
            }
            ctx->index->paths[ctx->index->count++] = copy;
        }
    }
    e200_dir_free(&list);
    return ok;
}

static int cmp_paths(const void *pa, const void *pb)
{
    return cmp_names(*(char *const *)pa, *(char *const *)pb);
}

bool e200_vault_scan(const char *root, e200_vault_index *out)
{
    out->paths = NULL;
    out->count = 0;
    out->truncated = false;
    if (e200_path_stat(root) != E200_PATH_DIR) return false;

    scan_ctx ctx = {out, 0, root};
    if (!scan_dir(&ctx, "", 0)) {
        e200_vault_index_free(out);
        return false;
    }
    if (out->count > 1) qsort(out->paths, out->count, sizeof *out->paths, cmp_paths);
    return true;
}

/* Length of a note path without its .md or .markdown extension. */
static size_t stem_len(const char *path)
{
    size_t n = strlen(path);
    if (n > 3 && eq_nocase_n(path + n - 3, ".md", 3)) return n - 3;
    if (n > 9 && eq_nocase_n(path + n - 9, ".markdown", 9)) return n - 9;
    return n;
}

long e200_vault_find(const e200_vault_index *index, const char *target, size_t target_len)
{
    /* Compare without the extension on either side. */
    if (target_len > 3 && eq_nocase_n(target + target_len - 3, ".md", 3)) target_len -= 3;
    while (target_len > 0 && target[0] == '/') {
        target++;
        target_len--;
    }
    if (target_len == 0) return -1;

    long best = -1;
    size_t best_len = 0;
    for (size_t i = 0; i < index->count; i++) {
        const char *path = index->paths[i];
        size_t stem = stem_len(path);
        if (stem == target_len && eq_nocase_n(path, target, target_len)) return (long)i;
        /* Otherwise the target must match the end of the path, starting at a
         * folder boundary. */
        if (stem > target_len && path[stem - target_len - 1] == '/' &&
            eq_nocase_n(path + stem - target_len, target, target_len)) {
            if (best < 0 || stem < best_len) {
                best = (long)i;
                best_len = stem;
            }
        }
    }
    return best;
}

static bool contains_nocase(const char *hay, const char *needle, size_t n)
{
    size_t h = strlen(hay);
    if (n > h) return false;
    for (size_t i = 0; i + n <= h; i++)
        if (eq_nocase_n(hay + i, needle, n)) return true;
    return false;
}

bool e200_vault_match(const char *path, const char *query)
{
    const char *p = query;
    while (*p) {
        while (*p == ' ') p++;
        const char *word = p;
        while (*p && *p != ' ') p++;
        if (p > word && !contains_nocase(path, word, (size_t)(p - word))) return false;
    }
    return true;
}
