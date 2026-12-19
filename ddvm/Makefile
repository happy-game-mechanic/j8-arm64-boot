CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror -pedantic
ARM_CC ?= arm-linux-gnueabihf-gcc
ARM_OBJDUMP ?= arm-linux-gnueabihf-objdump
ARM_OBJCOPY ?= arm-linux-gnueabihf-objcopy
ARM_CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -march=armv5te -marm -mfloat-abi=soft
ARM_LDFLAGS ?= -nostdlib -static -no-pie -Wl,--build-id=none -Wl,-z,max-page-size=0x1000 -Wl,-z,common-page-size=0x1000 -Wl,-T,guest/linker.ld -Wl,--no-undefined
ARM_RAW_CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -march=armv4t -marm -mfloat-abi=soft
ARM_RAW_LDFLAGS ?= -nostdlib -static -no-pie -Wl,--build-id=none -Wl,-T,../linker32-raw.ld
RAW_BUILD := build
RAW_BIN := $(RAW_BUILD)/DroidDiag.bin
RAW_ELF := $(RAW_BUILD)/DroidDiag.bin.elf
VB1_RAW_ELF := $(RAW_BUILD)/vb1/DroidDiag.bin.elf
VB1_RAW_BIN := $(RAW_BUILD)/vb1/DroidDiag.bin
.PHONY: all test firmware-bin test_ramfs test_fs_policy test_network test_guest_net real-ext2-test guest guest-test raw-bin firmware-kernel clean
all: test_ramfs test_fs_policy test_network test_guest_net test_arm32 test_ext2 test_partition test_machine_storage test_boot_contract test_bin_loader test_shared_hardware test_exec_loader test_gicv2
test_ramfs: ramfs.c test_ramfs.c ramfs.h
	$(CC) $(CFLAGS) ramfs.c test_ramfs.c -o $@
test_fs_policy: fs_policy.c test_fs_policy.c fs_policy.h
	$(CC) $(CFLAGS) fs_policy.c test_fs_policy.c -o $@
test_network: arm32.c mmu.c devices.c network.c test_network.c arm32.h mmu.h devices.h network.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c network.c test_network.c -o $@
test_guest_net: guest/net.c test_guest_net.c guest/net.h
	$(CC) $(CFLAGS) -Iguest guest/net.c test_guest_net.c -o $@
test_arm32: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_arm32.c arm32.h mmu.h devices.h machine.h network.h fs_policy.h blockdev.h partition.h ext2.h ramfs.h boot_contract.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_arm32.c -o $@
test_partition: partition.c blockdev.c test_partition.c partition.h blockdev.h
	$(CC) $(CFLAGS) partition.c blockdev.c test_partition.c -o $@
test_machine_storage: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_machine_storage.c arm32.h mmu.h devices.h blockdev.h partition.h ext2.h machine.h network.h fs_policy.h boot_contract.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_machine_storage.c -o $@
test_bin_loader: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_bin_loader.c arm32.h mmu.h devices.h machine.h network.h fs_policy.h blockdev.h partition.h ext2.h ramfs.h boot_contract.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_bin_loader.c -o $@
test_bin_boot: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_bin_boot.c arm32.h mmu.h devices.h machine.h network.h fs_policy.h blockdev.h partition.h ext2.h ramfs.h boot_contract.h raw-bin
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_bin_boot.c -o $@
test_bin_to_elf: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_bin_to_elf.c arm32.h mmu.h devices.h machine.h network.h fs_policy.h blockdev.h partition.h ext2.h ramfs.h boot_contract.h guest.elf
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_bin_to_elf.c -o $@
test_shared_hardware: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_shared_hardware.c arm32.h mmu.h devices.h machine.h network.h fs_policy.h blockdev.h partition.h ext2.h ramfs.h boot_contract.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_shared_hardware.c -o $@
test_exec_loader: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_exec_loader.c arm32.h mmu.h devices.h machine.h network.h fs_policy.h blockdev.h partition.h ext2.h ramfs.h boot_contract.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_exec_loader.c -o $@
test_boot_contract: test_boot_contract.c boot_contract.h arm32.h
	$(CC) $(CFLAGS) test_boot_contract.c -o $@
test_gicv2: arm32.c mmu.c devices.c test_gicv2.c arm32.h mmu.h devices.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c test_gicv2.c -o $@
test_ext2: ext2.c blockdev.c test_ext2.c ext2.h blockdev.h
	$(CC) $(CFLAGS) ext2.c blockdev.c test_ext2.c -o $@
