/* BarSheyl main loop: show the welcome menu once, then repeat
 *   prompt -> read a line -> tokenize -> expand aliases -> parse -> run
 * until the user types exit (or presses Ctrl-D). */
#define _POSIX_C_SOURCE 200809L

#include "commands.h"
#include "menu.h"
#include "parser.h"
#include "tokenizer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =====================================================================
 * Main Shell Loop
 * ===================================================================== */

int main(void) {
    char *line = NULL;
    size_t cap = 0;

    // prints menu once during startup
    print_menu();

    // loop for running commands while in BarSheyl
    while (1) {

        // displaying shell prompt
        printf("barsheyl> ");
        fflush(stdout);

        // reading input from user
        if (getline(&line, &cap, stdin) == -1) { putchar('\n'); break; }
        line[strcspn(line, "\n")] = '\0';

        // step 1: splitting input into words and symbols (see tokenizer.h)
        TokenList toks;
        if (tokenize(line, &toks) != 0) { set_last_status(2); continue; }

        // step 2: swapping aliases for the text they stand for
        TokenList expanded;
        int bad = expand_aliases(&toks, &expanded);
        free_tokens(&toks);
        if (bad) { set_last_status(2); continue; }

        // step 3: grouping tokens into pipelines and commands (see parser.h)
        CommandList cmds;
        bad = parse(&expanded, &cmds);
        free_tokens(&expanded);
        if (bad) { set_last_status(2); continue; }

        // step 4: running each pipeline in order (they were split at ;)
        for (size_t i = 0; i < cmds.count && !shell_should_exit(); i++)
            run_pipeline(&cmds.items[i]);
        free_command_list(&cmds);
        if (shell_should_exit()) break;
    }

    // clean up memory
    free(line);
    commands_cleanup();
    return shell_exit_code();
}
