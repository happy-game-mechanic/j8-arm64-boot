BUILD := build
TARGET64 := $(BUILD)/j8-hello.elf
TARGET32 := $(BUILD)/j8-hello-arm32.elf
CC := clang
QEMU64 := qemu-system-aarch64
QEMU32 := qemu-system-arm

CFLAGS64 := --target=aarch64-none-elf -mcpu=cortex-a53 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -O2 -Wall -Wextra
LDFLAGS64 := --target=aarch64-none-elf -fuse-ld=lld -nostdlib -Wl,-T,linker.ld -Wl,-Map,$(BUILD)/j8-hello.map

CFLAGS32 := --target=arm-none-eabi -mcpu=cortex-a15 -marm -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -O2 -Wall -Wextra
LDFLAGS32 := --target=arm-none-eabi -fuse-ld=lld -nostdlib -Wl,-T,linker32.ld -Wl,-Map,$(BUILD)/j8-hello-arm32.map

.PHONY: all run run32

all: $(TARGET64) $(TARGET32)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/start.o: src/start.S | $(BUILD)
	$(CC) $(CFLAGS64) -c $< -o $@

$(BUILD)/main.o: src/main.c | $(BUILD)
	$(CC) $(CFLAGS64) -c $< -o $@

$(TARGET64): $(BUILD)/start.o $(BUILD)/main.o linker.ld
	$(CC) $(LDFLAGS64) $(BUILD)/start.o $(BUILD)/main.o -o $@

$(BUILD)/start32.o: src/start32.S | $(BUILD)
	$(CC) $(CFLAGS32) -c $< -o $@

$(BUILD)/main32.o: src/main32.c | $(BUILD)
	$(CC) $(CFLAGS32) -c $< -o $@

$(TARGET32): $(BUILD)/start32.o $(BUILD)/main32.o linker32.ld
	$(CC) $(LDFLAGS32) $(BUILD)/start32.o $(BUILD)/main32.o -o $@

run: $(TARGET64)
	$(QEMU64) -M virt -cpu cortex-a53 -nographic -kernel $(TARGET64)

run32: $(TARGET32)
	$(QEMU32) -M virt -cpu cortex-a15 -nographic -kernel $(TARGET32)
