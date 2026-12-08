#ifndef TOKENIZER_H
#define TOKENIZER_H

#include <stddef.h>

/* The tokenizer is the first step after the user presses Enter: it cuts one
 * line of text into tokens. A token is either a WORD (a command name, an
 * argument, a file name) or one of the symbols the parser cares about.
 *
 *   ls -l "my file" | wc -l > out.txt
 *   WORD(ls) WORD(-l) WORD(my file) PIPE WORD(wc) WORD(-l) OUT WORD(out.txt)
 */
typedef enum {
    TOK_WORD,     /* command name, argument or file name */
    TOK_PIPE,     /* |   send output of the left command into the right one */
    TOK_IN,       /* <   read input from a file */
    TOK_OUT,      /* >   write output to a file (replace it) */
    TOK_APPEND,   /* >>  write output to the end of a file */
    TOK_SEMI      /* ;   run the left command, then the right one */
} TokenType;

typedef struct {
    TokenType type;
    char *text;   /* the word, or the symbol itself ("|", ">>", ...) */
    int quoted;   /* 1 if any part of the word was quoted or escaped. Like
                     bash, a quoted command name ('ls' or \ls) skips aliases. */
} Token;

typedef struct {
    Token *items;
    size_t count;
    size_t cap;   /* used inside tokenizer.c only */
} TokenList;

/* Quoting rules (the same as bash):
 *   spaces and tabs   separate words
 *   'single quotes'   keep everything inside exactly as typed
 *   "double quotes"   keep spaces, but $NAME still expands later
 *   \x                keeps the next character as a plain character
 *   ~ or ~/path       at the start of a word means your home folder
 *   #                 at the start of a word starts a comment (rest ignored)
 *
 * WORD text has its quotes removed, but variables are NOT expanded here:
 * that happens in commands.c just before a command runs, so that
 *   X=5 ; echo $X
 * sees the new X. The expansion step must still know which $ signs were
 * quoted, so a word keeps two escape marks:
 *   \$  means a plain dollar sign (do not expand)
 *   \\  means a plain backslash
 * expand_word() in commands.c turns them back into $ and \. A leading ~ is
 * written as ${HOME} so the same step expands it.
 *
 * Returns 0 on success. On an error (unclosed quote, out of memory) it prints
 * a message, leaves *out empty and returns 1. Free the result with free_tokens.
 */
int tokenize(const char *line, TokenList *out);

/* Append a copy of *tok to list (alias expansion uses this to splice tokens).
 * Returns 0, or 1 if out of memory. */
int token_list_add(TokenList *list, const Token *tok);

void free_tokens(TokenList *list);

#endif
