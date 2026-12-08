#ifndef PARSER_H
#define PARSER_H

#include <stddef.h>
#include "tokenizer.h"

/* The parser is the step after the tokenizer: it groups the flat list of
 * tokens into the commands the shell has to run.
 *
 *   cat < in.txt | sort > out.txt ; echo done
 *
 *   CommandList (split at ;)
 *   |-- Pipeline 1 (split at |)
 *   |   |-- Command: argv = cat           redirects: < in.txt
 *   |   `-- Command: argv = sort          redirects: > out.txt
 *   `-- Pipeline 2
 *       `-- Command: argv = echo done
 *
 * All strings are copies, so the TokenList can be freed right after parse().
 * Words keep the escape marks from tokenizer.h ($NAME is expanded later,
 * when the command runs).
 */

typedef struct {
    TokenType type;   /* TOK_IN (<), TOK_OUT (>) or TOK_APPEND (>>) */
    char *file;       /* the file name that came after the symbol */
} Redirect;

typedef struct {
    char **argv;          /* command name and arguments, ending in NULL */
    size_t argc;          /* may be 0: "> file" alone just creates the file */
    Redirect *redirs;     /* in the order typed: "> a > b" creates a, writes b */
    size_t redir_count;
} Command;

typedef struct {
    Command *cmds;        /* cmds[0] | cmds[1] | ... */
    size_t count;
} Pipeline;

typedef struct {
    Pipeline *items;      /* items[0] ; items[1] ; ... */
    size_t count;
} CommandList;

/* Returns 0 on success. On a syntax error (like "ls |" or "> " with no file)
 * it prints a bash-style message, leaves *out empty and returns 1.
 * Free the result with free_command_list. */
int parse(const TokenList *tokens, CommandList *out);

void free_command_list(CommandList *list);

#endif