test: test_ramfs test_fs_policy test_network test_guest_net test_arm32 test_ext2 test_partition test_machine_storage test_boot_contract test_bin_loader test_shared_hardware test_exec_loader test_gicv2
	./test_ramfs
	./test_fs_policy
	./test_network
	./test_guest_net
	./test_arm32
	./test_ext2
	./test_partition
	./test_machine_storage
	./test_boot_contract
	./test_bin_loader
	./test_shared_hardware
	./test_exec_loader
	./test_gicv2
test_ext2_image: ext2.c blockdev.c test_ext2_image.c ext2.h blockdev.h
	$(CC) $(CFLAGS) ext2.c blockdev.c test_ext2_image.c -o $@
real-ext2-test: test_ext2_image
	./test_real_ext2.sh
guest.elf: guest/start.c guest/net.c guest/net.h guest/runtime.h guest/linker.ld
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) -Iguest guest/start.c guest/net.c -o $@
LWIP_ROOT := third_party/lwip
LWIP_INCLUDE := -Iguest/lwip -I$(LWIP_ROOT)/src/include
LWIP_SOURCES := \
	$(LWIP_ROOT)/src/core/def.c \
	$(LWIP_ROOT)/src/core/inet_chksum.c \
	$(LWIP_ROOT)/src/core/init.c \
	$(LWIP_ROOT)/src/core/ip.c \
	$(LWIP_ROOT)/src/core/mem.c \
	$(LWIP_ROOT)/src/core/memp.c \
	$(LWIP_ROOT)/src/core/netif.c \
	$(LWIP_ROOT)/src/core/pbuf.c \
	$(LWIP_ROOT)/src/core/raw.c \
	$(LWIP_ROOT)/src/core/stats.c \
	$(LWIP_ROOT)/src/core/sys.c \
	$(LWIP_ROOT)/src/core/tcp.c \
	$(LWIP_ROOT)/src/core/tcp_in.c \
	$(LWIP_ROOT)/src/core/tcp_out.c \
	$(LWIP_ROOT)/src/core/timeouts.c \
	$(LWIP_ROOT)/src/core/udp.c \
	$(LWIP_ROOT)/src/core/ipv4/etharp.c \
	$(LWIP_ROOT)/src/core/ipv4/icmp.c \
	$(LWIP_ROOT)/src/core/ipv4/ip4.c \
	$(LWIP_ROOT)/src/core/ipv4/ip4_addr.c \
	$(LWIP_ROOT)/src/netif/ethernet.c
firmware-kernel.elf: guest/start.c guest/runtime.h guest/exec_linker.ld guest/net.c guest/net.h guest/lwip_port.c guest/lwip_port.h guest/freestanding.c guest/lwip/arch/cc.h guest/lwip/lwipopts.h $(LWIP_SOURCES)
	@test -f $(LWIP_ROOT)/src/include/lwip/init.h || (echo "Pinned lwIP source missing; run the documented dependency checkout first." >&2; exit 1)
	$(ARM_CC) $(ARM_CFLAGS) -Os -ffunction-sections -fdata-sections -fno-unwind-tables -fno-asynchronous-unwind-tables -DDDVM_FIRMWARE_KERNEL=1 -nostdlib -static -no-pie -Wl,--build-id=none -Wl,-z,max-page-size=0x1000 -Wl,-z,common-page-size=0x1000 -Wl,-T,guest/exec_linker.ld -Wl,--no-undefined -Wl,--gc-sections -Wl,--strip-all $(LWIP_INCLUDE) -Iguest guest/start.c guest/net.c guest/lwip_port.c guest/freestanding.c $(LWIP_SOURCES) -lgcc -o $@
	@size=$$(wc -c < $@); test "$$size" -le 49152 || { echo "firmware-kernel.elf exceeds the 49152-byte APK asset limit: $$size bytes" >&2; exit 1; }
firmware-kernel: firmware-kernel.elf
	arm-linux-gnueabihf-readelf -h -l firmware-kernel.elf
example.exec.elf: guest/example_exec.c guest/runtime.h guest/exec_linker.ld
	$(ARM_CC) $(ARM_CFLAGS) -nostdlib -static -no-pie -Wl,--build-id=none -Wl,-z,max-page-size=0x1000 -Wl,-z,common-page-size=0x1000 -Wl,-T,guest/exec_linker.ld -Wl,--no-undefined -Iguest guest/example_exec.c -o $@
