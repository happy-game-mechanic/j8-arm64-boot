CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror -pedantic
ARM_CC ?= arm-linux-gnueabihf-gcc
ARM_OBJDUMP ?= arm-linux-gnueabihf-objdump
ARM_CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -march=armv5te -marm -mfloat-abi=soft
ARM_LDFLAGS ?= -nostdlib -static -no-pie -Wl,--build-id=none -Wl,-z,max-page-size=0x1000 -Wl,-z,common-page-size=0x1000 -Wl,-T,guest/linker.ld -Wl,--no-undefined
.PHONY: all test real-ext2-test guest guest-test clean
all: test_arm32 test_ext2 test_partition test_machine_storage test_boot_contract test_bin_loader
test_arm32: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c machine.c test_arm32.c arm32.h mmu.h devices.h machine.h blockdev.h partition.h ext2.h boot_contract.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c machine.c test_arm32.c -o $@
test_partition: partition.c blockdev.c test_partition.c partition.h blockdev.h
	$(CC) $(CFLAGS) partition.c blockdev.c test_partition.c -o $@
test_machine_storage: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c machine.c test_machine_storage.c arm32.h mmu.h devices.h blockdev.h partition.h ext2.h machine.h boot_contract.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c machine.c test_machine_storage.c -o $@
test_bin_loader: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c machine.c test_bin_loader.c arm32.h mmu.h devices.h machine.h blockdev.h partition.h ext2.h boot_contract.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c machine.c test_bin_loader.c -o $@
test_boot_contract: test_boot_contract.c boot_contract.h arm32.h
	$(CC) $(CFLAGS) test_boot_contract.c -o $@
test_ext2: ext2.c blockdev.c test_ext2.c ext2.h blockdev.h
	$(CC) $(CFLAGS) ext2.c blockdev.c test_ext2.c -o $@
test: test_arm32 test_ext2 test_partition test_machine_storage test_boot_contract test_bin_loader
	./test_arm32
	./test_ext2
	./test_partition
	./test_machine_storage
	./test_boot_contract
	./test_bin_loader
test_ext2_image: ext2.c blockdev.c test_ext2_image.c ext2.h blockdev.h
	$(CC) $(CFLAGS) ext2.c blockdev.c test_ext2_image.c -o $@
real-ext2-test: test_ext2_image
	./test_real_ext2.sh
guest.elf: guest/start.c guest/runtime.h guest/linker.ld
	$(ARM_CC) $(ARM_CFLAGS) $(ARM_LDFLAGS) -Iguest guest/start.c -o $@
guest_runner: arm32.c mmu.c devices.c blockdev.c partition.c ext2.c machine.c guest_runner.c arm32.h mmu.h devices.h blockdev.h partition.h ext2.h machine.h boot_contract.h
	$(CC) $(CFLAGS) arm32.c mmu.c devices.c blockdev.c partition.c ext2.c machine.c guest_runner.c -o $@
guest: guest.elf
	$(ARM_OBJDUMP) -d guest.elf
guest-test: test guest.elf guest_runner
	$(ARM_OBJDUMP) -d guest.elf
	arm-linux-gnueabihf-readelf -l guest.elf
	./guest_runner guest.elf
clean:
	rm -f test_arm32 test_ext2 test_ext2_image test_partition test_machine_storage test_boot_contract test_bin_loader guest.elf guest_runner
