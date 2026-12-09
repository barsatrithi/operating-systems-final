#ifndef PARSER_H
#define PARSER_H

#include <stddef.h>
#include "tokenizer.h"

 //parser for the tokenizer after, it groups a flat list of tokens into commands the shell needs to run

typedef struct {
    TokenType type;   
    char *file;       
} Redirect;

typedef struct {
    char **argv;          //cmd names and lists
    size_t argc;          
    Redirect *redirs;     
    size_t redir_count;
} Command;

typedef struct {
    Command *cmds;      
    size_t count;
} Pipeline;

typedef struct {
    Pipeline *items;   
    size_t count;
} CommandList;

//return 0 on success
int parse(const TokenList *tokens, CommandList *out);

void free_command_list(CommandList *list);

#endif
