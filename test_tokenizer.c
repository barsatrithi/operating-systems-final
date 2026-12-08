/* Tests for the tokenizer. Run with:  make test
 *
 * Each case gives a typed line and the tokens we expect, written as
 *   [word]  for a WORD token (exactly what is between the brackets)
 *   | < > >> ;  for symbols
 * or ERROR when tokenize() should refuse the line.
 *
 * Remember the escape marks from tokenizer.h: a quoted $ shows up as \$
 * and a plain backslash as \\ (and C needs every \ doubled again below). */
#include "tokenizer.h"

#include <stdio.h>
#include <string.h>

typedef struct { const char *input; const char *expect; } Case;

static const Case cases[] = {
    /* spaces and words */
    {"ls -l",                          "[ls] [-l]"},
    {"   echo    hi   ",               "[echo] [hi]"},
    {"echo\thi",                       "[echo] [hi]"},
    {"",                               ""},

    /* quotes */
    {"echo 'a   b'",                   "[echo] [a   b]"},
    {"echo \"a   b\"",                 "[echo] [a   b]"},
    {"echo a'b'\"c\"d",                "[echo] [abcd]"},
    {"echo \"\" x ''",                 "[echo] [] [x] []"},
    {"alias ll='ls -l'",               "[alias] [ll=ls -l]"},

    /* backslash */
    {"echo a\\ b",                     "[echo] [a b]"},
    {"echo a\\\\b",                    "[echo] [a\\\\b]"},       /* typed a\\b  */
    {"echo \"a\\b\"",                  "[echo] [a\\\\b]"},       /* typed "a\b" */
    {"echo \"a\\\"b\"",                "[echo] [a\"b]"},         /* typed "a\"b" */
    {"echo foo\\",                     "[echo] [foo]"},          /* trailing \ dropped */

    /* symbols, with and without spaces */
    {"ls|wc",                          "[ls] | [wc]"},
    {"ls -l | wc -l > out.txt",        "[ls] [-l] | [wc] [-l] > [out.txt]"},
    {"cat<in>>out;echo done",          "[cat] < [in] >> [out] ; [echo] [done]"},
    {"echo '|' \"<\" \\>",             "[echo] [|] [<] [>]"},    /* quoted = plain text */
    {"X=5;echo $X",                    "[X=5] ; [echo] [$X]"},

    /* $ is left for commands.c; quoted $ gets the \$ mark */
    {"echo $HOME",                     "[echo] [$HOME]"},
    {"echo \"$HOME\"",                 "[echo] [$HOME]"},
    {"echo '$HOME'",                   "[echo] [\\$HOME]"},
    {"echo \\$HOME",                   "[echo] [\\$HOME]"},
    {"echo \"a\\$b\"",                 "[echo] [a\\$b]"},

    /* ~ means home only at the start of an unquoted word */
    {"cd ~",                           "[cd] [${HOME}]"},
    {"echo ~/x a~ '~' \"~\" ~root",    "[echo] [${HOME}/x] [a~] [~] [~] [~root]"},

    /* comments */
    {"echo a#b # gone",                "[echo] [a#b]"},
    {"# the whole line",               ""},
    {"echo \\# x",                     "[echo] [#] [x]"},

    /* errors */
    {"echo 'oops",                     "ERROR"},
    {"echo \"oops",                    "ERROR"},
    {"echo \"ends with \\",            "ERROR"},
};

/* Write the tokens the way the expect strings above are written. */
static void render(const TokenList *t, char *out, size_t size) {
    size_t len = 0;
    out[0] = '\0';
    for (size_t i = 0; i < t->count && len < size; i++) {
        const char *sep = (i == 0) ? "" : " ";
        if (t->items[i].type == TOK_WORD)
            len += (size_t)snprintf(out + len, size - len, "%s[%s]", sep, t->items[i].text);
        else
            len += (size_t)snprintf(out + len, size - len, "%s%s", sep, t->items[i].text);
    }
}

int main(void) {
    size_t n = sizeof cases / sizeof cases[0];
    size_t failed = 0;

    for (size_t i = 0; i < n; i++) {
        char got[1024];
        TokenList t;
        if (tokenize(cases[i].input, &t) != 0)
            strcpy(got, "ERROR");
        else
            render(&t, got, sizeof got);
        free_tokens(&t);

        if (strcmp(got, cases[i].expect) == 0) {
            printf("  ok    %s\n", cases[i].input);
        } else {
            printf("  FAIL  %s\n        expected: %s\n        got:      %s\n",
                   cases[i].input, cases[i].expect, got);
            failed++;
        }
    }

    printf("\n%zu/%zu tokenizer tests passed\n", n - failed, n);
    return failed == 0 ? 0 : 1;
}
