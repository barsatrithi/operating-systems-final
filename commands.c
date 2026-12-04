#define _POSIX_C_SOURCE 200809L
#include "commands.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int g_should_exit = 0;
static int g_exit_code = 0;
static int g_last_status = 0;

int shell_should_exit(void) { return g_should_exit; }
int shell_exit_code(void)   { return g_exit_code; }

/* =====================================================================
 * Small helpers
 * ===================================================================== */

static void free_argv(char **v) {
    if (v == NULL) return;
    for (size_t i = 0; v[i] != NULL; i++) free(v[i]);
    free(v);
}

/* Split a string into words on spaces/tabs. Single or double quotes group
 * words and are removed ("echo 'a b'" -> echo, a b). Returns a NULL-terminated
 * array of malloc'd words (free with free_argv), or NULL if out of memory. */
static char **split_words(const char *s, size_t *count) {
    size_t cap = 8, n = 0;
    char **w = malloc(cap * sizeof *w);
    if (w == NULL) return NULL;

    const char *p = s;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;

        char *word = malloc(strlen(p) + 1);
        if (word == NULL) goto fail;
        size_t k = 0;
        char q = 0;
        while (*p && (q || (*p != ' ' && *p != '\t'))) {
            if (q) {
                if (*p == q) q = 0; else word[k++] = *p;
            } else if (*p == '\'' || *p == '"') {
                q = *p;
            } else {
                word[k++] = *p;
            }
            p++;
        }
        word[k] = '\0';

        if (n + 2 > cap) {
            char **bigger = realloc(w, cap * 2 * sizeof *w);
            if (bigger == NULL) { free(word); goto fail; }
            w = bigger;
            cap *= 2;
        }
        w[n++] = word;
    }
    w[n] = NULL;
    if (count) *count = n;
    return w;

fail:
    w[n] = NULL;
    free_argv(w);
    return NULL;
}

/* =====================================================================
 * Alias table  (alias, unalias, and expansion before a command runs)
 * ===================================================================== */

#define MAX_ALIAS_DEPTH 10

typedef struct { char *name; char *value; } Alias;
static Alias *g_aliases = NULL;
static size_t g_alias_count = 0;

static int find_alias(const char *name) {
    if (name == NULL) return -1;
    for (size_t i = 0; i < g_alias_count; i++)
        if (strcmp(g_aliases[i].name, name) == 0) return (int)i;
    return -1;
}

static int valid_alias_name(const char *name) {
    if (*name == '\0') return 0;
    for (const char *c = name; *c; c++)
        if (!isalnum((unsigned char)*c) && *c != '_' && *c != '-' && *c != '.')
            return 0;
    return strcmp(name, "alias") != 0 && strcmp(name, "unalias") != 0;
}

/* Create or replace an alias. Returns 0 on success, 1 if out of memory. */
static int set_alias(const char *name, const char *value) {
    char *v = strdup(value);
    if (v == NULL) return 1;
    int idx = find_alias(name);
    if (idx >= 0) {
        free(g_aliases[idx].value);
        g_aliases[idx].value = v;
        return 0;
    }
    char *n = strdup(name);
    Alias *bigger = realloc(g_aliases, (g_alias_count + 1) * sizeof *g_aliases);
    if (bigger != NULL) g_aliases = bigger;   /* keep the pointer valid even if strdup failed */
    if (n == NULL || bigger == NULL) { free(v); free(n); return 1; }
    g_aliases[g_alias_count].name = n;
    g_aliases[g_alias_count].value = v;
    g_alias_count++;
    return 0;
}

static void remove_alias(size_t idx) {
    free(g_aliases[idx].name);
    free(g_aliases[idx].value);
    for (size_t i = idx + 1; i < g_alias_count; i++) g_aliases[i - 1] = g_aliases[i];
    g_alias_count--;
}

/* =====================================================================
 * Variables: storage and expansion ($NAME, ${NAME}, $?)
 * ===================================================================== */

typedef struct { char *name; char *value; int exported; } Var;
static Var *g_vars = NULL;
static size_t g_var_count = 0;

