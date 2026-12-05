SRC := src
OBJ := obj
BIN := bin
EXECUTABLE := filesys

SRCS := $(wildcard $(SRC)/*.c)
OBJS := $(patsubst $(SRC)/%.c,$(OBJ)/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)
EXEC := $(BIN)/$(EXECUTABLE)
INCS := -Iinclude/

CC := gcc
CFLAGS := -g -Wall -Wextra -std=c99 $(INCS) -MMD -MP
LDFLAGS :=

all: $(EXEC)

$(EXEC): $(OBJS) | $(BIN)
	$(CC) $(CFLAGS) $(OBJS) -o $@ $(LDFLAGS)

$(OBJ)/%.o: $(SRC)/%.c | $(OBJ)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ) $(BIN):
	mkdir -p $@

# usage: make run IMG=path/to/fat32.img
run: $(EXEC)
	$(EXEC) $(IMG)

clean:
	rm -rf $(OBJ) $(BIN)

-include $(DEPS)

.PHONY: run clean all
