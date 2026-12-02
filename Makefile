CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -Iinclude
TARGET = bin/filesys
SOURCES = $(wildcard src/*.c)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SOURCES) | bin
	$(CC) $(CFLAGS) $(SOURCES) -o $(TARGET)

bin:
	mkdir -p bin

clean:
	rm -f $(TARGET)