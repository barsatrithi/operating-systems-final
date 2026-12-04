#ifndef COMMANDS_H
#define COMMANDS_H

#include <stddef.h>

//sheyla, when you are building out the front page, 
//it can loop over the builtin_list() function to help print
//the glossary, makes it easier and more efficent rather than hard-coding it in :D
typedef struct {
    const char *name;
    int (*fn)(char **argv);  
    const char *usage;       
    const char *desc;         
} Builtin;

const Builtin *builtin_list(size_t *count);

 //basically this runs the one command and anything built in 
 //will be in the parent
 //everything else will be FORKED!
int run_command(char **argv);

//after EVERY MCOMMAND...it will check this
int shell_should_exit(void);
int shell_exit_code(void);

void commands_cleanup(void);

#endif
