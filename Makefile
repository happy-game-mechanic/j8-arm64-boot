BUILD := build
TARGET64 := $(BUILD)/j8-hello.elf
TARGET32 := $(BUILD)/j8-hello-arm32.elf
TARGET32_RAW_ELF := $(BUILD)/droiddiag-arm32-raw.elf
TARGET32_RAW_BIN := $(BUILD)/droiddiag-arm32.bin
TARGET32_PIC_ELF := $(BUILD)/droiddiag-arm32-pic.elf
TARGET32_PIC_BIN := $(BUILD)/droiddiag-arm32-pic.bin
CC := clang
OBJCOPY := llvm-objcopy
OBJDUMP := llvm-objdump
QEMU64 := qemu-system-aarch64
QEMU32 := qemu-system-arm

CFLAGS64 := --target=aarch64-none-elf -mcpu=cortex-a53 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -O2 -Wall -Wextra
LDFLAGS64 := --target=aarch64-none-elf -fuse-ld=lld -nostdlib -Wl,-T,linker.ld -Wl,-Map,$(BUILD)/j8-hello.map

CFLAGS32 := --target=arm-none-eabi -mcpu=cortex-a15 -marm -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -O2 -Wall -Wextra
LDFLAGS32 := --target=arm-none-eabi -fuse-ld=lld -nostdlib -Wl,-T,linker32.ld -Wl,-Map,$(BUILD)/j8-hello-arm32.map

CFLAGS32_RAW := $(CFLAGS32)
CFLAGS32_PIC := --target=arm-none-eabi -mcpu=cortex-a15 -marm -ffreestanding -fno-builtin -fno-stack-protector -fpie -O2 -Wall -Wextra
LDFLAGS32_RAW := --target=arm-none-eabi -fuse-ld=lld -nostdlib -Wl,-T,linker32-raw.ld -Wl,-Map,$(BUILD)/droiddiag-arm32-raw.map
LDFLAGS32_PIC := --target=arm-none-eabi -fuse-ld=lld -nostdlib -Wl,-T,linker32-pic.ld -Wl,-Map,$(BUILD)/droiddiag-arm32-pic.map

.PHONY: all run run32 raw32 pic32 runpic32

all: $(TARGET64) $(TARGET32) $(TARGET32_RAW_BIN) $(TARGET32_PIC_BIN)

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

$(BUILD)/start32-raw.o: src/start32_raw.S | $(BUILD)
	$(CC) $(CFLAGS32_RAW) -c $< -o $@

$(BUILD)/main32-raw.o: src/main32_raw.c | $(BUILD)
	$(CC) $(CFLAGS32_RAW) -c $< -o $@

$(TARGET32_RAW_ELF): $(BUILD)/start32-raw.o $(BUILD)/main32-raw.o linker32-raw.ld
	$(CC) $(LDFLAGS32_RAW) $(BUILD)/start32-raw.o $(BUILD)/main32-raw.o -o $@

$(TARGET32_RAW_BIN): $(TARGET32_RAW_ELF)
	$(OBJCOPY) -O binary $< $@

raw32: $(TARGET32_RAW_BIN)

run: $(TARGET64)
	$(QEMU64) -M virt -cpu cortex-a53 -nographic -kernel $(TARGET64)

run32: $(TARGET32)
	$(QEMU32) -M virt -cpu cortex-a15 -nographic -kernel $(TARGET32)

$(BUILD)/start32-pic.o: src/start32_pic.S | $(BUILD)
	$(CC) $(CFLAGS32_PIC) -c $< -o $@

$(BUILD)/main32-pic.o: src/main32_pic.c src/memory_validate.h | $(BUILD)
	$(CC) $(CFLAGS32_PIC) -c $< -o $@

$(BUILD)/memory-validate.o: src/memory_validate.c src/memory_validate.h | $(BUILD)
	$(CC) $(CFLAGS32_PIC) -c $< -o $@

$(TARGET32_PIC_ELF): $(BUILD)/start32-pic.o $(BUILD)/main32-pic.o $(BUILD)/memory-validate.o linker32-pic.ld
	$(CC) $(LDFLAGS32_PIC) $(BUILD)/start32-pic.o $(BUILD)/main32-pic.o $(BUILD)/memory-validate.o -o $@

$(TARGET32_PIC_BIN): $(TARGET32_PIC_ELF)
	$(OBJCOPY) -O binary $< $@

pic32: $(TARGET32_PIC_BIN)

runpic32: $(TARGET32_PIC_BIN)
	$(QEMU32) -M virt -cpu cortex-a15 -m 2G -nographic -device loader,file=$(TARGET32_PIC_BIN),addr=0x80008000,cpu-num=0
