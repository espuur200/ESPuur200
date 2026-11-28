/* Calc's applications for tools/hpcalc_compare.py: one key script a line
 * on stdin, each run on a fresh calculator, and what it leaves on stdout:
 * "x VALUE" (X with every digit, as e200_dec_to_string writes it), or
 * "box TEXT" when a message box is open.
 *
 * A script is words separated by spaces: "text" types its characters;
 * Enter, Esc, Tab, Up, Down, Left, Right, Home, End, PgUp, PgDn, Del,
 * Backspace and F1-F10 are those keys; Ctrl+x and Shift+x a key with that
 * modifier; Alt alone the menu key; Wait=N is nothing here (DOSBox's
 * pause). The same scripts drive HP Calc in DOSBox.
 *
 * With a folder as the argument, the Solver's catalog and the lists are
 * DIR/calc/equations.txt, cashflow.txt and stat.txt (kept between lines);
 * without one the Solver has no catalog. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e200/calc_app.h"
#include "e200/profile.h"

static const struct {
    const char *name;
    e200_key key;
} names[] = {
    {"Enter", E200_KEY_ENTER}, {"Esc", E200_KEY_ESC},      {"Tab", E200_KEY_TAB},
    {"Up", E200_KEY_UP},       {"Down", E200_KEY_DOWN},    {"Left", E200_KEY_LEFT},
    {"Right", E200_KEY_RIGHT}, {"Home", E200_KEY_HOME},    {"End", E200_KEY_END},
    {"PgUp", E200_KEY_PAGE_UP}, {"PgDn", E200_KEY_PAGE_DOWN}, {"Del", E200_KEY_DELETE},
    {"Backspace", E200_KEY_BACKSPACE}, {"Alt", E200_KEY_MENU},
};

/* One word as a key; false if it is not one. */
static bool key_of(const char *w, e200_key_event *ev)
{
    *ev = (e200_key_event){E200_KEY_NONE, 0, 0};
    for (;;) {
        if (strncmp(w, "Ctrl+", 5) == 0) {
            ev->mods |= E200_MOD_CTRL;
            w += 5;
        } else if (strncmp(w, "Shift+", 6) == 0) {
            ev->mods |= E200_MOD_SHIFT;
            w += 6;
        } else {
            break;
        }
    }
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (strcmp(w, names[i].name) == 0) {
            ev->key = names[i].key;
            return true;
        }
    if (w[0] == 'F' && w[1] >= '1' && w[1] <= '9') {
        int f = atoi(w + 1);
        if (f < 1 || f > 10) return false;
        ev->key = (e200_key)(E200_KEY_F1 + f - 1);
        return true;
    }
    if (w[0] && !w[1]) {
        ev->key = E200_KEY_CHAR;
        ev->ch = (uint32_t)(unsigned char)w[0];
        return true;
    }
    return false;
}

static void press(e200_calc_app *a, e200_key_event ev)
{
    e200_calc_host_app.key(a, &ev);
}

/* Run one script; false (with a message on stderr) if a word is not a key. */
static bool run(e200_calc_app *a, char *line)
{
    char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '"') {
            char *end = strchr(p + 1, '"');
            if (!end) {
                fprintf(stderr, "calc_oracle: no closing quote\n");
                return false;
            }
            for (char *c = p + 1; c < end; c++)
                press(a, (e200_key_event){E200_KEY_CHAR, (uint32_t)(unsigned char)*c, 0});
            p = end + 1;
            continue;
        }
        char word[32];
        size_t n = strcspn(p, " \t");
        if (n >= sizeof word) n = sizeof word - 1;
        memcpy(word, p, n);
        word[n] = '\0';
        p += n;
        if (strncmp(word, "Wait", 4) == 0) continue;
        e200_key_event ev;
        if (!key_of(word, &ev)) {
            fprintf(stderr, "calc_oracle: no key '%s'\n", word);
            return false;
        }
        press(a, ev);
    }
    return true;
}

int main(int argc, char **argv)
{
    static char eqn[1024], cflow[1024], stat[1024];
    if (argc > 1) {
        snprintf(eqn, sizeof eqn, "%s/calc/equations.txt", argv[1]);
        snprintf(cflow, sizeof cflow, "%s/calc/cashflow.txt", argv[1]);
        snprintf(stat, sizeof stat, "%s/calc/stat.txt", argv[1]);
    }
    const e200_display_profile *profile = e200_profile_find("640x200");
    if (!profile) return 2;
    char line[4096];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = '\0';
        static e200_calc_app a;
        e200_calc_app_init(&a, profile);
        if (argc > 1) {
            e200_calc_app_set_solver_file(&a, eqn);
            e200_calc_app_set_list_files(&a, cflow, stat);
        }
        if (!run(&a, line)) {
            printf("bad\n");
        } else if (a.box != E200_CALC_BOX_NONE && a.box_text) {
            printf("box %s\n", a.box_text);
        } else {
            char t[E200_DEC_TEXT_MAX];
            e200_dec_to_string(a.calc.x, t, sizeof t);
            printf("x %s\n", a.calc.entering ? a.calc.entry : t);
        }
        fflush(stdout);
    }
    return 0;
}