static int is_name_start(int c) { return isalpha(c) || c == '_'; }
static int is_name_char(int c)  { return isalnum(c) || c == '_'; }

/* A name of exactly len chars: a letter or _ first, then letters, digits, _ */
static int valid_var_name(const char *s, size_t len) {
    if (len == 0 || !is_name_start((unsigned char)s[0])) return 0;
    for (size_t i = 1; i < len; i++)
        if (!is_name_char((unsigned char)s[i])) return 0;
    return 1;
}

static int find_var_n(const char *name, size_t len) {
    for (size_t i = 0; i < g_var_count; i++)
        if (strlen(g_vars[i].name) == len && strncmp(g_vars[i].name, name, len) == 0)
            return (int)i;
    return -1;
}
static int find_var(const char *name) { return find_var_n(name, strlen(name)); }

/* Value of a variable: shell variables first, then the environment, else "". */
static const char *lookup_var_n(const char *name, size_t len) {
    int idx = find_var_n(name, len);
    if (idx >= 0) return g_vars[idx].value;
    char tmp[256];
    if (len < sizeof tmp) {
        memcpy(tmp, name, len);
        tmp[len] = '\0';
        const char *e = getenv(tmp);
        if (e != NULL) return e;
    }
    return "";
}

/* Store NAME=value. A variable that is exported (or already in the environment)
 * also updates the environment, so programs we run see the change.
 * Returns 0, or 1 if out of memory. */
static int set_var(const char *name, const char *value) {
    int idx = find_var(name);
    int exported = (idx >= 0 && g_vars[idx].exported) || getenv(name) != NULL;
    char *v = strdup(value);
    if (v == NULL) return 1;
    if (idx >= 0) {
        free(g_vars[idx].value);
        g_vars[idx].value = v;
        g_vars[idx].exported = exported;
    } else {
        char *n = strdup(name);
        Var *bigger = realloc(g_vars, (g_var_count + 1) * sizeof *g_vars);
        if (bigger != NULL) g_vars = bigger;   /* keep the pointer valid even if strdup failed */
        if (n == NULL || bigger == NULL) { free(v); free(n); return 1; }
        g_vars[g_var_count].name = n;
        g_vars[g_var_count].value = v;
        g_vars[g_var_count].exported = exported;
        g_var_count++;
    }
    return (exported && setenv(name, value, 1) != 0) ? 1 : 0;
}

/* Mark NAME as exported (passed to programs we run).
 * Returns 0, or 1 if out of memory. */
static int export_var(const char *name) {
    int idx = find_var(name);
    if (idx < 0) {
        const char *e = getenv(name);
        if (e == NULL) return 0;              /* not set anywhere: nothing to export yet */
        return set_var(name, e);              /* already in the environment: track it */
    }
    g_vars[idx].exported = 1;
    return setenv(name, g_vars[idx].value, 1) != 0;
}

static void unset_var(const char *name) {
    int idx = find_var(name);
    if (idx >= 0) {
        free(g_vars[idx].name);
        free(g_vars[idx].value);
        for (size_t i = (size_t)idx + 1; i < g_var_count; i++) g_vars[i - 1] = g_vars[i];
        g_var_count--;
    }
    unsetenv(name);
}

static void free_vars(void) {
    for (size_t i = 0; i < g_var_count; i++) {
        free(g_vars[i].name);
        free(g_vars[i].value);
    }
    free(g_vars);
    g_vars = NULL;
    g_var_count = 0;
}

/* A growing string, so a word can get longer when a variable is substituted. */
typedef struct { char *data; size_t len, cap; } Buf;

