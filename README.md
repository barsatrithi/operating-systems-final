# BarSheyl
### Operating System Final Project 
### Barsat Rithi & Sheyla Almanzar-Abreu

## Project Overview

BarSheyl is a simple Unix-style shell written in C. It provides an interactive command-line environment where users can execute built in commands and programs. Our shell supports command pipeline, input/output, aliases, and environment variables. 

## Built-in Commands

- `help` — Displays the list of available built-in commands
- `cd [dir]` — Changes the current directory, with no argument changes to the home directory
- `set [NAME=value]` — Sets a shell variable, with no arguments displays stored shell variables
- `unset NAME` — Removes a shell variable
- `export NAME[=value]` — Exports a variable so child processes can access it
- `alias [name='cmd']` — Creates an alias, with no arguments lists aliases
- `unalias [-a] name` — Removes an alias. Use `-a` to remove all aliases
- `exit [n]` — Exits the shell, optionally with a specified status code

BarSheyl additionally supports commands: `ls`, `pwd`, `echo`, `clear` and `cat`.

## Supported Features 


- **Pipelines (`|`)** — Connects the output of one command to another
- **Input redirection (`<`)** — Reads input from a file
- **Output redirection (`>`, `>>`)** — Writes output to a file, either replacing or appending
- **Command sequencing (`;`)** — Runs multiple commands in sequence
- **Variable expansion (`$NAME`, `${NAME}`, `$?`)** — Expands shell variables and the previous command's exit status
- **Aliases** — Replaces an alias with its associated command before execution

## Running BarSheyl!

From the project directory, compile the shell using:

```bash
make
```

Start the shell with:

```bash
./barsheyl
```

Once the shell starts, enter commands at the `barsheyl>` prompt.

To view the available built-in commands menu, enter:

```bash
help
```

To exit the shell, enter:

```bash
exit
```

## Project Files

- `main.c` — Contains the main shell loop and handles user input
- `commands.c` — Implements built-in commands and command execution
- `commands.h` — Contains command-related structures and function declarations
- `menu.c` / `menu.h` — Displays the startup menu
- `tokenizer.c` / `tokenizer.h` — Breaks input into tokens
- `parser.c` / `parser.h` — Parses commands into an executable structure
- `Makefile` — Compiles the project and provides test and cleanup targets

## Key Sources Referenced to Create BarSheyl
"Projects for an Operating Systems Class"
https://github.com/remzi-arpacidusseau/ostep-projects/tree/master
