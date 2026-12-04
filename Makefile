CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -g

barsheyl_test: commands.c test_main.c commands.h
	$(CC) $(CFLAGS) -o $@ commands.c test_main.c

clean:
	rm -f barsheyl_test
