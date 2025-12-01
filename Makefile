# Minimal repro for sokol depth-stencil state poisoning bug

CC = gcc
CFLAGS = -Wall -Wextra -O2 -std=c11 -D_GNU_SOURCE

# Linux
LIBS = -lX11 -lXi -lXcursor -lGL -ldl -lm -lpthread

all: repro

repro: main.c sokol_gfx.h
	$(CC) $(CFLAGS) -o $@ main.c $(LIBS)

repro_fixed: main.c sokol_gfx_fixed.h
	$(CC) $(CFLAGS) -DUSE_FIXED_HEADER -o $@ main.c $(LIBS)

clean:
	rm -f repro repro_fixed result.png

run: repro
	./repro

fixed: repro_fixed
	./repro_fixed

.PHONY: all clean run fixed
