SRC := src
OBJ := obj
BIN := bin
EXECUTABLE := filesys
SRCS := $(wildcard $(SRC)/*.c)
OBJS := $(patsubst $(SRC)/%.c,$(OBJ)/%.o,$(SRCS))
EXEC := $(BIN)/$(EXECUTABLE)
CC := gcc
CFLAGS := -g -Wall -Wextra -std=c99 -Iinclude/
LDFLAGS :=

all: $(EXECUTABLE)

$(EXECUTABLE): $(EXEC)
	ln -sf $(EXEC) $@

$(EXEC): $(OBJS) | $(BIN)
	$(CC) $(CFLAGS) $(OBJS) $(LDFLAGS) -o $@

$(OBJ)/%.o: $(SRC)/%.c $(wildcard include/*.h) | $(OBJ)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ) $(BIN):
	mkdir -p $@

run: $(EXEC)
	$(EXEC) $(IMAGE)

clean:
	rm -f $(OBJ)/*.o $(EXEC) $(EXECUTABLE)

.PHONY: all run clean
