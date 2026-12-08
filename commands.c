#define _POSIX_C_SOURCE 200809L
#include "commands.h"
#include "tokenizer.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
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

//small helper even tho its mad code like wth

static void free_argv(char **v) {
    if (v == NULL) return;
    for (size_t i = 0; v[i] != NULL; i++) free(v[i]);
    free(v);
}

//print texts in single quotes
static void print_single_quoted(const char *s) {
    putchar('\'');
    for (; *s; s++) {
        if (*s == '\'') fputs("'\\''", stdout);
        else putchar(*s);
    }
    putchar('\'');
}

//alias table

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
    if (bigger != NULL) g_aliases = bigger;   //pointer will stay valid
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

//storing name value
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
        if (bigger != NULL) g_vars = bigger;  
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
        if (e == NULL) return 0;            
        return set_var(name, e);             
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


static char *expand_word(const char *w, int *expanded) {
    Buf b = {NULL, 0, 0};
    const char *p = w;
    *expanded = 0;
    if (buf_add(&b, "", 0)) goto oom;

    while (*p) {
        if (p[0] == '\\' && p[1] == '$') {            
            if (buf_add(&b, "$", 1)) goto oom;
            p += 2;
        } else if (p[0] == '\\' && p[1] == '\\') {   
            if (buf_add(&b, "\\", 1)) goto oom;
            p += 2;
        } else if (p[0] == '$' && p[1] == '?') {      
            char num[16];
            snprintf(num, sizeof num, "%d", g_last_status);
            if (buf_add(&b, num, strlen(num))) goto oom;
            *expanded = 1;
            p += 2;
        } else if (p[0] == '$' && p[1] == '{') {      
            const char *close = strchr(p + 2, '}');
            size_t len = close ? (size_t)(close - (p + 2)) : 0;
            if (close == NULL || !valid_var_name(p + 2, len)) {
                fprintf(stderr, "barsheyl: %s: bad substitution >:(\n", w); //bad sub
                free(b.data);
                return NULL;
            }
            const char *val = lookup_var_n(p + 2, len);
            if (buf_add(&b, val, strlen(val))) goto oom;
            *expanded = 1;
            p = close + 1;
        } else if (p[0] == '$' && is_name_start((unsigned char)p[1])) {   
            const char *q = p + 1;
            while (is_name_char((unsigned char)*q)) q++;
            const char *val = lookup_var_n(p + 1, (size_t)(q - (p + 1)));
            if (buf_add(&b, val, strlen(val))) goto oom;
            *expanded = 1;
            p = q;
        } else {                                      
            if (buf_add(&b, p, 1)) goto oom;
            p++;
        }
    }
    return b.data;

oom:
    free(b.data);
    fprintf(stderr, "barsheyl: out of memory o-o\n");
    return NULL;
}

