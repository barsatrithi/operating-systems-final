#include "menu.h"
#include "commands.h"

#include <stdio.h>

/* =====================================================================
 * Startup Menu for BarSheyl
 * ===================================================================== */

void print_menu(void) {
    size_t count = 0;

    // pulling all the built-in commands
    const Builtin *builtins = builtin_list(&count);

    printf("\n ******************************* Welcome to BarSheyl ******************************* \n");
    printf("\n BarSheyl Commands: \n\n");

    for (size_t i = 0; i < count; i++) {
        printf("  %-25s %s\n",
            builtins[i].usage,
            builtins[i].desc);
    }

    printf("\n Type 'help' to see the commands again.");
    printf("\n Type 'exit' to leave BarSheyl.\n\n");
    printf("\n *********************************************************************************** \n\n");
}