static int buf_add(Buf *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 32;
        while (cap < b->len + n + 1) cap *= 2;
        char *bigger = realloc(b->data, cap);
        if (bigger == NULL) return 1;
        b->data = bigger;
        b->cap = cap;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

/* Expand $NAME, ${NAME}, $? and \$ inside one word. Returns the new word
 * (malloc'd) or NULL after printing an error. *expanded is set to 1 if any
 * variable was substituted. An unknown variable becomes an empty string. */
static char *expand_word(const char *w, int *expanded) {
    Buf b = {NULL, 0, 0};
    const char *p = w;
    *expanded = 0;
    if (buf_add(&b, "", 0)) goto oom;

    while (*p) {
        if (p[0] == '\\' && p[1] == '$') {            /* \$ is a literal dollar */
            if (buf_add(&b, "$", 1)) goto oom;
            p += 2;
        } else if (p[0] == '$' && p[1] == '?') {      /* $? = last exit status */
            char num[16];
            snprintf(num, sizeof num, "%d", g_last_status);
            if (buf_add(&b, num, strlen(num))) goto oom;
            *expanded = 1;
            p += 2;
        } else if (p[0] == '$' && p[1] == '{') {      /* ${NAME} */
            const char *close = strchr(p + 2, '}');
            size_t len = close ? (size_t)(close - (p + 2)) : 0;
            if (close == NULL || !valid_var_name(p + 2, len)) {
                fprintf(stderr, "barsheyl: %s: bad substitution\n", w);
                free(b.data);
                return NULL;
            }
            const char *val = lookup_var_n(p + 2, len);
            if (buf_add(&b, val, strlen(val))) goto oom;
            *expanded = 1;
            p = close + 1;
        } else if (p[0] == '$' && is_name_start((unsigned char)p[1])) {   /* $NAME */
            const char *q = p + 1;
            while (is_name_char((unsigned char)*q)) q++;
            const char *val = lookup_var_n(p + 1, (size_t)(q - (p + 1)));
            if (buf_add(&b, val, strlen(val))) goto oom;
            *expanded = 1;
            p = q;
        } else {                                       /* ordinary character (a lone $ too) */
            if (buf_add(&b, p, 1)) goto oom;
            p++;
        }
    }
    return b.data;

oom:
    free(b.data);
    fprintf(stderr, "barsheyl: out of memory\n");
    return NULL;
}

/* Expand variables in every word. A word that was nothing but an unset
 * variable ($NOPE) disappears, as in bash. Returns a NEW argv (free with
 * free_argv), or NULL after printing an error. */
static char **expand_argv(char **argv) {
    size_t n = 0;
    while (argv[n] != NULL) n++;
    char **out = malloc((n + 1) * sizeof *out);
    if (out == NULL) {
        fprintf(stderr, "barsheyl: out of memory\n");
        return NULL;
    }
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        int expanded = 0;
        char *w = expand_word(argv[i], &expanded);
        if (w == NULL) { out[k] = NULL; free_argv(out); return NULL; }
        if (expanded && w[0] == '\0') { free(w); continue; }
        out[k++] = w;
    }
    out[k] = NULL;
    return out;
}

void commands_cleanup(void) {
    for (size_t i = 0; i < g_alias_count; i++) {
        free(g_aliases[i].name);
        free(g_aliases[i].value);
    }
    free(g_aliases);
    g_aliases = NULL;
    g_alias_count = 0;
    free_vars();
}

/* If argv[0] is an alias, return a NEW argv with the alias text spliced in
 * (the caller frees it). An alias is expanded at most once per name, so
 * `alias ls='ls -l'` works and `a -> b -> a` cannot loop forever.
 * Returns NULL only if out of memory. */