//expanding variables in every word
static char **expand_argv(char **argv) {
    size_t n = 0;
    while (argv[n] != NULL) n++;
    char **out = malloc((n + 1) * sizeof *out);
    if (out == NULL) {
        fprintf(stderr, "barsheyl: out of memory o-o\n");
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


/* Copy the tokens of `in` to `out`, replacing each alias that sits where a
 * command name goes (the start of the line, or right after | or ;). The
 * alias text goes through the tokenizer, so it can hold quotes and even
 * | ; < >, and an alias inside an alias is expanded too. `seen` lists the
 * aliases already being expanded, so `alias ls='ls -l'` works and
 * `a -> b -> a` cannot loop forever. Returns 0, or 1 after printing an error. */
static int expand_aliases_in(const TokenList *in, TokenList *out,
                             const char **seen, int depth) {
    for (size_t i = 0; i < in->count; i++) {
        const Token *tok = &in->items[i];
        TokenType before = out->count ? out->items[out->count - 1].type : TOK_SEMI;
        int command_position = (before == TOK_PIPE || before == TOK_SEMI);

        int idx = -1;
        if (command_position && tok->type == TOK_WORD && !tok->quoted && depth < MAX_ALIAS_DEPTH)
            idx = find_alias(tok->text);
        for (int d = 0; idx >= 0 && d < depth; d++)
            if (seen[d] == g_aliases[idx].name) idx = -1;   /* already expanding it */

        if (idx < 0) {                                       /* not an alias: copy it */
            if (token_list_add(out, tok) != 0) {
                fprintf(stderr, "barsheyl: alias: out of memory o-o\n");
                return 1;
            }
            continue;
        }

        TokenList sub;                                       /* the alias's own tokens */
        if (tokenize(g_aliases[idx].value, &sub) != 0) return 1;
        seen[depth] = g_aliases[idx].name;
        int bad = expand_aliases_in(&sub, out, seen, depth + 1);
        free_tokens(&sub);
        if (bad) return 1;
    }
    return 0;
}

int expand_aliases(const TokenList *in, TokenList *out) {
    out->items = NULL;
    out->count = 0;
    out->cap = 0;
    const char *seen[MAX_ALIAS_DEPTH];
    if (expand_aliases_in(in, out, seen, 0) != 0) {
        free_tokens(out);
        return 1;
    }
    return 0;
}

//ALIAS
static int bi_alias(char **argv) {
    if (argv[1] == NULL) {                   
        for (size_t i = 0; i < g_alias_count; i++) {
            printf("alias %s=", g_aliases[i].name);
            print_single_quoted(g_aliases[i].value);
            putchar('\n');
        }
        return 0;
    }
    int status = 0;
    for (size_t i = 1; argv[i] != NULL; i++) {
        char *arg = strdup(argv[i]);             
        if (arg == NULL) {
            fprintf(stderr, "barsheyl: alias: out of memory (－_－) zzZ\n");
            return 1;
        }

        char *eq = strchr(arg, '=');
        if (eq == NULL) {                       
            int idx = find_alias(arg);
            if (idx < 0) {
                fprintf(stderr, "barsheyl: alias: %s: not found (－_－) zzZ\n", arg);
                status = 1;
            } else {
                printf("alias %s=", g_aliases[idx].name);
                print_single_quoted(g_aliases[idx].value);
                putchar('\n');
            }
            free(arg);
            continue;
        }

        *eq = '\0';                              /* split NAME=VALUE */
        const char *name = arg;
        const char *value = eq + 1;
        if (!valid_alias_name(name)) {
            fprintf(stderr, "barsheyl: alias: `%s': invalid alias name ٩(◕‿◕)۶\n", name);
            status = 1;
        } else if (set_alias(name, value) != 0) {
            fprintf(stderr, "barsheyl: alias: out of memory (－_－) zzZ\n");
            status = 1;
        }
        free(arg);
    }
    return status;
}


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
            fprintf(stderr, "barsheyl: unalias: %s: not found (－_－) zzZ\n", argv[i]);
            status = 1;
        } else {
            remove_alias((size_t)idx);
        }
    }
    return status;
}



static int parse_assignment(const char *word, size_t *name_len) {
    const char *eq = strchr(word, '=');
    if (eq == NULL || !valid_var_name(word, (size_t)(eq - word))) return 0;
    *name_len = (size_t)(eq - word);
    return 1;
}


static int apply_assignments(char **argv, size_t start, int dry, const char *who) {
    int status = 0;
    for (size_t i = start; argv[i] != NULL; i++) {
        size_t nlen = 0;
        if (!parse_assignment(argv[i], &nlen)) {
            if (dry) return 1;
            fprintf(stderr, "barsheyl: %s: `%s': expected NAME=value\n", who, argv[i]);
            status = 1;
            continue;
        }
        if (dry) continue;
        char *name = strndup(argv[i], nlen);           
        if (name == NULL || set_var(name, argv[i] + nlen + 1) != 0) {
            fprintf(stderr, "barsheyl: %s: out of memory (ᗒᗣᗕ)՞\n", who);
            status = 1;
        }
        free(name);
    }
    return status;
}

//set
static int bi_set(char **argv) {
    if (argv[1] == NULL) {                             //lisiting every variable
        for (size_t i = 0; i < g_var_count; i++)
            printf("%s=%s\n", g_vars[i].name, g_vars[i].value);
        return 0;
    }
    return apply_assignments(argv, 1, 0, "set");
}

//unset
static int bi_unset(char **argv) {
    int status = 0;
    for (size_t i = 1; argv[i] != NULL; i++) {
        if (!valid_var_name(argv[i], strlen(argv[i]))) {
            fprintf(stderr, "barsheyl: unset: `%s': not a valid name (ᗒᗣᗕ)՞\n", argv[i]);
            status = 1;
        } else {
            unset_var(argv[i]);
        }
    }
    return status;
}

