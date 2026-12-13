BUILD := build
TARGET := $(BUILD)/DroidDiag.elf
BINARY := $(BUILD)/DroidDiag.bin
CC := clang
OBJCOPY := llvm-objcopy
QEMU32 := qemu-system-arm

CFLAGS := --target=arm-none-eabi -mcpu=cortex-a15 -marm -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -O2 -Wall -Wextra
LDFLAGS := --target=arm-none-eabi -fuse-ld=lld -nostdlib -Wl,-T,linker32-raw.ld -Wl,-Map,$(BUILD)/DroidDiag.map

.PHONY: all raw32 run-raw32

all: raw32

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/start32-raw.o: src/start32_raw.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/main32-raw.o: src/main32_raw.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(BUILD)/start32-raw.o $(BUILD)/main32-raw.o linker32-raw.ld
	$(CC) $(LDFLAGS) $(BUILD)/start32-raw.o $(BUILD)/main32-raw.o -o $@

$(BINARY): $(TARGET)
	$(OBJCOPY) -O binary $< $@

raw32: $(BINARY)

run-raw32: $(BINARY)
	$(QEMU32) -M virt -cpu cortex-a15 -m 2G -nographic \
		-device loader,file=$(BINARY),addr=0x80008000,cpu-num=0
