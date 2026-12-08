/* BarSheyl main loop: show the welcome menu once, then repeat
 *   prompt -> read a line -> tokenize -> run the command -> check for exit
 * until the user types exit (or presses Ctrl-D).
 * | < > >> ; are refused for now: they need the parser. */
#define _POSIX_C_SOURCE 200809L

#include "commands.h"
#include "menu.h"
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

        // splitting input into words and symbols (see tokenizer.h)
        TokenList toks;
        if (tokenize(line, &toks) != 0) continue;     /* tokenize printed the error */

        // collecting the words into an argument list ending in NULL
        char **argv = malloc((toks.count + 1) * sizeof *argv);
        if (argv == NULL) { free_tokens(&toks); break; }
        size_t argc = 0;
        int symbol = 0;
        for (size_t i = 0; i < toks.count; i++) {
            if (toks.items[i].type != TOK_WORD) {
                fprintf(stderr, "barsheyl: `%s' is not supported yet (needs the parser)\n",
                        toks.items[i].text);
                symbol = 1;
                break;
            }
            argv[argc++] = toks.items[i].text;
        }
        argv[argc] = NULL;

        if (!symbol) run_command(argv);
        free(argv);              /* the words themselves belong to toks */
        free_tokens(&toks);
        if (shell_should_exit()) break;
    }

    // clean up memory
    free(line);
    commands_cleanup();
    return shell_exit_code();
}
