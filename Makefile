CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -g

SRCS = main.c commands.c tokenizer.c parser.c menu.c
HDRS = commands.h tokenizer.h parser.h menu.h

barsheyl: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -o $@ $(SRCS)

test_tokenizer: tokenizer.c test_tokenizer.c tokenizer.h
	$(CC) $(CFLAGS) -o $@ tokenizer.c test_tokenizer.c

test_parser: tokenizer.c parser.c test_parser.c tokenizer.h parser.h
	$(CC) $(CFLAGS) -o $@ tokenizer.c parser.c test_parser.c

test: test_tokenizer test_parser
	./test_tokenizer
	./test_parser

clean:
	rm -f barsheyl barsheyl_test test_tokenizer test_parser

.PHONY: test clean
