CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror -pedantic

.PHONY: all test clean
all: test_arm32

test_arm32: arm32.c mmu.c devices.c test_arm32.c arm32.h mmu.h devices.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c test_arm32.c -o $@

test: test_arm32
	./test_arm32

clean:
	rm -f test_arm32
