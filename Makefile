# Build on the DE10-Nano (gcc 4.6, kernel 3.18):  make && ./champion_town
CC      ?= gcc
CFLAGS  ?= -std=gnu99 -O2 -Wall -Wextra -Wno-missing-field-initializers
LDLIBS  = -lm -lrt -ldl -pthread
SRC     = src/main.c src/hw.c src/input.c src/gfx.c src/world.c \
          src/soccer.c src/hoops.c src/tennis.c src/dash.c src/engine.c src/records.c src/audio.c
PROGRAM = champion_town

.PHONY: all clean run

all: $(PROGRAM)

$(PROGRAM): $(SRC) src/game.h
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LDLIBS)

run: $(PROGRAM)
	./$(PROGRAM)

clean:
	$(RM) $(PROGRAM)
