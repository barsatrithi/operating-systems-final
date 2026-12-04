/* THROWAWAY test driver so you can try commands.c before your partner's
 * front page and tokenizer exist. Splits on spaces only (no quotes, no pipes).
 * Delete this file once the real main loop calls run_command(). */
#define _POSIX_C_SOURCE 200809L
#include "commands.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    char *line = NULL;
    size_t cap = 0;
    while (1) {
        printf("barsheyl> ");
        fflush(stdout);
        if (getline(&line, &cap, stdin) == -1) { putchar('\n'); break; }
        line[strcspn(line, "\n")] = '\0';

        char *argv[64];
        int argc = 0;
        for (char *t = strtok(line, " \t"); t && argc < 63; t = strtok(NULL, " \t"))
            argv[argc++] = t;
        argv[argc] = NULL;

        run_command(argv);
        if (shell_should_exit()) break;
    }
    free(line);
    commands_cleanup();
    return shell_exit_code();
}