//exporting
static int bi_export(char **argv) {
    if (argv[1] == NULL) {                             
        for (size_t i = 0; i < g_var_count; i++) {
            if (g_vars[i].exported) {
                printf("export %s=", g_vars[i].name);
                print_single_quoted(g_vars[i].value);
                putchar('\n');
            }
        }
        return 0;
    }
    int status = 0;
    for (size_t i = 1; argv[i] != NULL; i++) {
        const char *eq = strchr(argv[i], '=');
        size_t nlen = eq ? (size_t)(eq - argv[i]) : strlen(argv[i]);
        if (!valid_var_name(argv[i], nlen)) {
            fprintf(stderr, "barsheyl: export: `%s': not a valid identifier ⊙▂⊙\n", argv[i]);
            status = 1;
            continue;
        }
        char *name = strndup(argv[i], nlen);           /* NAME part of NAME[=value] */
        int bad = (name == NULL);
        if (!bad && eq != NULL) bad = set_var(name, eq + 1);
        if (!bad) bad = export_var(name);
        if (bad) {
            fprintf(stderr, "barsheyl: export: out of memory (ᗒᗣᗕ)՞ \n");
            status = 1;
        }
        free(name);
    }
    return status;
}

//exit
static int bi_exit(char **argv) {
    int code = g_last_status;                
    if (argv[1] != NULL) {
        if (argv[2] != NULL) {
            fprintf(stderr, "barsheyl: exit: too many arguments (┳Д┳)\n");
            return 1;                        //so the shell doesnt die on me fr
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

//change directory 
static int bi_cd(char **argv) {
    if (argv[1] != NULL && argv[2] != NULL) {
        fprintf(stderr, "barsheyl: cd: too many arguments...chill out (┳Д┳)\n");
        return 1;
    }
    const char *target = argv[1];
    int print_dir = 0;
    if (target == NULL) {                     //cd alone goes HOME
        target = getenv("HOME");
        if (target == NULL || *target == '\0') {
            fprintf(stderr, "barsheyl: cd: HOME not set!!\n");
            return 1;
        }
    } else if (strcmp(target, "-") == 0) {    // cd + whatever directory u wanna go in
        target = getenv("OLDPWD");
        if (target == NULL || *target == '\0') {
            fprintf(stderr, "barsheyl: cd: OLDPWD not set!!\n");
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

 //prints the command menu for BARSHEYL YIPEE!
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
    if (count != NULL) {
        *count = sizeof (g_builtins)/ sizeof(g_builtins[0]);
    }
    return g_builtins;
}

//running commands

void set_last_status(int status) { g_last_status = status; }

static int decode_status(int status) {
    if (WIFEXITED(status))   return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 1;
}

/* Wait for one child process and return its exit status. */
static int wait_for(pid_t pid) {
    int status;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            fprintf(stderr, "barsheyl: waitpid: %s\n", strerror(errno));
            return 1;
        }
    }
    return decode_status(status);
}

static const Builtin *find_builtin(const char *name) {
    size_t n;
    const Builtin *b = builtin_list(&n);
    for (size_t i = 0; i < n; i++)
        if (strcmp(name, b[i].name) == 0) return &b[i];
    return NULL;
}

//storing variables: a line like  NAME=value
static int run_assignments(char **argv) {
    if (apply_assignments(argv, 0, 1, "assignment") != 0) {
        fprintf(stderr, "barsheyl: put variable assignments on their own line "
                        "(or use: set NAME=value)\n");
        return 1;
    }
    return apply_assignments(argv, 0, 0, "assignment");
}

/* Is this something the shell runs itself (no fork needed)? */
static int runs_in_shell(char **argv) {
    size_t name_len;
    return argv[0] == NULL                       /* "> file" alone */
        || find_builtin(argv[0]) != NULL
        || parse_assignment(argv[0], &name_len);
}

/* Run a built-in, a NAME=value line, or nothing, and return its status. */
static int run_shell_command(char **argv) {
    if (argv[0] == NULL) return 0;
    const Builtin *b = find_builtin(argv[0]);
    return b != NULL ? b->fn(argv) : run_assignments(argv);
}


static int apply_redirects(const Command *c) {
    for (size_t i = 0; i < c->redir_count; i++) {
        const Redirect *r = &c->redirs[i];
        int expanded = 0;
        char *file = expand_word(r->file, &expanded);     
        if (file == NULL) return 1;
        if (expanded && file[0] == '\0') {                
            fprintf(stderr, "barsheyl: %s: ambiguous redirect\n", r->file);
            free(file);
            return 1;
        }

        int fd, target;
        if (r->type == TOK_IN) {                         
            fd = open(file, O_RDONLY);
            target = STDIN_FILENO;
        } else {                                         
            int how = (r->type == TOK_APPEND) ? O_APPEND : O_TRUNC;
            fd = open(file, O_WRONLY | O_CREAT | how, 0666);   
            target = STDOUT_FILENO;
        }
        if (fd < 0) {
            fprintf(stderr, "barsheyl: %s: %s\n", file, strerror(errno));
            free(file);
            return 1;
        }
        free(file);
        if (dup2(fd, target) < 0) {                      
            fprintf(stderr, "barsheyl: dup2: %s\n", strerror(errno));
            close(fd);
            return 1;
        }
        close(fd);
    }
    return 0;
}

//built ins runs in parent
static int run_in_parent(char **argv, const Command *c) {
    if (c->redir_count == 0) return run_shell_command(argv);

    fflush(stdout);
    int saved_in = dup(STDIN_FILENO);
    int saved_out = dup(STDOUT_FILENO);
    int status;
    if (saved_in < 0 || saved_out < 0) {
        fprintf(stderr, "barsheyl: dup: %s\n", strerror(errno));
        status = 1;
    } else if (apply_redirects(c) != 0) {
        status = 1;
    } else {
        status = run_shell_command(argv);
    }
    fflush(stdout);                                       /* before stdout goes back */
    if (saved_in >= 0)  { dup2(saved_in, STDIN_FILENO);   close(saved_in);  }
    if (saved_out >= 0) { dup2(saved_out, STDOUT_FILENO); close(saved_out); }
    return status;
}


static _Noreturn void run_in_child(char **argv, const Command *c) {
    if (apply_redirects(c) != 0) _exit(1);
    if (runs_in_shell(argv)) {
        int status = run_shell_command(argv);
        fflush(stdout);                   
        _exit(status);
    }
    execvp(argv[0], argv);               
    int err = errno;
    fprintf(stderr, "barsheyl: %s: %s\n", argv[0],
            err == ENOENT ? "command not found ;-;" : strerror(err));
    _exit(err == ENOENT ? 127 : 126);
}


static int run_single(const Command *c) {
    char **argv = expand_argv(c->argv);           
    if (argv == NULL) return 1;

    int status;
    if (runs_in_shell(argv)) {
        status = run_in_parent(argv, c);
    } else {
        fflush(NULL);                              
        pid_t pid = fork();
        if (pid < 0) {
            fprintf(stderr, "barsheyl: fork: %s\n", strerror(errno));
            status = 1;
        } else if (pid == 0) {
            run_in_child(argv, c);                 //child function
        } else {
            status = wait_for(pid);                //parent function
        }
    }
    free_argv(argv);
    return status;
}

static int run_pipe_chain(const Pipeline *p) {
    pid_t *pids = calloc(p->count, sizeof *pids);
    if (pids == NULL) {
        fprintf(stderr, "barsheyl: out of memory o-o\n");
        return 1;
    }
    size_t started = 0;
    int prev_read = -1;            
    int failed = 0;

    fflush(NULL);
    for (size_t i = 0; i < p->count; i++) {
        int fds[2] = {-1, -1};           
        if (i + 1 < p->count && pipe(fds) < 0) {
            fprintf(stderr, "barsheyl: pipe: %s\n", strerror(errno));
            failed = 1;
            break;
        }
        pid_t pid = fork();
        if (pid < 0) {
            fprintf(stderr, "barsheyl: fork: %s\n", strerror(errno));
            if (fds[0] >= 0) { close(fds[0]); close(fds[1]); }
            failed = 1;
            break;
        }
        if (pid == 0) {               
            if (prev_read >= 0) { dup2(prev_read, STDIN_FILENO); close(prev_read); }
            if (fds[1] >= 0)    { dup2(fds[1], STDOUT_FILENO); close(fds[1]); close(fds[0]); }
            char **argv = expand_argv(p->cmds[i].argv);
            if (argv == NULL) _exit(1);
            run_in_child(argv, &p->cmds[i]);
        }
        
        pids[started++] = pid;
        if (prev_read >= 0) close(prev_read);
        if (fds[1] >= 0) close(fds[1]);
        prev_read = fds[0];
    }
    if (prev_read >= 0) close(prev_read);

    int status = 1;
    for (size_t i = 0; i < started; i++) {
        int s = wait_for(pids[i]);
        if (i == p->count - 1) status = s;
    }
    free(pids);
    return failed ? 1 : status;
}

//loop: main() calls this once for every pipeline on the line
int run_pipeline(const Pipeline *p) {
    if (p == NULL || p->count == 0) return g_last_status;
    g_last_status = (p->count == 1) ? run_single(&p->cmds[0]) : run_pipe_chain(p);
    return g_last_status;
}
