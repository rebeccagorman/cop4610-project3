SRC := src
OBJ := obj
EXECUTABLE := filesys

SRCS := $(wildcard $(SRC)/*.c)
OBJS := $(patsubst $(SRC)/%.c,$(OBJ)/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)
INCS := -Iinclude/

CC := gcc
CFLAGS := -g -Wall -Wextra -std=c99 $(INCS) -MMD -MP
LDFLAGS :=

all: $(EXECUTABLE)

$(EXECUTABLE): $(OBJS)
	$(CC) $(CFLAGS) $(OBJS) -o $@ $(LDFLAGS)

$(OBJ)/%.o: $(SRC)/%.c | $(OBJ)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ):
	mkdir -p $(OBJ)

run: $(EXECUTABLE)
	./$(EXECUTABLE) $(IMG)

clean:
	rm -rf $(OBJ) $(EXECUTABLE)

-include $(DEPS)

.PHONY: run clean all
