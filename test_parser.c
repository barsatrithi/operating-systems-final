/* Tests for the parser. Run with:  make test
 *
 * Each case gives a typed line and the structure we expect, written as
 *   [word]                 a word of the command
 *   <[f]  >[f]  >>[f]      a redirect and its file
 *   |                      between the commands of one pipeline
 *   ;                      between pipelines
 * or ERROR when parse() should report a syntax error. */
#include "parser.h"
#include "tokenizer.h"

#include <stdio.h>
#include <string.h>

typedef struct { const char *input; const char *expect; } Case;

static const Case cases[] = {
    /* plain commands */
    {"ls -l",                                    "[ls] [-l]"},
    {"",                                         ""},
    {"   ",                                      ""},

    /* pipes */
    {"ls | wc -l",                               "[ls] | [wc] [-l]"},
    {"a | b | c",                                "[a] | [b] | [c]"},
    {"ls|wc",                                    "[ls] | [wc]"},

    /* redirects */
    {"echo hi > out.txt",                        "[echo] [hi] >[out.txt]"},
    {"echo hi >> log",                           "[echo] [hi] >>[log]"},
    {"sort < in.txt",                            "[sort] <[in.txt]"},
    {"< in.txt sort",                            "[sort] <[in.txt]"},         /* order of words kept */
    {"ls > a > b",                               "[ls] >[a] >[b]"},           /* both kept, in order */
    {"> empty.txt",                              ">[empty.txt]"},             /* no command is fine */
    {"echo hi > \"my file\"",                    "[echo] [hi] >[my file]"},

    /* ; and everything together */
    {"ls ;",                                     "[ls]"},
    {"ls;pwd;",                                  "[ls] ; [pwd]"},
    {"cat < in.txt | sort > out.txt ; echo done",
                                                 "[cat] <[in.txt] | [sort] >[out.txt] ; [echo] [done]"},

    /* quoted symbols are plain words */
    {"echo \"a | b\" '>' x",                     "[echo] [a | b] [>] [x]"},

    /* syntax errors (bash refuses all of these too) */
    {"| ls",                                     "ERROR"},
    {"ls |",                                     "ERROR"},
    {"ls >",                                     "ERROR"},
    {"ls > | wc",                                "ERROR"},
    {"; ls",                                     "ERROR"},
    {"ls ; ; pwd",                               "ERROR"},
    {"ls | | wc",                                "ERROR"},
    {"ls | ; pwd",                               "ERROR"},
    {"cat < < in",                               "ERROR"},
    {"echo > ;",                                 "ERROR"},
};

static size_t append(char *out, size_t len, size_t size, const char *a, const char *b) {
    if (len >= size) return len;
    return len + (size_t)snprintf(out + len, size - len, "%s%s", a, b);
}

/* Write the parsed structure the way the expect strings above are written. */
static void render(const CommandList *list, char *out, size_t size) {
    static const char *sym[] = {"", "", "<", ">", ">>", ""};   /* by TokenType */
    size_t len = 0;
    out[0] = '\0';
    for (size_t p = 0; p < list->count; p++) {
        const Pipeline *pl = &list->items[p];
        if (p > 0) len = append(out, len, size, " ; ", "");
        for (size_t c = 0; c < pl->count; c++) {
            const Command *cmd = &pl->cmds[c];
            if (c > 0) len = append(out, len, size, " | ", "");
            if (cmd->argv == NULL || cmd->argv[cmd->argc] != NULL) {
                len = append(out, len, size, "ARGV-NOT-NULL-TERMINATED", "");
                continue;
            }
            const char *sep = "";
            for (size_t w = 0; w < cmd->argc; w++) {
                len = append(out, len, size, sep, "[");
                len = append(out, len, size, cmd->argv[w], "]");
                sep = " ";
            }
            for (size_t r = 0; r < cmd->redir_count; r++) {
                len = append(out, len, size, sep, sym[cmd->redirs[r].type]);
                len = append(out, len, size, "[", cmd->redirs[r].file);
                len = append(out, len, size, "]", "");
                sep = " ";
            }
        }
    }
}

int main(void) {
    size_t n = sizeof cases / sizeof cases[0];
    size_t failed = 0;

    for (size_t i = 0; i < n; i++) {
        char got[1024];
        TokenList t;
        CommandList list = {NULL, 0};
        if (tokenize(cases[i].input, &t) != 0 || parse(&t, &list) != 0)
            strcpy(got, "ERROR");
        else
            render(&list, got, sizeof got);
        free_command_list(&list);
        free_tokens(&t);

        if (strcmp(got, cases[i].expect) == 0) {
            printf("  ok    %s\n", cases[i].input);
        } else {
            printf("  FAIL  %s\n        expected: %s\n        got:      %s\n",
                   cases[i].input, cases[i].expect, got);
            failed++;
        }
    }

    printf("\n%zu/%zu parser tests passed\n", n - failed, n);
    return failed == 0 ? 0 : 1;
}
