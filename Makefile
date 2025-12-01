# Minimal repro for sokol depth-stencil state poisoning bug

CC = gcc
CFLAGS = -Wall -Wextra -O2 -std=c11 -D_GNU_SOURCE

# Linux
LIBS = -lX11 -lXi -lXcursor -lGL -ldl -lm -lpthread

all: repro

repro: main.c
	$(CC) $(CFLAGS) -o $@ $< $(LIBS)

clean:
	rm -f repro result.png

run: repro
	./repro

.PHONY: all clean run