static char **expand_alias(char **argv) {
    size_t n = 0;
    while (argv[n] != NULL) n++;

    char **cur = malloc((n + 1) * sizeof *cur);
    if (cur == NULL) return NULL;
    for (size_t i = 0; i < n; i++) {
        cur[i] = strdup(argv[i]);
        if (cur[i] == NULL) { cur[i] = NULL; free_argv(cur); return NULL; }
        cur[i + 1] = NULL;
    }
    cur[n] = NULL;

    const char *seen[MAX_ALIAS_DEPTH];
    int depth = 0;
    while (depth < MAX_ALIAS_DEPTH && cur[0] != NULL) {
        int idx = find_alias(cur[0]);
        if (idx < 0) break;
        const char *name = g_aliases[idx].name;
        int repeat = 0;
        for (int d = 0; d < depth; d++)
            if (seen[d] == name) repeat = 1;
        if (repeat) break;
        seen[depth++] = name;

        size_t wc = 0;
        char **words = split_words(g_aliases[idx].value, &wc);
        if (words == NULL) { free_argv(cur); return NULL; }

        size_t rest = 0;
        while (cur[1 + rest] != NULL) rest++;
        char **next = malloc((wc + rest + 1) * sizeof *next);
        if (next == NULL) { free_argv(words); free_argv(cur); return NULL; }
        for (size_t i = 0; i < wc; i++) next[i] = words[i];
        for (size_t i = 0; i < rest; i++) next[wc + i] = cur[1 + i];
        next[wc + rest] = NULL;

        free(cur[0]);   /* old command word */
        free(cur);      /* old array shell; its other words moved to next */
        free(words);    /* array shell; words moved to next */
        cur = next;
    }
    return cur;
}

/* Read one alias argument. Normally that is argv[*i], but an unquoted-space
 * tokenizer splits  ll='ls -l'  into  ll='ls  and  -l'  , so when a value
 * opens a quote that is not closed, glue the following arguments back on.
 * Returns a malloc'd string (advances *i), or NULL on error/out of memory. */
static char *collect_quoted_arg(char **argv, size_t *i, int *unterminated) {
    const char *a = argv[*i];
    const char *eq = strchr(a, '=');
    char quote = (eq && (eq[1] == '\'' || eq[1] == '"')) ? eq[1] : 0;
    size_t eq_off = eq ? (size_t)(eq - a) : 0;

    char *buf = strdup(a);
    if (buf == NULL) return NULL;
    while (quote && strchr(buf + eq_off + 2, quote) == NULL && argv[*i + 1] != NULL) {
        size_t len = strlen(buf);
        const char *more = argv[*i + 1];
        char *bigger = realloc(buf, len + strlen(more) + 2);
        if (bigger == NULL) { free(buf); return NULL; }
        buf = bigger;
        buf[len] = ' ';
        strcpy(buf + len + 1, more);
        (*i)++;
    }
    if (quote && strchr(buf + eq_off + 2, quote) == NULL) *unterminated = 1;
    return buf;
}

/* ---------- alias ---------- */
static int bi_alias(char **argv) {
    if (argv[1] == NULL) {                       /* list every alias */
        for (size_t i = 0; i < g_alias_count; i++)
            printf("alias %s='%s'\n", g_aliases[i].name, g_aliases[i].value);
        return 0;
    }
    int status = 0;
    for (size_t i = 1; argv[i] != NULL; i++) {
        int unterminated = 0;
        char *arg = collect_quoted_arg(argv, &i, &unterminated);
        if (arg == NULL) {
            fprintf(stderr, "barsheyl: alias: out of memory\n");
            return 1;
        }
        if (unterminated) {
            fprintf(stderr, "barsheyl: alias: unterminated quote\n");
            status = 1;
            free(arg);
            continue;
        }

        char *eq = strchr(arg, '=');
        if (eq == NULL) {                        /* alias name -> show one */
            int idx = find_alias(arg);
            if (idx < 0) {
                fprintf(stderr, "barsheyl: alias: %s: not found\n", arg);
                status = 1;
            } else {
                printf("alias %s='%s'\n", g_aliases[idx].name, g_aliases[idx].value);
            }
            free(arg);
            continue;
        }

        *eq = '\0';                              /* split NAME=VALUE */
        const char *name = arg;
        char *value = eq + 1;
        size_t vlen = strlen(value);
        if (vlen >= 2 && (value[0] == '\'' || value[0] == '"') && value[vlen - 1] == value[0]) {
            value[vlen - 1] = '\0';              /* strip matching outer quotes */
            value++;
        }
        if (!valid_alias_name(name)) {
            fprintf(stderr, "barsheyl: alias: `%s': invalid alias name\n", name);
            status = 1;
        } else if (set_alias(name, value) != 0) {
            fprintf(stderr, "barsheyl: alias: out of memory\n");
            status = 1;
        }
        free(arg);
    }
    return status;
}