guest_runner: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c guest_runner.c arm32.h mmu.h devices.h blockdev.h partition.h ext2.h machine.h network.h fs_policy.h boot_contract.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c guest_runner.c -o $@

$(RAW_BUILD):
	mkdir -p $(RAW_BUILD)
$(RAW_BUILD)/start32_raw.o: ../src/start32_raw.S | $(RAW_BUILD)
	$(ARM_CC) $(ARM_RAW_CFLAGS) -c $< -o $@
$(RAW_BUILD)/main32_raw.o: ../src/main32_raw.c | $(RAW_BUILD)
	$(ARM_CC) $(ARM_RAW_CFLAGS) -c $< -o $@
$(RAW_ELF): $(RAW_BUILD)/start32_raw.o $(RAW_BUILD)/main32_raw.o ../linker32-raw.ld
	$(ARM_CC) $(ARM_RAW_CFLAGS) $(ARM_RAW_LDFLAGS) $(RAW_BUILD)/start32_raw.o $(RAW_BUILD)/main32_raw.o -o $@
$(RAW_BIN): $(RAW_ELF)
	$(ARM_OBJCOPY) -O binary $< $@
raw-bin: $(RAW_BIN)

$(VB1_RAW_ELF): $(RAW_BUILD)/start32_raw.o $(RAW_BUILD)/main32_raw.o ../linker32-raw.ld
	mkdir -p $(dir $@)
	$(ARM_CC) $(ARM_RAW_CFLAGS) $(ARM_RAW_LDFLAGS) -Wl,--defsym=__ddvm_raw_load_address=0x40000000 $(RAW_BUILD)/start32_raw.o $(RAW_BUILD)/main32_raw.o -o $@
$(VB1_RAW_BIN): $(VB1_RAW_ELF)
	$(ARM_OBJCOPY) -O binary $< $@
firmware-bin: $(VB1_RAW_BIN)

guest: guest.elf
	$(ARM_OBJDUMP) -d guest.elf
test_elf_to_bin: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_elf_to_bin.c arm32.h mmu.h devices.h machine.h network.h fs_policy.h blockdev.h partition.h ext2.h ramfs.h boot_contract.h guest.elf raw-bin
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_elf_to_bin.c -o $@
test_single_init_handoff: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_single_init_handoff.c arm32.h mmu.h devices.h machine.h network.h fs_policy.h blockdev.h partition.h ext2.h ramfs.h boot_contract.h guest.elf raw-bin
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_single_init_handoff.c -o $@
test_firmware_kernel: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_firmware_kernel.c arm32.h mmu.h devices.h machine.h network.h fs_policy.h blockdev.h partition.h ext2.h ramfs.h boot_contract.h firmware-kernel.elf firmware-bin
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c ramfs.c machine.c network.c fs_policy.c test_firmware_kernel.c -o $@
guest-test: test guest.elf example.exec.elf firmware-kernel.elf guest_runner raw-bin test_bin_boot test_bin_to_elf test_elf_to_bin test_single_init_handoff test_firmware_kernel
	$(ARM_OBJDUMP) -d guest.elf
	arm-linux-gnueabihf-readelf -l guest.elf
	./guest_runner guest.elf
	./test_bin_boot $(RAW_BIN)
	./test_bin_to_elf guest.elf
	./test_elf_to_bin guest.elf $(RAW_BIN)
	./test_single_init_handoff guest.elf $(RAW_BIN)
	./test_firmware_kernel firmware-kernel.elf $(VB1_RAW_BIN)
clean:
	rm -f test_ramfs test_fs_policy test_guest_net test_arm32 test_ext2 test_ext2_image test_partition test_machine_storage test_boot_contract test_bin_loader test_shared_hardware test_bin_boot test_bin_to_elf test_elf_to_bin test_single_init_handoff test_exec_loader test_gicv2 test_network test_firmware_kernel example.exec.elf firmware-kernel.elf guest.elf guest_runner $(RAW_BUILD)/start32_raw.o $(RAW_BUILD)/main32_raw.o $(RAW_ELF) $(RAW_BIN) $(VB1_RAW_ELF) $(VB1_RAW_BIN)
