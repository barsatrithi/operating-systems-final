#ifndef COMMANDS_H
#define COMMANDS_H

#include <stddef.h>
#include "parser.h"
#include "tokenizer.h"

//loops to get the main menu shown
typedef struct {
    const char *name;
    int (*fn)(char **argv);  
    const char *usage;       
    const char *desc;         
} Builtin;

const Builtin *builtin_list(size_t *count);

//swaps every alias for the text it stands for. this runs on the tokens,
//before the parser, so an alias can hold | ; < > too
//returns 0, or 1 after printing an error (out is then empty)
int expand_aliases(const TokenList *in, TokenList *out);

 //basically this runs one pipeline (cmd | cmd | ...)
 //a single built-in command will be in the parent
 //everything else will be FORKED! (in a pipeline even built-ins, like bash)
int run_pipeline(const Pipeline *p);

//sets $? when a line never ran (2 = syntax error, like bash)
void set_last_status(int status);

int shell_should_exit(void);
int shell_exit_code(void);

void commands_cleanup(void);

#endif
