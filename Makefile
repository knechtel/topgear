CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra -std=gnu99
SDL_CFLAGS := $(shell pkg-config --cflags sdl2)
SDL_LIBS   := $(shell pkg-config --libs sdl2)

turbo: main.c
	$(CC) $(CFLAGS) $(SDL_CFLAGS) -o $@ $< $(SDL_LIBS) -lm

run: turbo
	./turbo

clean:
	rm -f turbo

.PHONY: run clean