/* ---------- unalias ---------- */
static int bi_unalias(char **argv) {
    if (argv[1] == NULL) {
        fprintf(stderr, "barsheyl: unalias: usage: unalias [-a] name [name ...]\n");
        return 2;
    }
    if (strcmp(argv[1], "-a") == 0) {            /* remove everything */
        while (g_alias_count > 0) remove_alias(g_alias_count - 1);
        return 0;
    }
    int status = 0;
    for (size_t i = 1; argv[i] != NULL; i++) {
        int idx = find_alias(argv[i]);
        if (idx < 0) {
            fprintf(stderr, "barsheyl: unalias: %s: not found\n", argv[i]);
            status = 1;
        } else {
            remove_alias((size_t)idx);
        }
    }
    return status;
}

/* =====================================================================
 * Variable commands: set, unset, export, and plain NAME=value
 * ===================================================================== */

/* Is this word NAME=something? On success *name_len = length of NAME. */
static int parse_assignment(const char *word, size_t *name_len) {
    const char *eq = strchr(word, '=');
    if (eq == NULL || !valid_var_name(word, (size_t)(eq - word))) return 0;
    *name_len = (size_t)(eq - word);
    return 1;
}

/* "text" or 'text' -> text (only when the same quote opens and closes). */
static char *strip_outer_quotes(char *value) {
    size_t len = strlen(value);
    if (len >= 2 && (value[0] == '\'' || value[0] == '"') && value[len - 1] == value[0]) {
        value[len - 1] = '\0';
        return value + 1;
    }
    return value;
}

/* Apply NAME=value words starting at argv[start]. With dry=1 nothing is stored
 * and nothing is printed: it only reports (return 1) whether some word is not
 * a valid assignment. `who` names the command in error messages. */
static int apply_assignments(char **argv, size_t start, int dry, const char *who) {
    int status = 0;
    for (size_t i = start; argv[i] != NULL; i++) {
        int unterminated = 0;
        char *arg = collect_quoted_arg(argv, &i, &unterminated);
        if (arg == NULL) {
            if (!dry) fprintf(stderr, "barsheyl: %s: out of memory\n", who);
            return 1;
        }
        size_t nlen = 0;
        if (unterminated || !parse_assignment(arg, &nlen)) {
            if (!dry)
                fprintf(stderr, unterminated ? "barsheyl: %s: unterminated quote\n"
                                             : "barsheyl: %s: `%s': expected NAME=value\n",
                        who, arg);
            free(arg);
            if (dry) return 1;
            status = 1;
            continue;
        }
        if (!dry) {
            arg[nlen] = '\0';                          /* split NAME / value */
            if (set_var(arg, strip_outer_quotes(arg + nlen + 1)) != 0) {
                fprintf(stderr, "barsheyl: %s: out of memory\n", who);
                status = 1;
            }
        }
        free(arg);
    }
    return status;
}

/* ---------- set ---------- */
static int bi_set(char **argv) {
    if (argv[1] == NULL) {                             /* list every variable */
        for (size_t i = 0; i < g_var_count; i++)
            printf("%s=%s\n", g_vars[i].name, g_vars[i].value);
        return 0;
    }
    return apply_assignments(argv, 1, 0, "set");
}

/* ---------- unset ---------- */
static int bi_unset(char **argv) {
    int status = 0;
    for (size_t i = 1; argv[i] != NULL; i++) {
        if (!valid_var_name(argv[i], strlen(argv[i]))) {
            fprintf(stderr, "barsheyl: unset: `%s': not a valid name\n", argv[i]);
            status = 1;
        } else {
            unset_var(argv[i]);
        }
    }
    return status;
}

