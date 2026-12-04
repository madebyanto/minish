CC := gcc
LD := ld

CFLAGS := -std=gnu11 -Wall -Wextra -Werror -O2 -ffreestanding -fno-builtin \
	-fno-tree-loop-distribute-patterns -fno-stack-protector -fpie \
	-fno-asynchronous-unwind-tables -mgeneral-regs-only
LDFLAGS := -nostdlib -static -no-pie -T rinux.ld

.PHONY: all clean

all: sh

sh.o: sh.c Makefile
	$(CC) $(CFLAGS) -c $< -o $@

minish: sh.o rinux.ld
	$(LD) $(LDFLAGS) $< -o $@

clean:
	rm -f sh.o sh