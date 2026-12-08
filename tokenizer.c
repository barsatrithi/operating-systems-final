#define _POSIX_C_SOURCE 200809L
#include "tokenizer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =====================================================================
 * Small helpers
 * ===================================================================== */

/* A growing string for the word currently being built. */
typedef struct { char *data; size_t len, cap; } WordBuf;

/* Append n raw bytes. Returns 0, or 1 if out of memory. */
static int wb_add(WordBuf *b, const char *s, size_t n) {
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

/* Append one character the user meant literally (it was quoted or escaped).
 * A plain $ or \ gets an escape mark so that expand_word() in commands.c
 * does not treat it as the start of a variable. */
static int wb_add_plain(WordBuf *b, char c) {
    if (c == '$')  return wb_add(b, "\\$", 2);
    if (c == '\\') return wb_add(b, "\\\\", 2);
    return wb_add(b, &c, 1);
}

/* Add a token with a copy of text. Returns 0, or 1 if out of memory. */
static int push_token(TokenList *list, TokenType type, const char *text, int quoted) {
    if (list->count == list->cap) {
        size_t cap = list->cap ? list->cap * 2 : 8;
        Token *bigger = realloc(list->items, cap * sizeof *bigger);
        if (bigger == NULL) return 1;
        list->items = bigger;
        list->cap = cap;
    }
    char *copy = strdup(text);
    if (copy == NULL) return 1;
    list->items[list->count].type = type;
    list->items[list->count].text = copy;
    list->items[list->count].quoted = quoted;
    list->count++;
    return 0;
}

int token_list_add(TokenList *list, const Token *tok) {
    return push_token(list, tok->type, tok->text, tok->quoted);
}

static int is_space(char c)  { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
static int is_symbol(char c) { return c == '|' || c == '<' || c == '>' || c == ';'; }

/* A word ends at a space, at a symbol, or at the end of the line. */
static int ends_word(char c) { return c == '\0' || is_space(c) || is_symbol(c); }

/* =====================================================================
 * tokenize
 * ===================================================================== */

int tokenize(const char *line, TokenList *out) {
    out->items = NULL;
    out->count = 0;
    out->cap = 0;

    WordBuf w = {NULL, 0, 0};
    int in_word = 0;             /* 1 once the current word has started */
    int quoted = 0;              /* 1 once part of the current word was quoted */
    const char *p = line;

    for (;;) {
        char c = *p;

        /* ---------- end of a word ---------- */
        if (ends_word(c)) {
            if (in_word) {       /* "" makes an empty word, so test in_word, not w.len */
                if (push_token(out, TOK_WORD, w.data ? w.data : "", quoted)) goto oom;
                w.len = 0;
                if (w.data) w.data[0] = '\0';
                in_word = 0;
                quoted = 0;
            }
            if (c == '\0') break;
            if (is_space(c)) { p++; continue; }

            /* a symbol: | < > >> ; */
            TokenType type;
            const char *text;
            if (c == '>' && p[1] == '>') { type = TOK_APPEND; text = ">>"; }
            else if (c == '>')           { type = TOK_OUT;    text = ">";  }
            else if (c == '<')           { type = TOK_IN;     text = "<";  }
            else if (c == '|')           { type = TOK_PIPE;   text = "|";  }
            else                         { type = TOK_SEMI;   text = ";";  }
            if (push_token(out, type, text, 0)) goto oom;
            p += strlen(text);
            continue;
        }

        /* ---------- things that only count at the start of a word ---------- */
        if (!in_word && c == '#') break;               /* comment: skip the rest */

        if (!in_word && c == '~' && (p[1] == '/' || ends_word(p[1]))) {
            if (wb_add(&w, "${HOME}", 7)) goto oom;    /* expanded in commands.c */
            in_word = 1;
            p++;
            continue;
        }

        if (c == '\\' && p[1] == '\0') { p++; continue; }   /* bash drops a trailing \ */

        /* ---------- inside a word ---------- */
        in_word = 1;
        if (c == '\\' || c == '\'' || c == '"') quoted = 1;
        switch (c) {
        case '\\':                                     /* \x -> plain x */
            if (wb_add_plain(&w, p[1])) goto oom;
            p += 2;
            break;

        case '\'': {                                   /* '...' everything is plain */
            const char *close = strchr(p + 1, '\'');
            if (close == NULL) {
                fprintf(stderr, "barsheyl: syntax error: missing closing '\n");
                goto fail;
            }
            for (const char *q = p + 1; q < close; q++)
                if (wb_add_plain(&w, *q)) goto oom;
            p = close + 1;
            break;
        }

        case '"':                                      /* "..." only $ stays special */
            p++;
            while (*p != '"') {
                if (*p == '\0') {
                    fprintf(stderr, "barsheyl: syntax error: missing closing \"\n");
                    goto fail;
                }
                if (*p == '\\' && p[1] != '\0' && strchr("$`\"\\", p[1]) != NULL) {
                    if (wb_add_plain(&w, p[1])) goto oom;   /* \$ \` \" \\ */
                    p += 2;
                } else if (*p == '$') {
                    if (wb_add(&w, "$", 1)) goto oom;       /* expands later */
                    p++;
                } else {
                    if (wb_add_plain(&w, *p)) goto oom;     /* any other \ stays */
                    p++;
                }
            }
            p++;                                       /* skip the closing " */
            break;

        case '$':                                      /* unquoted $: expands later */
            if (wb_add(&w, "$", 1)) goto oom;
            p++;
            break;

        default:
            if (wb_add_plain(&w, c)) goto oom;
            p++;
            break;
        }
    }

    free(w.data);
    return 0;

oom:
    fprintf(stderr, "barsheyl: out of memory\n");
fail:
    free(w.data);
    free_tokens(out);
    return 1;
}

void free_tokens(TokenList *list) {
    if (list == NULL) return;
    for (size_t i = 0; i < list->count; i++) free(list->items[i].text);
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}