/* ---------- export ---------- */
static int bi_export(char **argv) {
    if (argv[1] == NULL) {                             /* list exported variables */
        for (size_t i = 0; i < g_var_count; i++)
            if (g_vars[i].exported)
                printf("export %s='%s'\n", g_vars[i].name, g_vars[i].value);
        return 0;
    }
    int status = 0;
    for (size_t i = 1; argv[i] != NULL; i++) {
        int unterminated = 0;
        char *arg = collect_quoted_arg(argv, &i, &unterminated);
        if (arg == NULL) {
            fprintf(stderr, "barsheyl: export: out of memory\n");
            return 1;
        }
        if (unterminated) {
            fprintf(stderr, "barsheyl: export: unterminated quote\n");
            status = 1;
            free(arg);
            continue;
        }
        char *eq = strchr(arg, '=');
        size_t nlen = eq ? (size_t)(eq - arg) : strlen(arg);
        if (!valid_var_name(arg, nlen)) {
            fprintf(stderr, "barsheyl: export: `%s': not a valid identifier\n", arg);
            status = 1;
        } else {
            arg[nlen] = '\0';                          /* split NAME / value */
            int bad = 0;
            if (eq != NULL) bad = set_var(arg, strip_outer_quotes(eq + 1));
            if (!bad) bad = export_var(arg);
            if (bad) {
                fprintf(stderr, "barsheyl: export: out of memory\n");
                status = 1;
            }
        }
        free(arg);
    }
    return status;
}

/* ---------- Command 1: exit ---------- */
static int bi_exit(char **argv) {
    int code = g_last_status;                
    if (argv[1] != NULL) {
        if (argv[2] != NULL) {
            fprintf(stderr, "barsheyl: exit: too many arguments\n");
            return 1;                         /* shell stays alive */
        }
        char *end = NULL;
        errno = 0;
        long v = strtol(argv[1], &end, 10);
        if (errno != 0 || *end != '\0' || end == argv[1]) {
            fprintf(stderr, "barsheyl: exit: %s: numeric argument required\n", argv[1]);
            return 2;                         
        }
        code = (int)(v & 0xFF);              
    }
    g_exit_code = code;
    g_should_exit = 1;
    return code;
}

/* ---------- Command 2: cd ---------- */
static int bi_cd(char **argv) {
    if (argv[1] != NULL && argv[2] != NULL) {
        fprintf(stderr, "barsheyl: cd: too many arguments\n");
        return 1;
    }
    const char *target = argv[1];
    int print_dir = 0;
    if (target == NULL) {                     /* "cd" alone goes home */
        target = getenv("HOME");
        if (target == NULL || *target == '\0') {
            fprintf(stderr, "barsheyl: cd: HOME not set\n");
            return 1;
        }
    } else if (strcmp(target, "-") == 0) {    /* "cd -" goes to previous dir */
        target = getenv("OLDPWD");
        if (target == NULL || *target == '\0') {
            fprintf(stderr, "barsheyl: cd: OLDPWD not set\n");
            return 1;
        }
        print_dir = 1;
    }

    char before[PATH_MAX];
    int have_before = (getcwd(before, sizeof before) != NULL);

    if (chdir(target) != 0) {
        fprintf(stderr, "barsheyl: cd: %s: %s\n", target, strerror(errno));
        return 1;
    }
    if (have_before) setenv("OLDPWD", before, 1);
    char after[PATH_MAX];
    if (getcwd(after, sizeof after) != NULL) {
        setenv("PWD", after, 1);
        if (print_dir) puts(after);
    }
    return 0;
}

/* =====================================================================
 * help  (prints the command menu from the same table the front page uses)
 * ===================================================================== */
static int bi_help(char **argv) {
    (void)argv;
    size_t n;
    const Builtin *b = builtin_list(&n);

    size_t width = 0;
    for (size_t i = 0; i < n; i++) {
        size_t len = strlen(b[i].usage);
        if (len > width) width = len;
    }

    printf("\nBarSheyl commands\n");
    printf("-----------------\n");
    for (size_t i = 0; i < n; i++)
        printf("  %-*s  %s\n", (int)width, b[i].usage, b[i].desc);
    printf("\nUse $NAME, ${NAME} or $? in any command, for example: echo $HOME\n");
    printf("Anything else you type (ls, echo, cat, ...) runs as a normal program.\n\n");
    return 0;
}

