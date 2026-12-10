BUILD := build
TARGET := $(BUILD)/j8-hello.elf
CC := clang
QEMU := qemu-system-aarch64

CFLAGS := --target=aarch64-none-elf -mcpu=cortex-a53 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -O2 -Wall -Wextra
LDFLAGS := --target=aarch64-none-elf -fuse-ld=lld -nostdlib -Wl,-T,linker.ld -Wl,-Map,$(BUILD)/j8-hello.map

.PHONY: all run

all: $(TARGET)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/start.o: src/start.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/main.o: src/main.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(BUILD)/start.o $(BUILD)/main.o linker.ld
	$(CC) $(LDFLAGS) $(BUILD)/start.o $(BUILD)/main.o -o $@

run: $(TARGET)
	$(QEMU) -M virt -cpu cortex-a53 -nographic -kernel $(TARGET)
