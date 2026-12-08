#define _POSIX_C_SOURCE 200809L
#include "parser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =====================================================================
 * Freeing
 * ===================================================================== */

static void free_command(Command *c) {
    for (size_t i = 0; i < c->argc; i++) free(c->argv[i]);
    free(c->argv);
    for (size_t i = 0; i < c->redir_count; i++) free(c->redirs[i].file);
    free(c->redirs);
    c->argv = NULL;
    c->argc = 0;
    c->redirs = NULL;
    c->redir_count = 0;
}

static void free_pipeline(Pipeline *p) {
    for (size_t i = 0; i < p->count; i++) free_command(&p->cmds[i]);
    free(p->cmds);
    p->cmds = NULL;
    p->count = 0;
}

void free_command_list(CommandList *list) {
    if (list == NULL) return;
    for (size_t i = 0; i < list->count; i++) free_pipeline(&list->items[i]);
    free(list->items);
    list->items = NULL;
    list->count = 0;
}

/* =====================================================================
 * Building the lists (each add returns 0, or 1 if out of memory)
 * ===================================================================== */

static int add_word(Command *c, const char *word) {
    char *copy = strdup(word);
    if (copy == NULL) return 1;
    char **bigger = realloc(c->argv, (c->argc + 2) * sizeof *bigger);
    if (bigger == NULL) { free(copy); return 1; }
    c->argv = bigger;
    c->argv[c->argc++] = copy;
    c->argv[c->argc] = NULL;                 /* argv always ends in NULL */
    return 0;
}

static int add_redirect(Command *c, TokenType type, const char *file) {
    char *copy = strdup(file);
    if (copy == NULL) return 1;
    Redirect *bigger = realloc(c->redirs, (c->redir_count + 1) * sizeof *bigger);
    if (bigger == NULL) { free(copy); return 1; }
    c->redirs = bigger;
    c->redirs[c->redir_count].type = type;
    c->redirs[c->redir_count].file = copy;
    c->redir_count++;
    return 0;
}

/* Move the finished command *c to the end of pipeline p, then empty *c. */
static int add_command(Pipeline *p, Command *c) {
    if (c->argv == NULL) {                   /* "> file" alone: still give it an argv */
        c->argv = calloc(1, sizeof *c->argv);
        if (c->argv == NULL) return 1;
    }
    Command *bigger = realloc(p->cmds, (p->count + 1) * sizeof *bigger);
    if (bigger == NULL) return 1;
    p->cmds = bigger;
    p->cmds[p->count++] = *c;
    *c = (Command){NULL, 0, NULL, 0};
    return 0;
}

/* Move the finished pipeline *p to the end of list, then empty *p. */
static int add_pipeline(CommandList *list, Pipeline *p) {
    Pipeline *bigger = realloc(list->items, (list->count + 1) * sizeof *bigger);
    if (bigger == NULL) return 1;
    list->items = bigger;
    list->items[list->count++] = *p;
    *p = (Pipeline){NULL, 0};
    return 0;
}

static int command_is_empty(const Command *c) {
    return c->argc == 0 && c->redir_count == 0;
}

static void syntax_error(const char *near) {
    fprintf(stderr, "barsheyl: syntax error near unexpected token `%s'\n", near);
}

/* =====================================================================
 * parse
 * ===================================================================== */

int parse(const TokenList *tokens, CommandList *out) {
    out->items = NULL;
    out->count = 0;

    Pipeline pipeline = {NULL, 0};           /* the pipeline being built */
    Command cmd = {NULL, 0, NULL, 0};        /* the command being built */

    for (size_t i = 0; i < tokens->count; i++) {
        const Token *tok = &tokens->items[i];
        switch (tok->type) {
        case TOK_WORD:                       /* name or argument */
            if (add_word(&cmd, tok->text)) goto oom;
            break;

        case TOK_IN:                         /* < file, > file, >> file */
        case TOK_OUT:
        case TOK_APPEND:
            if (i + 1 >= tokens->count) { syntax_error("newline"); goto fail; }
            if (tokens->items[i + 1].type != TOK_WORD) {
                syntax_error(tokens->items[i + 1].text);
                goto fail;
            }
            if (add_redirect(&cmd, tok->type, tokens->items[i + 1].text)) goto oom;
            i++;                             /* the file name is used up */
            break;

        case TOK_PIPE:                       /* end of one command in the pipeline */
            if (command_is_empty(&cmd)) { syntax_error("|"); goto fail; }
            if (add_command(&pipeline, &cmd)) goto oom;
            break;

        case TOK_SEMI:                       /* end of the whole pipeline */
            if (command_is_empty(&cmd)) { syntax_error(";"); goto fail; }
            if (add_command(&pipeline, &cmd) || add_pipeline(out, &pipeline)) goto oom;
            break;
        }
    }

    /* End of the line. "ls ;" is fine, but "ls |" is missing a command. */
    if (!command_is_empty(&cmd)) {
        if (add_command(&pipeline, &cmd) || add_pipeline(out, &pipeline)) goto oom;
    } else if (pipeline.count > 0) {
        fprintf(stderr, "barsheyl: syntax error: unexpected end of file\n");
        goto fail;
    }
    return 0;

oom:
    fprintf(stderr, "barsheyl: out of memory\n");
fail:
    free_command(&cmd);
    free_pipeline(&pipeline);
    free_command_list(out);
    return 1;
}