/* ---------- Built-in table (the glossary reads from this) ---------- */
static const Builtin g_builtins[] = {
    {"help",    bi_help,    "help",                  "show this menu of BarSheyl commands"},
    {"cd",      bi_cd,      "cd [dir]",              "change directory (cd = home, cd - = previous)"},
    {"set",     bi_set,     "set [NAME=value]",      "store a variable (alone = list); NAME=value works too"},
    {"unset",   bi_unset,   "unset NAME",            "remove a variable"},
    {"export",  bi_export,  "export NAME[=value]",   "share a variable with the programs you run"},
    {"alias",   bi_alias,   "alias [name='cmd']",    "make a short name for a longer command (alone = list)"},
    {"unalias", bi_unalias, "unalias [-a] name",     "remove an alias (-a removes all)"},
    {"exit",    bi_exit,    "exit [n]",              "leave BarSheyl with status n"},
};

const Builtin *builtin_list(size_t *count) {
    if (count) *count = sizeof g_builtins / sizeof g_builtins[0];
    return g_builtins;
}

/* ---------- Command 3: run any external program ---------- */
static int decode_status(int status) {
    if (WIFEXITED(status))   return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 1;
}

static int run_external(char **argv) {
    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "barsheyl: fork: %s\n", strerror(errno));
        return 1;
    }
    if (pid == 0) {                           //child funtion
        execvp(argv[0], argv);
        fprintf(stderr, "barsheyl: %s: %s\n", argv[0],
                errno == ENOENT ? "command not found" : strerror(errno));
        _exit(errno == ENOENT ? 127 : 126);   
    }
    int status;                               //parent function
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            fprintf(stderr, "barsheyl: waitpid: %s\n", strerror(errno));
            return 1;
        }
    }
    return decode_status(status);
}

//loop
int run_command(char **argv) {
    if (argv == NULL || argv[0] == NULL) return g_last_status;  /* empty line */

    char **aliased = NULL;       /* argv after alias expansion (owned) */
    char **expanded = NULL;      /* argv after variable expansion (owned) */
    size_t name_len = 0;
    int status = g_last_status;

    /* Step 1: alias. The first word is swapped for the alias text. */
    if (find_alias(argv[0]) >= 0) {
        aliased = expand_alias(argv);
        if (aliased == NULL) {
            fprintf(stderr, "barsheyl: alias: out of memory\n");
            g_last_status = status = 1;
            goto done;
        }
        argv = aliased;
        if (argv[0] == NULL) goto done;       /* alias expanded to nothing */
    }

    /* Step 2: variables. $NAME, ${NAME} and $? become their values.
     * The alias command is skipped so alias text stays literal until used. */
    if (strcmp(argv[0], "alias") != 0) {
        expanded = expand_argv(argv);
        if (expanded == NULL) {
            g_last_status = status = 1;
            goto done;
        }
        argv = expanded;
        if (argv[0] == NULL) goto done;       /* every word was an unset variable */
    }

    /* Step 3: a line like  NAME=value  stores a variable. */
    if (parse_assignment(argv[0], &name_len)) {
        if (apply_assignments(argv, 0, 1, "assignment") != 0) {
            fprintf(stderr, "barsheyl: put variable assignments on their own line "
                            "(or use: set NAME=value)\n");
            status = 1;
        } else {
            status = apply_assignments(argv, 0, 0, "assignment");
        }
        g_last_status = status;
        goto done;
    }

    /* Step 4: built-in (runs in the parent) or external program (forked). */
    {
        int handled = 0;
        size_t n;
        const Builtin *b = builtin_list(&n);
        for (size_t i = 0; i < n; i++) {
            if (strcmp(argv[0], b[i].name) == 0) {
                g_last_status = b[i].fn(argv);
                handled = 1;
                break;
            }
        }
        if (!handled) g_last_status = run_external(argv);
        status = g_last_status;
    }

done:
    free_argv(expanded);
    free_argv(aliased);
    return status;
}
