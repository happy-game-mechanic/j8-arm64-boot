# DroidDiag Virtual Machine (DDVM)

DDVM is a project-owned virtual machine. Its guest architecture is **ARM32 / AArch32**. The initial implementation is a portable C11 instruction interpreter; it does not depend on QEMU.

## Milestone 1: ARM32 CPU interpreter

The first core supports a deliberately small A32 subset:

- ARM condition-code evaluation.
- Data-processing operations: AND, EOR, SUB, ADD, TST, TEQ, CMP, ORR, MOV, BIC and MVN.
- Immediate operands and common immediate/register barrel shifts.
- B and BL branches.
- Single byte/word loads and stores with immediate or shifted-register offsets.
- SWI/SVC exception entry at vector `0x08`, saving CPSR and banked return state.
- User/System, FIQ, IRQ, Supervisor, Abort and Undefined register banking.
- MRS/MSR CPSR/SPSR field access with basic privilege checks.
- `MOVS PC,LR` exception return for a valid saved mode.
- Undefined Instruction, IRQ, Prefetch Abort and Data Abort entry helpers with A32 vectors, banked LR/SPSR state and IRQ masking semantics.
- IRQ injection is gated by CPSR.I; exception helpers preserve the FIQ mask bit.
- Bounds/alignment checks for guest instruction and data memory.

Unsupported instruction encodings enter Undefined mode. The interpreter currently has one flat RAM array, little-endian accesses, User-mode reset and partial privileged-mode/SVC support; no MMU, coprocessors, or hardware devices. IRQ, Abort and Undefined exceptions can be entered through explicit injection APIs; unrecognized instruction encodings enter Undefined mode. Automatic bus-fault-to-Abort conversion, FIQ injection, precise asynchronous timing and full architectural corner cases remain future work. This is a CPU-core milestone, not yet a bootable PC or Linux-capable machine.

## Milestone 5: guest memory bus

The CPU now uses a guest physical-address bus with up to 16 non-overlapping regions. RAM and callback-backed MMIO are mapped separately; each region has read, write and execute permissions. Bus faults record kind, access type, address and width. Instruction-fetch faults enter Prefetch Abort; scalar data-transfer faults enter Data Abort. The legacy initializer maps its supplied buffer as flat RWX RAM for compatibility. This remains a simple physical bus: no MMU, caches, DMA, or device models are included. Multi-register transfer ranges are checked before transfer to avoid partial RAM updates on an unmapped range.

## Build and test

On Termux or a Linux host with a C11 compiler:

```sh
cd ddvm
make test
```

The core is portable C and is intended to be reused by the Android NDK/JNI layer. Android packaging will be integrated separately using the existing WebGL Audacity Gradle/NDK setup as a reference; that repository is not modified.


## V3: Additional guest system calls

The ARM32 guest SVC ABI preserves calls 0–7 and adds:
- `svc #8`: bounded write to an existing regular file (`r0=path`, `r1=offset`, `r2=buffer`, `r3=length`).
- `svc #9`: create an empty regular file (`r0=absolute path`).
- `svc #10`: rename or move a file/directory (`r0=old path`, `r1=new path`).
- `svc #11`: delete a supported file or empty directory (`r0=path`).

Successful write returns bytes written; create returns the inode number; rename/delete return zero. Rejected operations return `-1`. Guest strings and buffers are copied only after mapped guest-RAM bounds checks. The calls retain the ext2 layer's documented limits: writes do not extend file size, and create/rename/delete reject unsupported layouts. No host paths or host pointers are exposed.

## Milestone 6: ARMv7 short-descriptor MMU foundation

The separate MMU layer implements 1 MB section mappings through TTBR0 with TTBCR.N=0. It performs L1 descriptor reads through the guest physical bus, virtual-to-physical address formation, DACR domain checks, AP[2:0] privileged/user read-write permissions, section XN enforcement, and section translation (FSR 0x5), domain (0x9), permission (0xD), and external table-walk bus (0xC) fault reporting. MMU-disabled operation is identity translation. The CPU wrapper routes fetch faults to Prefetch Abort and data faults to Data Abort while retaining the fault record.

This is a constrained subset, not a complete ARMv7-A MMU: TTBR1 selection and TTBCR.N other than zero, coarse/L2 page tables, large/small pages, supersections, AFE, TLBs, caches, WXN, LPAE, and automatic integration into all interpreter fetch/load/store paths remain unimplemented. Unsupported L1 descriptor types are reported as translation faults.


## Milestone 7: CPU pipeline MMU integration

The ARM32 interpreter now owns MMU enable/configuration state (TTBR0, TTBCR and DACR). Instruction fetches, scalar byte/word loads and stores, and individual LDM/STM transfers translate virtual addresses through the section MMU before physical-bus access. Translation faults are retained in the CPU fault record and the existing fetch/data-abort paths enter the architectural exception vectors. MMU-disabled operation remains identity-mapped. This integration inherits the Milestone 6 subset limitations: TTBR0 with TTBCR.N=0 and 1 MB sections only; no L2 page tables, TLB, cache, or complete ARMv7-A system-control register model.


## Milestone 8: coarse tables and 4 KB small pages

The short-descriptor MMU now supports L1 coarse page-table descriptors and L2 4 KB small-page descriptors alongside existing 1 MB sections. Small-page translations use the L1 coarse-table base, the 8-bit L2 index, the 4 KB physical page base, per-page AP[2:0] permissions, and the small-page XN descriptor type. Page translation, domain, permission, and external L2 table-walk faults report short-descriptor FSR status values 0x7, 0xB, 0xF, and 0xE respectively. Section fault status values remain 0x5, 0x9, and 0xD. Large pages, supersections, TTBR1, TLBs, caches, AFE, WXN, and LPAE remain unsupported.


## Milestone 9: TTBR0/TTBR1 selection and system-control enable

The short-descriptor MMU implements TTBCR.N values 0–7 for selecting TTBR0 versus TTBR1. TTBR0 table sizing, base alignment, and first-level index width follow N; TTBR1 uses a 16 KB-aligned table and the full VA[31:20] index. N=0 always selects TTBR0. Unsupported TTBCR fields, including EAE and translation-table-walk-disable controls, are rejected as configuration faults. The CPU state exposes SCTLR.M and SCTLR.A definitions; SCTLR.M enables MMU translation, while the legacy mmu_enabled flag remains a compatibility override. SCTLR.A alignment-fault behavior and other SCTLR functions remain unimplemented.


## Milestone 10: SCTLR.A alignment faults

The implemented SCTLR.A control checks alignment for supported word scalar loads/stores and LDM/STM accesses before translation or bus access. Alignment faults enter Data Abort, record the faulting virtual address, and report short-descriptor FSR status 0x1; store faults also set WnR (bit 11). Byte accesses are unaffected. With SCTLR.A clear, the existing physical-bus alignment behavior is unchanged. Halfword/doubleword instructions, unaligned-access emulation, and a complete SCTLR model remain outside this milestone.


## Milestone 11: CP15 system-control register interface

The ARM-state interpreter implements privileged CP15 MRC/MCR transfers for SCTLR (c1,c0,0), TTBR0/TTBR1/TTBCR (c2,c0,op2 0/1/2), and DACR (c3,c0,0). SCTLR writes currently model M and A only and clear the legacy host-side MMU override so guest SCTLR.M controls translation. MRC reads DFSR/IFSR (c5,c0,op2 0/1) and DFAR/IFAR (c6,c0,op2 0/2) from retained MMU fault state; fault registers are read-only in this subset. User-mode CP15 access and unsupported register tuples enter Undefined mode. MRC to r15 updates NZCV only. Cache, TLB maintenance, identification, and other CP15 registers remain unsupported.


## Milestone 12: exception and fault-register integration

CPU-side alignment faults now update DFSR/DFAR or IFSR/IFAR consistently. Failed guest physical-bus accesses are retained as synchronous external-abort status 0x8, with WnR set for data writes; the recorded FAR remains the guest virtual address while the bus fault separately retains the physical bus address. Instruction-fetch alignment and bus failures populate IFSR/IFAR before Prefetch Abort entry. Translation-table-walk failures retain their existing short-descriptor external-walk status values. CP15 reads expose the most recent corresponding fault. This remains a simplified synchronous fault model; asynchronous/external signaling and full ARM fault-status encodings are not modeled.


## Milestone 13: timer and interrupt-controller foundation

Added a programmable 32-bit one-shot virtual timer and a 32-line level-sensitive interrupt controller. Timer MMIO registers expose COUNT, COMPARE, CONTROL (enable and IRQ enable), and write-one-to-clear STATUS. Interrupt-controller MMIO exposes ENABLE, PENDING (write-one-to-set), and ACK (write-one-to-clear). The host scheduler advances the timer with `ddvm_timer_tick`; reaching COMPARE raises its configured IRQ. The host synchronizes the controller output to the CPU with `ddvm_arm32_set_irq_line`. Each CPU step injects an asserted unmasked IRQ before instruction fetch; CPSR.I masks delivery and the existing exception-return path resumes execution. This is a deterministic device foundation, not a cycle-accurate ARM generic timer or GIC: priority, FIQ, and nested-interrupt support are absent.


## Milestone 14: memory-mapped UART console

Added a DDVM-defined 16-byte UART register window. DATA is byte-wide: guest writes call a host transmit callback, and host input is supplied through `ddvm_uart_receive` into a one-byte receive holding register. STATUS reports RX-ready and TX-ready; CONTROL enables the receive interrupt; IRQ_STATUS reports and clears the RX event. Reading DATA consumes the received byte and deasserts that event. Register accesses must be byte-wide. This is a minimal console device ABI, not a full 16550 UART; baud timing, FIFOs, framing, modem control, and transmit interrupts are not modeled.


## Milestone 15: machine integration

Added a unified machine wrapper composing the ARM32 CPU, caller-owned RAM, timer, interrupt controller, and UART. Configuration specifies RAM base/size and independent timer, interrupt-controller, and UART MMIO bases, plus distinct device IRQ lines and the host UART transmit callback. Initialization validates 32-bit address ranges, pairwise region overlap, reset-entry alignment/range, RAM size, and IRQ numbers before mapping. RAM storage remains caller-owned; reset preserves RAM and mappings while resetting CPU and device state. `ddvm_machine_step` synchronizes the enabled/pending interrupt-controller output before executing one CPU step. `ddvm_machine_tick` advances deterministic virtual time and synchronizes IRQ state, while `ddvm_machine_uart_receive` injects host input and synchronizes IRQ state. Tests execute guest ARM instructions that write to the mapped UART and verify timer-to-CPU IRQ delivery and reset behavior. This is a deterministic machine integration layer, not a scheduler or cycle-accurate SoC model.


## Milestone 15: machine integration

Added a unified machine wrapper composing the ARM32 CPU, caller-owned RAM, timer, interrupt controller, and UART. Configuration specifies RAM base/size and independent timer, interrupt-controller, and UART MMIO bases, plus distinct device IRQ lines and the host UART transmit callback. Initialization validates 32-bit address ranges, pairwise region overlap, reset-entry alignment/range, RAM size, and IRQ numbers before mapping. RAM storage remains caller-owned; reset preserves RAM and mappings while resetting CPU and device state. `ddvm_machine_step` synchronizes the enabled/pending interrupt-controller output before executing one CPU step. `ddvm_machine_tick` advances deterministic virtual time and synchronizes IRQ state, while `ddvm_machine_uart_receive` injects host input and synchronizes IRQ state. Tests execute guest ARM instructions that write to the mapped UART and verify timer-to-CPU IRQ delivery and reset behavior. This is a deterministic machine integration layer, not a scheduler or cycle-accurate SoC model.


## Milestone 16: flat ARM32 guest image loading

The machine can load a caller-supplied flat A32 binary into a single mapped RAM region with write and execute permission. The loader validates non-null input, minimum image length, 32-bit size/address bounds, word alignment, entry offset, and complete containment in RAM before copying any bytes. Failed validation leaves guest RAM and the active entry point unchanged. Loading is permitted while the machine is stopped; it records the image range and updates the reset entry but does not implicitly execute it. `ddvm_machine_start` resets CPU/devices and starts at the loaded entry; `ddvm_machine_stop` stops stepping. Machine stepping records the most recently observed SVC, Undefined, IRQ, Prefetch Abort, or Data Abort and its associated guest address. UART output continues through the host transmit callback. This loader accepts raw flat A32 bytes only: it does not parse ELF, relocate sections, load symbols, or validate instruction semantics.


## Milestone 17: ELF32 ARM executable loading

The stopped machine can load a constrained little-endian ELF32 ARM `ET_EXEC` image. The loader validates the ELF identity and version, ARM machine type, fixed ELF/program-header sizes, bounded program-header count and table range, `PT_LOAD` file/memory sizes, file bounds, 32-bit address arithmetic, power-of-two alignment congruence, RAM containment and permissions, non-overlapping load segments, and an aligned entry point inside an executable segment. It requires physical and virtual segment addresses to match because this loader does not relocate or establish guest virtual mappings. Each segment's file bytes are copied and its BSS tail is zero-filled. All segments are validated before guest RAM or the reset entry is changed. This is not a general ELF loader: dynamic linking, relocations, interpreters, symbols, ARM/Thumb interworking metadata, and MMU-based virtual-to-physical loading are unsupported.


## Milestone 18: guest runtime and system-call ABI

The machine implements a synchronous A32 guest ABI using the immediate field of SVC as the system-call number. Arguments use r0-r2 and results use r0. SVC #0 exits with status in r0. SVC #1 writes r2 bytes from guest RAM at r1 to file descriptor 1 or 2 through a host callback; writes are limited to 4096 bytes. SVC #2 reads at most one available byte from the virtual UART into writable guest RAM at r1 when r0 is zero; no available input returns zero. Guest buffers must be in mapped RAM, not MMIO, and this initial ABI requires identity-mapped physical guest addresses (MMU disabled). Handled calls return through saved SVC state using the ARM exception-return mechanism. Unknown calls, guest memory faults, and host output errors stop the guest with distinct reasons. ddvm_machine_run runs until guest exit, fault, host-I/O error, or a caller-supplied finite machine-step limit. The ABI is DDVM-specific, not Linux EABI or POSIX.


## Milestone 19: build and execute a real ARM32 guest ELF

The freestanding guest runtime header provides inline A32 wrappers for `ddvm_write()`, `ddvm_read()`, and `ddvm_exit()`, using DDVM SVC calls 1, 2, and 0. A minimal `_start` guest writes a greeting and exits with status 19. The linker script emits a little-endian ARM32 executable with loadable text and data program headers at guest address 0x1000. CI cross-compiles this ELF with the GNU ARM hard-float-target compiler while selecting ARM state and the soft-float calling convention; no libc or dynamic loader is linked.

The host-side guest runner loads the generated ELF through `ddvm_machine_load_elf32()`, establishes a stack in guest RAM, starts the machine, and verifies the guest-generated output and exit status. This exercises the real ELF loader and interpreter rather than embedding hand-authored instruction words. The read wrapper is available; end-to-end input coverage is a follow-up because this sample guest exercises write and exit. This is a minimal freestanding A32 runtime, not Linux EABI/POSIX or Android APK integration.


## Milestone 20: guest startup and interactive console

Machine reset/start now establishes r13 at the highest mapped RAM end, aligned down to the 8-byte AAPCS boundary. The freestanding guest no longer relies on the host runner to patch the stack pointer. The sample guest is now a small UART-input-driven command shell with `help`, `version`, and `exit`. It reads characters through the DDVM SVC read wrapper, handles line endings and basic backspace, and writes its prompt and responses through the guest write ABI. The host runner injects the command stream through the virtual UART one byte at a time and checks the guest's actual output and clean exit. The UART input ABI still returns at most one byte per SVC; the guest loops to assemble a line. This remains a minimal single-task console, not a terminal emulator, shell with filesystem/process support, or Android UI.


## Milestone 21: persistent sector-based guest storage foundation

Added an optional host-backed virtual block device with fixed 512-byte sectors. The host supplies and owns the backing byte buffer; it must remain valid for the lifetime of the DDVM machine. The device exposes bounded multi-sector read/write operations and rejects null buffers, zero-sector requests, invalid geometry, and ranges extending past the device. Machine configuration can attach one backing store, and machine reset leaves its bytes unchanged. Tests cover read/write round trips, invalid sector ranges, invalid geometry, machine attachment, and persistence across reset. This milestone provides the storage primitive only: it does not yet expose disk access to guest code, implement a filesystem, format media, or connect Android/USB storage.


## Milestone 22: guest-facing block I/O

The guest ABI provides SVC #3 for block reads and SVC #4 for block writes. Both calls take the first 512-byte sector in r0, a guest RAM buffer address in r1, and a sector count in r2; success returns the transferred byte count and invalid requests return -1. Transfers are limited to eight sectors (4096 bytes) per call. The host validates the complete guest RAM range and sector range before accessing the caller-owned backing store; the host pointer is never exposed to guest code. The guest runtime exposes `ddvm_disk_read()` and `ddvm_disk_write()`.

The real ARM32 guest test writes a patterned sector, reads it back, checks invalid sector/count/address requests, exits, restarts the guest through machine reset, and verifies that the sector contents persist. This is a DDVM-specific block ABI, not a filesystem, partition parser, USB integration, or media formatter. Guest block calls currently use physical guest RAM addresses and do not translate buffers through the guest MMU.

 
## Milestone 23: read-only ext2 filesystem foundation

Added a separate host-side ext2 reader over the existing caller-owned block device. Mounting validates the superblock, supported 1/2/4 KiB block sizes, inode and block counts, group geometry, backing-volume bounds, inode size, and filesystem feature flags. Journaling and unsupported incompatible or read-only-compatible features are rejected; no filesystem metadata is modified. Group descriptors are read through bounded filesystem-block access and their bitmap and inode-table references are checked against the volume. Tests use a synthetic ext2 image and cover valid mounting, descriptor and block reads, bad magic, unsupported features, invalid geometry, short buffers, and volumes larger than the backing device.

This is not yet inode lookup, directory traversal, path resolution, or guest-visible file access; those are reserved for M24.


## Milestone 24: read-only ext2 inode, path and guest file access

The ext2 reader resolves inode numbers, traverses directory entries, resolves absolute and root-relative paths (including `.` and `..`), and reads regular-file data through direct and indirect block pointers. Sparse file blocks are returned as zeroes. File reads support offsets, bounded lengths and EOF. The machine attempts a read-only ext2 mount over its existing virtual block device; a non-ext2 disk remains usable for raw block I/O.

The guest ABI adds SVC #5: r0 points to a NUL-terminated guest path (maximum 255 bytes plus terminator), r1 is a writable guest RAM destination, r2 is the file offset, and r3 is the maximum byte count (at most 4096). Success returns bytes read in r0, including zero at EOF; invalid paths, unmounted filesystems, invalid buffers and unsupported file types return -1. The syscall does not write filesystem metadata or expose host pointers. The guest console's `file` command reads `/docs/hello.txt` from the synthetic ext2 disk used by the integration runner.


## Milestone 25: validation against real ext2 images

The host test suite now also mounts filesystem images produced by `mke2fs`, rather than relying only on synthetic byte fixtures. CI creates clean ext2 images with 1, 2 and 4 KiB blocks, populates nested directories and a 60,000-byte file using `debugfs`, then checks mount geometry, multi-group traversal where applicable, nested path lookup, file contents, reads crossing filesystem-block boundaries, EOF, missing paths, and rejection of directory-as-file reads. A checksum before and after the complete read test verifies that mounting and reading leave every image byte unchanged.

Run `make real-ext2-test` on a Linux/Termux environment that has `mke2fs` and `debugfs` installed. The test creates temporary images under the system temporary directory; the script leaves them in place for inspection; it does not format or access host disks or USB devices. This remains a read-only ext2 implementation, not ext3 journal replay, ext4, filesystem repair, or write support.


## Milestone 26: read-only MBR partition discovery

Added a bounded primary-MBR parser that validates the signature, boot indicators, partition ranges, duplicate Linux entries, and overlaps before selecting a single Linux-type (0x83) partition. DDVM first attempts the existing whole-device ext2 mount, then creates a zero-copy bounded block-device view over the discovered Linux partition and attempts ext2 there. Raw block I/O continues to address the complete disk. The parser rejects protective GPT and extended-partition layouts rather than guessing; GPT and logical-partition traversal remain future work. Tests cover valid selection and malformed signatures, out-of-range entries, overlaps, duplicate Linux partitions, and protective GPT entries. All parsing and mounting are read-only.


## Milestone 27: read-only GPT partition discovery

Partition discovery now supports a primary GPT in addition to MBR. The GPT reader validates the EFI PART signature, revision, header size and CRC, bounded entry-array geometry and CRC, entry size/count limits, usable-LBA bounds, nonzero unique partition GUIDs, and non-overlapping partition extents. It selects exactly one Linux filesystem partition using the standard Linux filesystem type GUID. DDVM attempts whole-device ext2 first, then the existing MBR Linux partition path, then GPT. GPT backup-header recovery, alternate entry sizes, more than 128 entries, and GPT writes are intentionally unsupported. All disk access remains read-only.


## Milestone 28: guest filesystem navigation

The guest console adds `ls` for listing the root directory and `stat` for displaying a metadata-validation result for `/docs/hello.txt`. New DDVM SVC calls provide bounded directory listing and file metadata without exposing host pointers: SVC #6 takes a guest path in r0, writable output buffer in r1, and capacity in r2, returning newline-delimited entry names; SVC #7 takes a guest path in r0 and a writable 20-byte result buffer in r1, returning five little-endian 32-bit fields (inode number, mode, size, link count, and 512-byte block count). Both calls require a mounted ext2 filesystem, NUL-terminated guest paths within 256 bytes, and guest RAM buffers. Directory traversal and metadata access are read-only. Tests exercise root listing, nested file metadata, and the guest shell commands. The ABI remains DDVM-specific; permissions display, sorting, mutation, and ext3/ext4 are not included.


## Milestone 29: guest filesystem path arguments

The guest shell accepts optional paths for `ls` and `stat`. The default targets remain the current directory and the existing default file behavior, while explicit nested and absolute paths are resolved by the ext2 path layer. Integration tests cover nested directories, files, missing paths, and metadata.


## Milestone 30: guest working-directory navigation

The guest shell maintains a working directory and implements `pwd` and `cd [path]`. Relative paths for `cd`, `ls`, and `stat` are normalized against that directory, including lexical `.` and `..` handling. A failed directory change leaves the working directory unchanged. Integration tests exercise navigation, relative listing and metadata, root traversal, and failed changes.


## Milestone 31: streamed guest file display

The guest shell adds `cat <path>`. It resolves relative paths against the current working directory and accepts absolute paths. File contents are fetched through the existing read-only SVC #5 in eight-byte chunks and written to the console as they arrive, so file size is not limited by a whole-file guest buffer. A zero-byte read ends the stream; invalid paths, directories, and failed output are reported as errors. Integration tests exercise relative and absolute paths, multi-chunk output, and rejection of a directory and a missing file. No filesystem metadata is modified.


## Milestone 32: read-only ext2 symbolic-link resolution

The ext2 inode reader recognizes symbolic-link inodes, including fast links stored inline in the inode and slower links stored in data blocks. Path lookup follows relative links from their containing directory and absolute links from the filesystem root, including links in intermediate path components. Resolution is bounded to 16 link traversals and rejects empty, oversized, malformed, or cyclic link chains. File reads remain read-only. Tests cover relative and absolute fast links.


## Milestone 33: ext2 symbolic-link edge-case validation

Expanded the synthetic ext2 fixtures to validate fast and data-block-backed symbolic links, relative and absolute targets, chained links, and a directory symlink used as an intermediate path component. Negative tests cover a two-link cycle, an empty target, and a target containing an embedded NUL byte. These tests exercise lookup and file reads while preserving the read-only filesystem contract; link traversal remains bounded. No filesystem mutation or symlink creation is implemented.


## Milestone 34: ext2 directory-entry validation and malformed-directory handling

Path lookup and directory listing now share strict ext2 directory-entry validation. Each directory must have a nonzero size made of complete filesystem blocks, and every referenced directory block must be allocated and readable. Records must be at least eight bytes, four-byte aligned, contained within the current block, and large enough for their name. Live entries must reference an existing inode, have a nonempty name, use a supported file-type value, and contain neither NUL nor slash in the name. Lookup validates the entire directory before returning a match, so malformed trailing entries cannot be hidden by an earlier successful match. Listing applies the same checks and retains bounded output handling. Tests cover valid root/nested listings and malformed record lengths, names, file types, inode references, and directory sizes. The filesystem remains read-only.


## Milestone 35: ext2 directory-entry and inode consistency

Every live directory entry is now checked against its referenced inode. Stale or unsupported inode references are rejected, and nonzero ext2 directory-entry file types must agree with the inode mode. The ext2 unknown file type value (zero) remains accepted when the referenced inode is valid. Both path lookup and directory listing use this shared validation. Tests cover directory/file type mismatches, unknown-type compatibility, and references to unused inodes. Filesystem access remains read-only.


## Milestone 36: ext2 block-group metadata consistency

Group descriptors are now validated against their own block-group boundaries, not merely the overall volume. Block and inode bitmaps must be distinct, lie within the owning group, and not overlap the complete inode-table extent. The inode-table extent is calculated with 64-bit arithmetic from the actual inode count in each group and must fit entirely inside that group. Corrupt descriptors with duplicate bitmap pointers, an inode table extending beyond its group, or a bitmap overlapping the inode table are rejected at mount/read-group time. The reader remains read-only; allocation-bitmap verification of individual file data blocks is not yet implemented.


## Milestone 37: ext2 inode-allocation integrity

The inode reader now checks the owning block group's inode bitmap before exposing an inode. An inode whose allocation bit is clear is rejected, preventing stale inode-table contents from being accepted as a live file or directory. Directory lookup and listing inherit this check through shared inode validation. Synthetic fixtures mark their live inodes allocated, and regression tests clear a referenced inode's bit and verify that direct inode reads, path lookup, and directory listing reject it. This remains read-only; inode allocation and filesystem mutation are not implemented.


## Milestone 38: ext2 inode lifetime metadata validation

The inode reader now rejects records with a zero link count or a nonzero deletion-time field before exposing inode metadata. These values indicate an unlinked or deleted inode and must not be treated as a live file, directory, or symbolic link by this offline read-only reader. Because directory-entry validation resolves each referenced inode, path lookup and directory listing also reject entries that point to such stale inode records. Regression tests independently corrupt the link count and deletion-time field and verify rejection by direct inode reads, nested path lookup, and directory listing. No inode or filesystem metadata is modified.


## Milestone 39: ext2 data-block allocation integrity

Every non-sparse data block returned by inode block mapping is now checked against the block bitmap of its owning block group before file contents or directory entries are read. The group and bitmap bit are derived with bounded arithmetic and validated against the actual final-group extent. A reference to a free or out-of-group data block is rejected, including directory blocks and file data blocks. Synthetic fixtures now mark their used filesystem blocks allocated; regression tests clear a regular-file data block bit and a directory data block bit and verify that reads and path traversal fail. This validates mapped data blocks; validation of indirect-pointer metadata blocks is a separate follow-up. The filesystem remains read-only.


## Milestone 40: ext2 indirect-pointer block allocation integrity

Single-, double-, and triple-indirect pointer blocks are now checked against their owning block-group allocation bitmap before they are read. Every level of an indirect tree must reference an allocated in-range metadata block; sparse zero pointers remain valid. Regression tests exercise a single-indirect file read and independently clear the pointer-block and referenced data-block allocation bits, verifying that both corrupt references are rejected. This complements M39 data-block validation; the reader remains read-only.


## Milestone 41: ext2 inode block-pointer integrity

The inode reader now validates every nonzero direct and indirect root pointer stored in an inode before exposing it. Pointers must be within the filesystem and marked allocated in their owning block group's bitmap, including nonzero direct pointers beyond the current EOF. Sparse zero pointers remain valid. Fast symbolic links are explicitly exempt because their inline target bytes occupy the i_block area and are not block addresses. Regression tests cover an unallocated out-of-EOF direct pointer and an out-of-range pointer, and verify that inode reads and file access reject them. Deeper indirect-tree entries remain validated when traversed. The filesystem remains read-only.

## Milestone 42: ext2 complete indirect-tree integrity

Inode validation now walks every nonzero entry in each single-, double-, and triple-indirect pointer tree, not only entries needed by the current file read. Every referenced data or child-pointer block must be in range and allocated in its owning block group's bitmap, including pointers beyond EOF and otherwise-unused branches. Traversal is bounded by the filesystem block count to reject pathological pointer graphs without unbounded recursion; sparse zero pointers remain valid. Tests corrupt unused single-indirect data entries and unused double-indirect child entries, and confirm valid sparse trees still mount and read. The filesystem remains read-only.

## Milestone 43: ext2 inode block-accounting integrity

Inode validation now checks that i_blocks is aligned to the filesystem's 512-byte sector units and does not under-report the blocks referenced by the inode. Accounting includes direct data blocks, all levels of indirect pointer metadata and data blocks, and an allocated external extended-attribute block when present. Sparse pointers contribute no blocks, and fast symlinks retain their inline-data exception. The check deliberately permits additional reported sectors so supported filesystem extensions or reserved accounting are not rejected solely for an over-count. Regression tests cover missing direct-block accounting, sector misalignment, missing indirect metadata/data accounting, sparse files, and fast symlinks. The filesystem remains read-only.

## Milestone 44: ext2 indirect-pointer cycle and alias detection

Indirect-tree validation tracks active pointer-block ancestry and rejects child pointers that refer back to an ancestor, preventing self-referential and multi-level pointer cycles. Inode validation also rejects duplicate indirect roots, direct-data/indirect-root aliases, and external extended-attribute blocks that alias an inode data or pointer root. Traversal remains bounded by filesystem block count, sparse zero pointers remain valid, and on-disk data is never modified. Regression tests cover a double-indirect self-cycle and a direct/indirect root alias.


## Milestone 45: ext2 directory topology validation

Directory-entry validation now checks special `.` and `..` relationships while scanning directories. A `.` entry must reference the directory being scanned; `..` must reference a directory, and the root directory's parent entry must point back to the root inode. These checks are shared by path lookup and directory listing. Regression tests cover valid nested entries, incorrect self references, an invalid root-parent reference, and special entries that point to regular files. Filesystem access remains read-only.


## Milestone 46: ext2 mandatory directory-entry validation

Directory scans now require exactly one live `.` entry and exactly one live `..` entry. Missing or duplicate special entries cause both path lookup and directory listing to fail, while deleted entries (inode zero) do not count. The checks run across the complete directory scan and preserve the read-only filesystem contract. Regression tests cover missing `.` and `..` entries and a duplicate live `.` entry.


## Milestone 47: ext2 duplicate directory-name detection

Directory scans now reject duplicate live names within the same directory. The check is applied during both path lookup and directory listing, including entries later in the directory so an earlier match cannot hide an ambiguous name. Deleted entries (inode zero) do not participate. Regression tests cover duplicate names in the root and a nested directory. Filesystem access remains read-only.


## Milestone 48: ext2 directory special-entry ordering

Directory validation requires the first record in the first directory block to be `.` and the immediately following record to be `..`. This enforces the ext2 directory layout convention in both path lookup and directory listing, in addition to uniqueness and inode-target checks. Regression tests swap the two leading names in root and nested directories and verify both lookup and listing reject them. Filesystem access remains read-only.


## Milestone 49: legacy ext2 directory-entry format compatibility

Directory parsing now follows the superblock's FILETYPE incompat feature flag. Filesystems with FILETYPE enabled use the one-byte name length and file-type fields; older ext2 filesystems without it use the original 16-bit name-length field and have no directory-entry file type. Legacy names longer than 255 bytes are rejected safely. Synthetic fixtures explicitly advertise FILETYPE when using typed entries, and regression tests verify valid legacy root/nested lookup and listing plus rejection of malformed 16-bit name lengths. Filesystem access remains read-only.


## Milestone 50: reject unsupported ext2 indexed directories

The mount-time read-only-compatible feature mask now excludes the ext2 directory-index (HTree) feature. This reader scans conventional linear directory blocks and does not implement HTree root/node parsing; accepting an indexed filesystem could misinterpret index metadata as ordinary directory entries. Mount therefore rejects filesystems advertising DIR_INDEX rather than exposing potentially misleading directory contents. Sparse-super and large-file feature flags remain accepted, while per-inode high-size validation remains in force. Regression tests cover supported read-only-compatible flags, DIR_INDEX rejection, and a mixed supported/unsupported feature set. The filesystem remains read-only.


## Milestone 51: ext2 group descriptor accounting validation

Mount now requires the block-group and inode-group geometries to agree, validates every group descriptor rather than only group zero, bounds each group's free-block and free-inode counters by its actual capacity, and ensures its used-directory count does not exceed allocated inodes. The sum of group free counters must match the superblock totals. Regression tests cover over-capacity counters, impossible used-directory counts, and superblock/group counter mismatches. The filesystem remains read-only.

## Milestone 52: ext2 group metadata allocation integrity

Mount now verifies the block-allocation bitmap for every group descriptor. Each group's block bitmap, inode bitmap, and every block occupied by its inode table must be marked allocated in that group's bitmap. Existing descriptor geometry checks ensure these metadata regions remain within their owning group and do not overlap one another. Regression tests verify valid metadata allocation and reject a bitmap that marks any of these metadata blocks free. The filesystem remains read-only.

## Milestone 53: ext2 block and inode bitmap padding validation

Mount now validates the unused tail bits in every block-group allocation bitmap. Bits beyond the actual block or inode count in a group's final partial range must be set, as required for ext2 bitmap padding; otherwise the filesystem could expose out-of-range blocks or inodes as allocatable. Regression tests reject independently cleared block-bitmap and inode-bitmap padding bits, and synthetic fixtures mark their reserved padding correctly. The filesystem remains read-only.


## Milestone 54: ext2 reserved-block and primary metadata integrity

Mount now verifies that the superblock's reserved-block count cannot exceed the filesystem's usable block capacity (`block_count - first_data_block`); reserved blocks remain part of ext2's free-block pool and are not incorrectly treated as already allocated. It also checks the group-zero block bitmap for the primary superblock block and every block occupied by the primary group-descriptor table, rejecting images that mark either metadata region free. Synthetic ext2 fixtures now mark these primary metadata blocks allocated. Regression tests cover the maximum usable-capacity boundary for the reserved-block count, an impossible count, and independently cleared superblock and descriptor-table allocation bits. The reader remains strictly read-only; backup-superblock placement and reserved-GDT layouts are not inferred or modified.


## Milestone 55: ext2 backup-superblock and sparse-super metadata integrity

Mount now determines which block groups must contain backup superblock and group-descriptor metadata. Without SPARSE_SUPER, every group is checked; with SPARSE_SUPER, only group 0, group 1, and groups whose numbers are powers of 3, 5, or 7 are checked. For each required group, the block bitmap must mark the backup-superblock block and the complete backup group-descriptor-table extent allocated. The same generalized validation covers the primary metadata in group 0. Multi-group fixtures exercise sparse and non-sparse layouts, missing backup-superblock allocation, missing backup descriptor-table allocation, and groups correctly omitted by sparse-super rules. The reader does not write or repair backup copies.


## Milestone 56: ext2 reserved-GDT and resize-inode metadata safety

Mount now reads the superblock's reserved-GDT block count and explicitly rejects any nonzero value. It also rejects the RESIZE_INODE compatible feature flag. The resize-inode format uses inode 7 and reserved descriptor blocks to describe online-resize metadata; this read-only implementation does not parse or validate that pointer structure, so accepting it would risk silently overlooking filesystem metadata. Ordinary ext2 images with a zero reserved-GDT count and without RESIZE_INODE continue to mount. Regression tests cover the valid baseline, the feature flag, a nonzero reserved-GDT count without the flag, and the maximum encoded count. No filesystem data is modified.


## Milestone 57: ext2 feature-flag namespace correctness

Corrected the DIR_INDEX feature check to use its ext2-defined COMPAT feature word and bit (0x20), rather than treating 0x04 in the RO_COMPAT word as DIR_INDEX. Since DDVM currently supports linear directory traversal only, a filesystem advertising DIR_INDEX is rejected at mount. Tests now cover DIR_INDEX alone, DIR_INDEX combined with SPARSE_SUPER, continued acceptance of supported SPARSE_SUPER/LARGE_FILE flags, and independent rejection of an unknown RO_COMPAT bit. Existing JOURNAL and RESIZE_INODE rejection remains unchanged. This closes a feature-flag classification gap without expanding the supported filesystem formats.


## Milestone 58: ext2 clean-state and error-policy validation

Mount now requires the ext2 superblock state to be exactly VALID_FS (clean). Filesystems marked with errors or an unknown state are rejected because DDVM does not run journal recovery or filesystem repair before reading metadata. The superblock error-handling policy is also validated against the three ext2-defined values: continue, remount read-only, and panic. Synthetic host and guest fixtures now declare a clean filesystem and a valid error policy. Regression tests cover clean-state acceptance, dirty/unknown state rejection, acceptance of all defined error policies, and rejection of zero or out-of-range policies. The reader remains strictly read-only.


## Milestone 59: ext2 reserved-inode boundary validation

Mount validates the superblock's first non-reserved inode number. Dynamic-revision filesystems must place it between ext2's reserved inode range (starting at inode 11) and the filesystem's inode count. Revision-zero filesystems use the ext2 default of inode 11. Regression tests cover the valid lower and upper bounds and reject values below the reserved range, zero, and values beyond the inode table. This prevents malformed superblock metadata from redefining reserved inode numbering outside the filesystem's valid range.


## Milestone 60: primary ext2 superblock group-number validation

Mount now validates the primary superblock's `s_block_group_nr` field and requires it to identify block group zero. This field is nonzero in backup superblock copies, but DDVM reads the primary superblock at its canonical location; accepting a backup-copy group number there would mean the primary metadata is internally inconsistent. Regression tests accept zero and reject nonzero and maximum encoded group numbers. The filesystem remains read-only.


## Milestone 61: ext2 fragment-geometry validation

Mount now requires the ext2 fragment-size logarithm to equal the block-size logarithm and the fragments-per-group count to equal blocks-per-group. DDVM supports block-sized fragments only; mismatched fragment geometry is rejected instead of being silently interpreted as ordinary block geometry. Synthetic fixtures encode matching geometry for 1 KiB, 2 KiB, and 4 KiB filesystems. Regression tests reject smaller, oversized, and otherwise mismatched fragment settings. Filesystem access remains strictly read-only.


## Milestone 62: partition-aware ext2 machine-mount regression coverage

Added an end-to-end machine-storage test for the existing automatic filesystem discovery path. It verifies direct ext2 mounting from an unpartitioned block device, ext2 mounting from a primary MBR Linux partition, and ext2 mounting from a GPT Linux filesystem partition after the protective MBR is encountered. Each partition case checks the bounded partition-device geometry, confirms that the mounted filesystem references the partition view rather than the whole disk, and reads a known block from within the partition. This locks down the read-only storage discovery path without changing partition parsing, writing disk metadata, or formatting media.


## Milestone 63: GPT partition-entry integrity regression coverage

Expanded the GPT parser regression suite to exercise the existing table-integrity rules for duplicated unique partition GUIDs, multiple Linux filesystem entries, overlapping partition extents across different partition types, and nonzero data in an unused entry. Each malformed-table case recomputes the entry-array and header CRCs so rejection specifically exercises semantic validation rather than merely failing a checksum. The parser implementation and on-disk data remain unchanged.

## Milestone 64: GPT header-integrity regression coverage

Expanded partition-parser tests to cover GPT primary-header invariants independently of CRC failure. The suite now rejects unsupported revision and header-size values, a nonzero reserved field, incorrect current/backup LBA values, invalid usable-LBA ranges, a zero disk GUID, partition-entry arrays outside the permitted metadata area, empty or oversized entry counts, and unsupported entry sizes. The test recomputes the header CRC for structurally sized headers; invalid header sizes are rejected by the parser's pre-CRC bounds check. The parser and disk-writing behavior are unchanged; all tests use in-memory fixtures.

## Milestone 65: GPT protective-MBR validation

GPT discovery now requires a structurally valid protective MBR before reading the primary GPT header: a valid MBR signature, one non-bootable 0xEE entry beginning at LBA 1 with a sector count matching the disk extent (saturated to the MBR 32-bit limit), and no additional hybrid entries. This deliberately rejects hybrid MBR layouts rather than guessing which partition map is authoritative. Regression tests cover a missing signature, missing protective type, incorrect start/count, bootable protective entry, and hybrid entry. Discovery remains read-only.


## Milestone 66: GPT backup metadata integrity

GPT discovery now validates the backup header and backup partition-entry array in addition to the primary copies. It checks reciprocal header LBAs, matching disk GUID and usable-LBA geometry, matching entry-array geometry and CRC, backup-array placement, and both backup CRCs. Regression tests cover malformed backup-header fields and corrupted backup entries. All tests use in-memory storage; discovery remains read-only.


M66 fixture correction: the machine-storage GPT fixture now includes a mirrored backup entry array and reciprocal backup header, matching the stricter GPT reader.

## Milestone 67: exact GPT primary/backup entry-array agreement

GPT discovery now compares the primary and backup partition-entry arrays byte-for-byte over the defined entry-array length, in addition to checking both array CRCs. This rejects divergent copies even if their CRC fields are made internally consistent. A regression test changes a backup copy, recomputes its CRC and header CRC, and verifies that the mismatch is still rejected.

## Milestone 68: GPT partition-name UTF-16 validation

GPT partition entries now require a well-formed UTF-16LE name. Validation accepts ordinary BMP code units and correctly paired surrogate code units, rejects isolated or malformed surrogates, and requires all code units after the first NUL terminator to be zero. Empty names and names occupying all 36 code units remain valid. Regression tests cover valid BMP and supplementary characters plus malformed surrogate and padding cases; CRCs are refreshed so each rejection exercises name validation. Discovery remains read-only.


## Milestone 69: GPT partition-attribute reserved-bit validation

GPT partition entries now reject nonzero reserved attribute bits 3 through 47. The defined low attribute bits and type-specific high bits 48 through 63 remain accepted. Regression tests exercise each defined low bit, the full low-bit combination, representative type-specific high bits, and reserved bits at the lower, middle, and upper boundaries. CRCs are refreshed for each fixture so the tests reach semantic attribute validation. Discovery remains read-only.


## Milestone 70: GPT header reserved-area integrity

GPT discovery now requires all bytes after each primary or backup header's declared HeaderSize through the end of its logical sector to be zero. The primary and backup headers must also declare the same HeaderSize. CRC-valid regression fixtures verify rejection of nonzero reserved-sector padding in either copy and of a backup copy whose declared size differs from the primary. Header extensions inside the declared size remain covered by the header CRC. Discovery remains read-only.

## Milestone 71: ext2 backup-metadata isolation

Mount now rejects block-group block bitmaps, inode bitmaps, and inode-table extents that overlap the backup superblock or backup group-descriptor table in groups that carry backup metadata. This is checked independently of allocation bits: marking a reserved backup-metadata block allocated cannot make it valid for another metadata structure. Regression tests construct allocated-but-overlapping bitmap and inode-table placements in a sparse-super image and verify mount rejection, while retaining valid layouts. The filesystem remains strictly read-only.

## Milestone 72: ext2 directory link-count integrity

Inode validation now rejects directory inodes whose link count is below two. A directory must account for its own `.` entry and its parent `..` entry; lower values indicate inconsistent inode metadata. The check is applied to root and nested directories whenever they are read. Regression tests cover malformed root and nested directory link counts and retain valid two-link directories. The filesystem remains strictly read-only.


## Milestone 76: ext2 symbolic-link storage integrity

Inode validation now rejects empty symbolic links and rejects long symbolic links (over 60 bytes) that claim no allocated data sectors. This prevents a malformed slow-link inode from being interpreted as a zero-filled target while preserving inline fast links and block-backed slow links. Regression tests cover empty links and a 61-byte link with no block accounting, alongside existing valid fast/slow link traversal. The filesystem remains strictly read-only.

## Milestone 75: ext2 directory data-block completeness

Directory inode validation now verifies that every logical block covered by the directory size resolves to a nonzero, allocated physical block. This check is performed when the inode is read, rather than waiting for a particular path scan, and the logical-block count is bounded by the filesystem block count. Regression tests reject missing root and nested directory data blocks through direct inode reads and path lookup. The filesystem remains strictly read-only.

## Milestone 74: ext2 directory inode size integrity

Directory inode reads now reject zero-length directories and directory sizes that are not exact multiples of the filesystem block size. This invariant is checked before directory traversal, so malformed root and nested directory metadata cannot be exposed through lookup or listing. Regression tests cover valid root and nested directory sizes, a zero-length root directory, and a misaligned nested directory size. The filesystem remains strictly read-only.

## Milestone 73: ext2 inode flag compatibility

Inode reads now validate the ext2 inode flag word before interpreting the classic direct/indirect block map. Known flags that do not alter block mapping remain accepted, including ordinary access/immutability hints, the no-compression hint, and directory synchronization/top-directory hints. Compression-related flags, indexed-directory flags, alternate block-mapping features, and unknown flag bits are rejected rather than being misread as classic block pointers. Regression tests cover accepted file and directory flags plus malformed/unsupported flags through direct inode reads, path lookup, and directory listing. The filesystem remains strictly read-only.


## Milestone 77: ext2 directory link-count consistency

Directory scans now count immediate child directories and require the directory inode link count to equal two plus that count, accounting for the mandatory `.` and `..` links. The invariant is enforced by both path lookup and directory listing, including nested directories. Regression tests cover valid root and nested counts plus independently understated and overstated root and nested counts. Synthetic fixtures now encode the correct root link count when child directories are present. The filesystem remains strictly read-only.


## Milestone 78: ext2 directory parent-reference consistency

When scanning a parent directory, DDVM now verifies that every immediate child directory begins with valid `.` and `..` entries and that the child's `..` entry points back to the directory containing it. This check is shared by path lookup and directory listing, so a nested directory with a structurally valid but incorrect parent reference cannot be exposed. Regression tests retain valid nested traversal/listing and reject a child directory whose parent entry incorrectly points to itself. The filesystem remains strictly read-only.


## Milestone 79: ext2 directory inode uniqueness

A directory inode may appear under only one live non-special name in its parent directory. Directory scans now reject a second entry that references an already-seen child directory inode, while preserving legitimate regular-file hard links. The check is enforced during path lookup and directory listing. Regression coverage constructs two distinct names for the same child directory inode and verifies both operations reject the malformed parent. The filesystem remains strictly read-only.


## Milestone 80: ext2 reserved bad-block inode exclusion

The ext2 bad-blocks inode (inode 1) is reserved filesystem metadata and must never be exposed as an ordinary live directory entry. Directory-entry validation now rejects inode 1 even if its inode bitmap bit and inode contents appear valid. Regression coverage constructs an allocated, otherwise well-formed inode 1 referenced by a root directory entry and verifies both path lookup and directory listing reject the filesystem. The filesystem remains strictly read-only.


## Milestone 81: ext2 duplicate direct-block pointer rejection

Inode validation now rejects repeated nonzero direct data-block pointers within a single inode, including pointers beyond EOF. This prevents a malformed inode from aliasing one physical block at multiple logical offsets even when its `i_blocks` sector count is adjusted to match the repeated references. Regression coverage uses an allocated block referenced by two direct pointers with internally consistent sector accounting and verifies direct inode reads, path lookup, and directory listing reject it. The filesystem remains strictly read-only.


## Milestone 82: ext2 duplicate indirect sibling-pointer rejection

Indirect-block validation now rejects repeated nonzero child pointers within the same pointer block. This covers duplicate data-block references in single-indirect trees and duplicate metadata/data references at deeper levels, while retaining valid sparse entries. Regression coverage creates a single-indirect block with the same allocated data block in two entries and verifies inode validation rejects it even with matching sector accounting. The filesystem remains strictly read-only.


## Milestone 87: ext2 cross-tree indirect metadata alias validation

Cross-tree indirect-pointer validation now rejects a pointer block reused at any level between an inode's single-, double-, or triple-indirect trees, even when the reused block contains no duplicate data pointer. This closes the case where one tree's data-leaf block is reinterpreted as another tree's intermediate metadata block. Regression coverage constructs that cross-level alias and retains a valid control using distinct metadata blocks. The filesystem remains strictly read-only.


## Milestone 88: ext2 external-attribute block alias validation

Inode validation now rejects an external-attribute (ACL) block that aliases any block owned by the inode's single-, double-, or triple-indirect tree, including indirect metadata blocks and leaf data blocks. Previously the ACL pointer was compared only with the inode's direct pointers and top-level indirect roots, allowing a deeper tree block to be double-owned. Regression coverage creates an ACL-to-indirect-data alias and retains a valid control with a distinct allocated ACL block. The filesystem remains strictly read-only.


## Milestone 89: ext2 ACL block cross-inode ownership validation

Inode validation now rejects an external-attribute (ACL) block that is also referenced as direct data or anywhere in another allocated inode's single-, double-, or triple-indirect tree. The ownership scan reads allocated inode records without recursively invoking full inode validation. Unreadable inode metadata fails closed when an ACL ownership check is required. Regression cases cover direct and indirect aliases from a second inode.


## Milestone 90: ext2 ACL block filesystem-metadata exclusion

Inode validation now rejects an external-attribute (ACL) block that aliases filesystem-owned metadata: primary or backup superblock/group-descriptor extents, block or inode bitmaps, or inode-table blocks in any group. Regression tests cover primary descriptor-table and bitmap aliases while retaining a valid allocated data-block control. The filesystem remains read-only.


## Milestone 91: ext2 external-attribute header validation

Inode validation now checks the on-disk ext2 external-attribute block header before accepting an ACL block. The read-only validator requires the ext2 xattr magic, a single reference, exactly one block, and zero reserved header words; shared xattr blocks remain unsupported by this conservative ownership model. Regression tests reject invalid magic, zero/shared reference counts, invalid block counts, and nonzero reserved fields while retaining valid xattr-block controls. The filesystem remains read-only.

## Milestone 92: ext2 external-attribute entry and value integrity

External-attribute block validation now parses the entry list after the 32-byte header and requires a bounded zero terminator. Each entry must have a supported nonzero name index, a nonempty NUL-free name, correctly aligned/padded entry storage, and an in-block value (external value blocks remain unsupported). Nonempty values must be aligned, lie wholly after the entry terminator and within the block, and not overlap another value. Empty values require a zero offset. All four reserved header words are checked; the defined header hash field is accepted rather than incorrectly treated as reserved. Regression tests cover a valid empty list and populated entry, nonzero header hash, invalid index, out-of-range value, nonzero value-block pointer, and reserved-header corruption. The filesystem remains strictly read-only.

## Milestone 93: ext2 duplicate extended-attribute rejection

External-attribute block parsing now rejects duplicate keys: two entries may not repeat the same name bytes under the same name-index namespace. The check is bounded by the existing 256-entry parser limit and compares only previously validated name ranges. Distinct names remain valid. Regression coverage accepts two distinct attributes and rejects a repeated (name index, name) pair. Filesystem access remains strictly read-only.

## Milestone 95: ext2 POSIX ACL extended-attribute names

The extended-attribute parser now accepts zero-length names only for the POSIX access-ACL and default-ACL namespaces (name indexes 2 and 3), matching ext2's namespace encoding. Empty names remain invalid for ordinary namespaces, and duplicate empty ACL keys within the same namespace are rejected. Regression coverage exercises valid access/default ACL keys, invalid empty user names, and duplicate ACL keys. Filesystem access remains strictly read-only.

## Milestone 94: ext2 extended-attribute value-range edge cases

Expanded external-attribute regression coverage for canonical zero-length values (zero offset), rejection of zero-length entries with misleading nonzero offsets, value ranges that intrude into the entry list, adjacent non-overlapping values, and partially overlapping values across separate entries. These tests exercise the existing bounded range checks through inode loading; no filesystem writes are introduced.


## Milestone 96: ext2 POSIX ACL value validation

The external-attribute parser now validates values in the POSIX access-ACL and default-ACL namespaces. ACL values must carry ext2 ACL version 1 and contain a complete sequence of supported short entries (user-object, group-object, mask, other) or ID-bearing named-user/named-group entries. Permission bits outside the three defined rwx bits, unknown entry tags, and truncated ID-bearing entries are rejected. ACL entries with zero-length values are rejected; other extended-attribute namespaces remain opaque and retain the existing generic value-range checks. Regression coverage includes valid empty ACL lists, unsupported versions, unknown tags, truncated named entries, and zero-length ACL values. Filesystem access remains strictly read-only.


## Milestone 97: ext2 POSIX ACL entry ordering and uniqueness

POSIX ACL value validation now enforces canonical user-object, named-user, group-object, named-group, mask, and other ordering. Singleton entry tags cannot repeat, named user and group IDs must be strictly increasing, and later entry classes require their preceding base-object entries. Regression coverage rejects out-of-order base entries, duplicate singleton entries, and non-increasing named-user IDs. Existing permission-bit, tag, version, and record-length checks remain in force; filesystem access remains strictly read-only.


## Milestone 98: ext2 POSIX ACL mandatory entries

ACL values must contain the mandatory user-object, group-object, and other entries. If any named-user or named-group entries are present, a mask entry is also mandatory. The canonical ordering and strictly increasing named IDs from M97 remain enforced. Tests cover a valid minimal ACL, a valid named-user ACL with a mask, a missing mandatory other entry, and a missing mask for named entries. Filesystem access remains read-only.


## Milestone 99: ext2 default ACL inode compatibility

Default POSIX ACL xattrs (namespace index 3) are accepted only on directory inodes. Access ACLs remain valid on regular files and directories. Regression coverage rejects a structurally valid default ACL on a regular file and accepts it on a directory. The filesystem remains read-only.


## Milestone 100: ext2 POSIX ACL inode-type compatibility

POSIX access ACL extended attributes are accepted only on regular files and directories; symbolic links are rejected. Default ACLs remain directory-only. The inode type is passed into xattr validation so namespace compatibility is checked before accepting ACL values. Regression coverage verifies access ACL acceptance on regular files and directories, default ACL acceptance on directories, and rejection of both ACL namespaces on symbolic links, alongside the existing default-ACL regular-file rejection. Filesystem access remains strictly read-only.


## E1: ext2 bitmap and inode accounting

Filesystem mounting now derives each block group's free-block and free-inode totals directly from the valid bitmap bits and requires exact agreement with the group descriptor and superblock counters. Reserved inode numbers below `s_first_ino` must be marked allocated. The group descriptor's used-directory count is checked against the inode types of allocated inodes in that group. Regression fixtures now initialize reserved inode bits and derive their accounting fields from the fixture bitmaps and inode tables. The filesystem remains strictly read-only.


## E2: ext2 file-size and block-map boundaries

Inode validation now rejects nonzero direct or indirect block pointers whose logical block ranges begin at or beyond the file's declared end. The check uses 64-bit logical-block arithmetic and applies at the direct-to-single, single-to-double, and double-to-triple boundaries while preserving sparse holes inside the file. Regression coverage rejects stale direct pointers and indirect roots beyond EOF, and accepts a valid first single-indirect data block. The filesystem remains strictly read-only.


## E3: ext2 path traversal correctness

Path lookup now rejects empty pathnames, requires the current inode to be a directory before processing `.` components, and enforces directory semantics for trailing slashes. The trailing-slash requirement is preserved when symbolic links are expanded, including a trailing slash in the symlink target. Repeated separators and `.`/`..` navigation from directories remain supported. Regression coverage includes root and parent traversal, repeated separators, empty paths, regular-file `.`/`..` misuse, and trailing slashes on files and file symlinks. The filesystem remains strictly read-only.

## E4: ext2 shared extended-attribute block compatibility

External-attribute blocks now accept valid shared-reference counts (1 through 1024) when the header count exactly matches the number of allocated inodes that reference the block. Ownership scanning continues to reject unreadable inode metadata and any collision between the xattr block and another inode's direct or indirect data tree. Existing single-owner, header, entry, value, ACL namespace, and inode-type checks remain enforced. Regression coverage accepts a correctly shared block, rejects under- and over-counted references, and rejects a shared xattr block aliased as another inode's data. The filesystem remains strictly read-only.


## E5: ext2 feature-mask compatibility

Mount validation now has a dedicated feature-mask regression matrix. It confirms that the supported extended-attribute COMPAT bit and unknown COMPAT bits remain mountable, while known unsupported journal, resize-inode, and directory-index features are rejected. The FILETYPE INCOMPAT bit is accepted and unknown INCOMPAT bits are rejected. The SPARSE_SUPER and LARGE_FILE RO_COMPAT bits are accepted in every supported combination, while unknown RO_COMPAT bits are rejected. The matrix also checks combinations of supported and unsupported bits and verifies failed mounts leave the filesystem unmounted. Existing mount policy is retained; the filesystem remains strictly read-only.

## E6: real ext2 image acceptance

The CI acceptance target creates genuine ext2 filesystem images with `mke2fs` using 1 KiB, 2 KiB, and 4 KiB blocks, with enough groups to exercise multi-group metadata layouts where applicable. Each image contains nested directories and a 60,000-byte file. Before DDVM reads it, `e2fsck -fn` independently checks the image without modifying it. DDVM then mounts the image and verifies group descriptors, nested lookup, every payload byte, a read spanning the direct-to-single-indirect boundary, EOF behavior, missing-path rejection, and directory-read rejection. A before/after checksum proves the image remains unchanged. The CI workflow runs this target together with the ARM32 guest and core tests. E6 passes only when all three block-size images pass both the independent filesystem check and DDVM read-only acceptance.


## W1: bounded writes to existing regular files

The ext2 layer supports in-place data overwrites for an existing regular file when the
entire requested byte range is already inside the file and every touched logical block
maps to an allocated physical block. The operation preflights the complete range before
writing, preserves bytes outside the requested range with block read-modify-write, and
does not alter inode size, directory entries, allocation bitmaps, or filesystem counters.
Directories, symlinks, sparse holes, out-of-range writes, and invalid mappings are rejected.
The initial implementation is exercised only against caller-owned memory-backed block
devices in tests; it does not enable physical-device formatting or host-storage writes.


## W2: create regular files in existing directories

The ext2 layer can create a regular file with initial contents in an existing
single-group filesystem when the parent directory occupies exactly one data block
and already contains a reusable deleted entry or sufficient record slack. The
initial implementation allocates one inode and, for nonempty files, one data block;
it updates both bitmaps and the group/superblock free counters. Files are limited
to one filesystem block. Duplicate names, unsupported directory layouts, exhausted
allocation, and requests outside these bounds are rejected. Directory growth,
multi-group allocation, indirect file data, and physical-device storage are not
supported by this milestone. CI validates memory-backed synthetic cases and
independent e2fsck -fn checks before and after creation on real 1/2/4 KiB images.


## W3: grow full single-block directories

The ext2 writer can now extend a full one-block directory to exactly two direct
data blocks when no deleted-entry space or record slack can hold the new name.
It allocates a second directory block, adds the new entry there, and updates the
parent inode size, direct block map, sector count, block bitmap, and free-block
counters. Existing directory contents remain in place. The operation remains
limited to single-group filesystems, one-block parent directories, and one-block
regular-file contents; directories already larger than one block, indirect
directory blocks, multi-group allocation, and physical-device writes are rejected.
Real 1/2/4 KiB image tests fill a directory with long names, trigger growth, verify
the new path and inode accounting, and run e2fsck before and after the write.


## W4: multi-group inode and block allocation

Regular-file creation and directory growth now locate free inodes and data blocks
using each block group's own inode/block bitmap and inode table. The parent
directory inode is updated through its owning group's inode table; the new file
inode is written through the selected inode group's table. Each affected group
descriptor receives its own free-inode or free-block counter update, while the
superblock totals are decremented once for the complete operation. Group-relative
bitmap indexes and physical block numbers are kept distinct.

The operation retains the W2/W3 limits: one-block parent directories, at most
one block of initial file contents, and growth from one to two direct directory
blocks. Multi-group real-image tests use four block groups and constrained inode
groups to force inode allocation beyond group zero. The block allocator prefers
the selected inode's group and wraps through other groups when needed; tests verify
both inode and data-block allocation in a nonzero group. 1/2/4 KiB tests run e2fsck
before and after both file creation and directory growth. Physical-device writes,
directory growth beyond two blocks, and indirect file allocation remain unsupported.


## W5: rename and move regular files and directories

The ext2 writer supports same-filesystem rename and move operations for regular
files and directories. The source inode and file data blocks are preserved.
Directory moves update the moved directory's `..` entry and decrement/increment
the old/new parent link counts. Existing destination names, unsupported inode
types, missing paths, malformed directory layouts, and moves into the source
directory or one of its descendants are rejected. The initial implementation
accepts parent directories with one or two direct data blocks and does not grow
directories; a destination must have a reusable deleted entry or sufficient
record slack. It does not overwrite existing targets, delete files, or provide
multi-block transaction guarantees if the underlying block device fails during
commit. Real 1/2/4 KiB ext2 image tests verify file data and inode identity,
same-parent rename, cross-parent move, directory move, parent traversal,
cycle rejection, existing-target rejection, and e2fsck before/after.


## W6: delete regular files and empty directories

The ext2 writer supports deletion of single-link regular files with at most twelve
direct data blocks and empty directories with one or two direct data blocks.
Deletion removes the live parent-directory entry, clears the inode record and
inode-bitmap bit, frees owned data blocks, and updates the affected group and
superblock free counters. Empty-directory deletion also decrements the parent
link count and the owning group's used-directory count. The root inode, hard-linked
files, symlinks, non-empty directories, external-attribute blocks, indirect block
trees, sparse files, and unsupported layouts are rejected. All metadata and bitmap
inputs are preflighted before the first write; a device write failure during the
multi-block commit is not journaled or rolled back. Real 1/2/4 KiB ext2 images
exercise file and empty-directory deletion with independent e2fsck checks before
and after.


## V1: ARM register-controlled data-processing shifts

The A32 interpreter now implements register-controlled LSL, LSR, ASR, and ROR
operands for data-processing instructions. The shift amount is taken from the
low eight bits of Rs, including architectural zero, 32, greater-than-32, and
rotate-multiple-of-32 behavior. Shifter carry is preserved for a zero shift and
updated according to ARM rules for each nonzero shift. Reserved encodings and
PC use in the shift-register operands enter the Undefined Instruction exception.
Tests cover boundary amounts, result values, carry behavior, and reserved forms.


## V2: MMU and exception handling validation

The standalone MMU-to-CPU fault helper now updates the architectural CP15 fault-register pair as well as DDVM's diagnostic fault record. Instruction-fetch faults populate IFSR/IFAR before Prefetch Abort entry; data read/write faults populate DFSR/DFAR before Data Abort entry, with DFSR.WnR set for writes. Successful translations do not overwrite prior fault-register contents. Regression tests verify abort vectors, architectural return addresses, virtual fault addresses, FSR status, write-not-read state, and successful-translation preservation. This validates the existing short-descriptor subset; it does not claim full ARMv7-A MMU, TLB, cache, or asynchronous-abort support.


## V4: Guest shell filesystem utilities

The ARM32 interactive shell exposes `touch PATH`, `write PATH OFFSET TEXT`,
`mv SOURCE DEST`, and `rm PATH` using the guest filesystem SVC interface.
Relative paths are resolved against the current working directory; absolute
paths remain rooted at `/`. The write command accepts a decimal byte offset
and writes the remaining command-line text to an existing regular file. It
does not create, extend, or truncate files; the entire write must fit inside
the existing file. Rename and delete retain the ext2 layer's supported-layout
and same-filesystem limits. Unsupported operations print a command-specific
failure message rather than stopping the guest.

The guest-runner integration test covers empty-file creation, duplicate-create
rejection, an in-place content update and restoration, out-of-range write
rejection, rename, metadata lookup, and deletion. Existing shell navigation,
listing, metadata, file-display, disk, and V3 syscall tests remain enabled.



## V5: End-to-end guest OS and filesystem validation

The guest integration test runs the ARM32 shell through navigation, directory listing, metadata lookup, file display, bounded writes, file creation, rename, and deletion. It then constructs a fresh DDVM machine instance over the same caller-owned block-storage bytes, reloads the guest ELF, and reads back a changed file through the guest shell. This cold machine reinitialization verifies that filesystem changes reside in persistent block storage rather than only in the prior VM's in-memory state. The test remains a deterministic synthetic ext2 fixture; real ext2 image compatibility and direct/MBR/GPT mount paths are covered separately by the existing image and machine-storage tests. It does not claim a general-purpose OS boot or crash-consistent filesystem transactions.


### S1 — Android guest storage attachment

The Android JNI bridge accepts an optional disk image alongside the guest ELF and attaches it through `ddvm_machine_config.block_storage`. The Android controller reads the SAF document into a private in-memory copy capped at 64 MiB and validates 512-byte sector alignment before native initialization. Native code repeats the size and geometry checks and owns the copied bytes for the machine lifetime. Existing machine initialization performs direct ext2, MBR, and GPT discovery; the app reports sector count and mount status. Guest writes remain volatile and cannot modify the selected source document. Persistent image export and USB/formatting are deliberately excluded.


## C4.0.6 — ARM Generic Timer counter access and virtual channel

The VB1 Generic Timer exposes the 64-bit physical and virtual count registers through AArch32 MRRC, plus the physical and virtual timer value/control registers through CP15. The deterministic 1 MHz counter is shared by both channels; the VB1 profile fixes CNTVOFF at zero. CNTKCTL independently gates PL0 physical/virtual counter reads and physical/virtual timer register reads. The virtual timer interrupt is routed to GICv2 PPI 27 and the physical timer remains on PPI 30. Counter rollover uses modular signed-difference expiry, and reset clears both timer channels. Autonomous wall-clock scheduling and a programmable CNTVOFF remain outside this deterministic machine-tick profile.


## C4.0.7 — ARM Generic Timer real-time integration

The machine exposes `ddvm_machine_advance_time_ns`, which converts elapsed
virtual nanoseconds into the configured Generic Timer frequency while
preserving fractional ticks across calls. Counter updates synchronize the
physical and virtual timer level interrupts with GICv2. The Android runtime
samples a monotonic host clock during bounded instruction slices and feeds
elapsed time into this machine API, so timer progress follows elapsed runtime
rather than instruction count. Starting or resetting the machine resets the
clock baseline and fractional remainder; stopped machines ignore elapsed-time
updates. The legacy compatibility timer remains explicitly tick-driven.
Deterministic tests cover fractional accumulation, compare expiry, GIC pending
state, stop behavior, and restart reset. This is elapsed-time integration, not
cycle-accurate CPU timing or a real-time execution-speed guarantee.


## C4.0.8 — ARM Generic Timer runtime lifecycle validation

Expanded deterministic lifecycle coverage for both Generic Timer channels.
Physical and virtual compare expiry are checked independently against GICv2
PPI 30 and PPI 27. Repeated stop/start cycles verify that stopped elapsed time
is ignored and that restart clears the counter, both timer channels, pending
interrupt state, and any fractional-tick remainder. The Android JNI runtime
clock baseline was reviewed: initial start, explicit start, and reset establish
a fresh monotonic sample; stopped machines do not consume elapsed host time.
The Android native target is not built by the Core workflow, and the Android
APK workflow remains intentionally untriggered; native Android compilation
and physical-device lifecycle behavior therefore remain unverified.


## C4.0.9 — DDVM-VB1 canonical hardware map and platform integration

The canonical VB1 profile defines 256 MiB of guest RAM at
`0x40000000`, GICv2 distributor at `0x08000000`, GICv2 CPU interface at
`0x08010000`, and PL011 UART at `0x09000000`. The existing legacy diagnostic
timer, IRQ controller, and UART windows are explicitly retained at
`0x10000000`, `0x10000100`, and `0x10000200` as compatibility devices; they
do not replace the architectural Generic Timer or GICv2. Android native
initialization now uses the VB1 configuration helper and allocates the full
board RAM size. Core regression tests validate the profile, mapped hardware
windows, rejected overlapping RAM, and an unmapped address. The canonical map is subsequently paired with the read-only firmware ROM
and architectural reset vector introduced in C4.0.10; those later firmware
features do not change the VB1 RAM, GICv2, PL011, or compatibility-device
addresses.


## C4.0.10 — Firmware ROM, reset vector and BIOS boot foundation

The canonical DDVM-VB1 profile now maps a 4 KiB read/execute firmware ROM at
physical address `0x00000000`. Its ARM reset vector branches into a minimal
A32 bootstrap that establishes the initial stack at the top of 256 MiB RAM and
branches to the RAM firmware handoff at `0x40000000`. ROM is not writable by
the guest. The VB1 machine resets in privileged SVC mode with IRQ and FIQ
masked, and machine reset returns to the ROM reset vector. The Android runtime
starts at the architectural reset vector instead of entering guest RAM
directly. Regression coverage checks the reset vector contents, ROM permissions,
bootstrap execution, stack setup, RAM handoff, and reset behavior.

This is the first firmware execution path, not yet a complete U-Boot port,
interactive BIOS menu, device discovery implementation, or USB boot selector.
The handoff address is presently a fixed RAM entry point; subsequent firmware
milestones will load and validate a boot image before transferring control.


## C4.0.11 — ARM32 firmware runtime and BIOS execution framework

The VB1 machine now tracks firmware lifecycle states from reset through ROM
execution to RAM handoff, with explicit failure state and diagnostic failure
codes. Firmware startup owns stack initialization; the host no longer seeds
the VB1 stack before the ROM bootstrap runs. An invalid reset entry, an
unhandled firmware exception vector, or a failed firmware instruction is
reported as a firmware failure rather than silently becoming a guest handoff.

A small platform-service interface exposes canonical VB1 board information
(RAM, reset vector, PL011, and GICv2 addresses) and lets firmware code report
a boot failure. Reset clears the failure status and begins a new counted boot
attempt. Regression tests cover lifecycle transitions, board-service values,
stack ownership, failure reporting, and reset recovery.

This is the firmware execution and service foundation. It is not yet a
complete U-Boot implementation, interactive BIOS menu, DTB generator,
USB device discovery, or boot-image selector.


## C4.0.12 — BIOS POST and virtual hardware initialization

The VB1 firmware startup now performs a deterministic Power-On Self-Test before
executing the reset-vector bootstrap. POST validates guest RAM with a
save/test/restore word at the top of RAM, checks that the firmware ROM is
read/execute and non-writable, probes the PL011 flag register, verifies the
GICv2 implemented-interrupt profile, enables the distributor and CPU interface,
sets the CPU-interface priority mask, and confirms the Generic Timer frequency
is exactly 1 MHz. Each successful check is recorded in a bitmask. A failed
check records a diagnostic stage, marks POST failed, halts firmware execution,
and prevents the RAM handoff. Reset clears POST results so the next boot
attempt performs the checks again.

The RAM probe restores the original word. The POST is a board-profile
validation and initialization sequence, not a destructive full-memory test,
electrical hardware diagnostic, or proof of Android physical-device behavior.


## C4.0.13 — BIOS POST diagnostics and boot status interface

Firmware POST now exposes a typed diagnostic result with firmware lifecycle,
firmware failure, POST status, subsystem-specific POST failure code, completed
check mask, and boot-attempt count. Failure identifiers are stable named values
for RAM, ROM, PL011 UART, GICv2, and Generic Timer. A read-only firmware
diagnostic API returns this status without exposing mutable machine internals.
When a PL011 transmit callback is configured, POST emits start, per-subsystem
PASS, final PASS, or a named FAIL message through the guest PL011 data register.
UART logging is best-effort and does not turn an otherwise successful hardware
check into a POST failure. Regression tests verify structured success/failure
records and the emitted serial transcript. This remains a host-integrated POST
service, not yet ARM BIOS code implementing diagnostics itself.


## C4.0.14 — BIOS boot manager and boot-device discovery

The VB1 firmware performs a read-only discovery pass after POST against
the block device explicitly attached to the machine. It validates a bounded
primary MBR Linux partition or a CRC-validated GPT Linux filesystem partition,
mounts the candidate through a temporary read-only ext2 view, and requires a
regular, non-empty `/DroidDiag.bin` primary boot image that fits the VB1 boot
image limit. `/kernel.elf` is not a prerequisite for primary BIN boot; it is
available to the guest through the existing ELF execution command. Discovery
reports no-device, invalid-media, and ready states, records the selected
partition scheme and sector bounds, and selects USB as the preferred target
only for a validated candidate.
Missing or invalid media selects the firmware-setup fallback. Structured
diagnostics expose the result, and PL011 reports the decision when configured.

This is a discovery and boot-policy foundation for the already attached
block device; it does not enumerate Android storage, implement a USB host
controller, load the images, execute a boot menu, or transfer control from
the ROM bootstrap to the selected medium. The USB runtime contract remains
read-only. The Core tests cover absent media, malformed/unsupported media,
and reset clearing the discovery result; a complete bootable-media image
integration test and physical Android USB enumeration remain later work.


## C4.0.15A — Primary BIN boot-image layout and validation

The VB1 primary boot image is `/DroidDiag.bin`. Its fixed load address is
`0x40000000`, the beginning of the canonical 256 MiB VB1 RAM, and its entry
offset is zero, matching the current ROM bootstrap target. The maximum image
size reserves the top 64 KiB of RAM for the initial firmware stack. Discovery
rejects a missing, non-regular, undersized, or oversized primary image before
marking the attached read-only medium boot-ready. The optional `/kernel.elf`
is not required for primary BIN boot and remains accessible through the
existing ELF execution command.

This milestone defines and validates the layout only. It does not yet read
the image into guest RAM or change the ROM handoff sequence; those are later
C4.0.15 stages.


## C4.0.15C — ROM-to-firmware-stage handoff

The VB1 BIOS boot path now invokes the C4.0.15B atomic loader immediately
after a bootable MBR/GPT Linux partition has been discovered. A ready USB
candidate must load the complete validated `/DroidDiag.bin` before the ROM
bootstrap can hand off to guest RAM. A load failure is reported as a firmware
failure and prevents the ROM-to-RAM handoff. The ROM continues to establish
the initial stack before branching to the fixed BIN load address
(`0x40000000`, entry offset zero). The Core regression test constructs a
bootable MBR/ext2 image, verifies the image is loaded, follows the ROM
instructions, and executes the first instruction from the loaded firmware
stage. `/kernel.elf` remains a separate final-kernel image and is not loaded
or executed by BIOS. This validates a synthetic virtual block-device boot
path, not Android physical USB enumeration or physical-device boot.

## C4.0.15B — Atomic primary BIN loading

The firmware can load the discovered `/DroidDiag.bin` from the selected MBR/GPT
Linux partition into VB1 RAM at `0x40000000`. It recreates the exact partition
view recorded by read-only discovery, mounts ext2 read-only, validates the
regular-file type and bounded image size, stages the complete file in host
memory, and requires an exact full-length read before modifying guest RAM.
The destination is checked against the canonical VB1 RAM mapping and the
reserved top-of-RAM stack boundary. A read, allocation, media, or destination
failure leaves guest RAM untouched. The source block device is never written.

The loader records the loaded image address and size but deliberately does not
change the ROM bootstrap, CPU handoff, or kernel execution path. `/DroidDiag.bin`
is the firmware-stage image; `/kernel.elf` remains the separate final kernel
and continues to use the existing ELF execution command. Core regression tests
cover rejection when no bootable device or invalid media is selected and verify
that those failures do not modify guest RAM. A successful end-to-end load from
a constructed bootable MBR/GPT ext2 image remains to be added; physical USB
enumeration and hardware boot are not validated by this milestone.


## C4.0.16 — BIN-to-kernel ELF handoff and return

The BIN firmware UART command `elf` now invokes the firmware-owned kernel
loader only after the BIOS has handed off a validated primary
`/DroidDiag.bin`. The service reopens the exact MBR/GPT partition selected by
BIOS discovery, reads only the root-level `/kernel.elf` from a read-only ext2
view, stages the complete file, and uses the existing ELF32/ARM program-header
validator to check every load segment, memory bound, alignment, and executable
entry before modifying the separate guest ELF execution region. This special
firmware operation does not change the ordinary guest filesystem execution
policy and does not automatically launch the kernel at BIN startup.

The existing ARM exception-context mechanism preserves the BIN register state,
stack, status and return address while the ELF kernel runs in its own mapped
execution region. The kernel's `return` command uses the existing return SVC
to restore that context and resume the BIN immediately after its `elf`
command; the USB filesystem and virtual devices remain attached. Failed kernel
lookup or validation returns an error to BIN without transferring control.
Core integration coverage boots a synthetic MBR/ext2 medium containing both
images, executes BIN, enters the kernel, issues the return SVC, and verifies
that BIN resumes at the next instruction. This validates the virtual
firmware/kernel transition, not physical USB enumeration or real-device boot.


## C4.0.17 — Reproducible firmware guest-kernel ELF build

The firmware guest shell is built as a separate `firmware-kernel.elf` target
using the existing `guest/start.c`, `guest/runtime.h`, and
`guest/exec_linker.ld`. Its executable entry is linked into the dedicated
ELF execution region at `0x81000000`; the ordinary `guest.elf` remains
linked at `0x1000` and is unchanged. The new Core integration test places
the generated kernel ELF at the root `/kernel.elf` path alongside
`/DroidDiag.bin` on a synthetic MBR/ext2 disk, boots the BIN through the VB1
firmware path, enters the real guest shell, exercises its version and return
commands, and checks that BIN execution resumes after the handoff. The
`guest-test` target builds and runs this test. This validates a reproducible
virtual firmware/kernel build and handoff; it does not write USB media, build
the Android APK, or validate physical hardware boot.


## MWIFI.2: virtual network controller

The optional network controller is mapped as one MMIO region and exposes four independent virtual interfaces. Enable it in a machine configuration by setting a nonzero `network_base` and a unique `network_irq`; the default VB1 profile leaves networking disabled. The controller uses the existing legacy interrupt controller and does not change the firmware boot map.

Each interface has an independent locally administered MAC address, MTU, administrative-enable state, host-controlled link state, and bounded transmit/receive queues. Guest packet I/O uses byte-wide MMIO staging windows; the host injects received frames with `ddvm_net_controller_receive` and drains guest transmissions with `ddvm_net_controller_dequeue_tx`. Frames are bounded to the configured MTU plus Ethernet header allowance, and queue overflow or malformed register operations are rejected.

This milestone provides a virtual packet device only. It does not implement Ethernet/IP protocols, Android `ConnectivityManager` integration, Wi-Fi association/authentication, physical radio concurrency, or a host network backend. Those belong to later MWIFI milestones. The packet staging interface deliberately avoids guest DMA until a separately validated DMA/descriptor model exists.


## MWIFI.3 — Guest discovery and independent virtual interfaces

The guest can discover the number of available virtual interfaces through
`DDVM_NET_REG_INTERFACE_COUNT` and inspect the controller feature bits through
`DDVM_NET_REG_CAPABILITIES`. The advertised features cover multiple
interfaces, independent MAC addresses, independent packet queues, and
per-interface link state. Interface selection remains explicit through
`DDVM_NET_REG_SELECT`; all interface-specific registers and packet staging
windows operate on the selected interface.

The controller test suite now exercises all four interfaces together. It
checks discovery, distinct default MAC addresses, independent enable/link
state, independent transmit and receive queues, and per-interface interrupt
clearing. This is guest-visible virtual-device functionality; it does not
create four Android Wi-Fi connections or add an Android host networking
backend.

 
## MWIFI.4 — Machine packet boundary and interrupt delivery

The machine API exposes host-side packet ingress through
`ddvm_machine_network_receive` and guest-transmit retrieval through
`ddvm_machine_network_dequeue_tx`. Both reject uninitialized machines or
profiles without an attached network controller; packet validation and
per-interface queue limits remain enforced by the controller.

A successful host receive synchronizes the shared interrupt state to the ARM
CPU line. The guest consumes frames through the existing RX MMIO window and
acknowledges receive interrupts by popping each interface queue; the IRQ
remains asserted while any enabled interface retains pending receive data.
Host TX retrieval removes only the selected interface's queued frame.

Machine-level tests cover all four interfaces, packet ingress/egress,
queue-full and invalid-input rejection, per-interface interrupt clearing,
CPU IRQ-line synchronization, and architectural IRQ exception delivery.
This remains a virtual packet boundary: no Android socket backend, IP stack,
or physical Wi-Fi connection is introduced.

## MWIFI.5 — Guest Ethernet, ARP, and IPv4 foundation

The freestanding ARM32 guest now includes a reusable MMIO NIC driver in
`guest/net.h` and `guest/net.c`. It selects one of the four discovered
interfaces, validates the controller capability contract, reads its MAC
address, enables/disables the interface, checks host-controlled link state,
and transfers complete Ethernet frames through the bounded TX/RX staging
windows. The driver does not assume that a virtual link is physically backed
by Wi-Fi.

The protocol helpers provide bounded Ethernet-II parsing, ARP request frame
construction and ARP packet validation, plus IPv4 header validation,
length/checksum checks, and source/destination extraction. IPv4 transport
protocols, address configuration, routing, DHCP, DNS, TCP, and UDP are not
implemented in this foundation step.

The native `test_guest_net` target validates Ethernet bounds, ARP request
encoding/decoding, and IPv4 header checksums and malformed-header rejection.
The guest ELF build also compiles the driver into the freestanding image.
This is guest-side virtual-device/protocol code only; no Android host socket
backend, physical Wi-Fi association, or simultaneous physical radio support
is added.



## MWIFI.6.1 — Android DDVM network-controller attachment

The Android native library now compiles the existing virtual network controller
and attaches it to the VB1 machine used by the Android VM. The Android profile
maps the controller at `0x10001000` and routes its shared receive interrupt
through legacy IRQ 6. The canonical VB1 configuration helper remains unchanged
and keeps networking disabled unless a platform explicitly supplies a network
MMIO base and IRQ. All four virtual interfaces therefore become visible to
the Android-hosted guest, but their host-controlled links remain down until a
later Android network-backend milestone supplies packet ingress/egress and
link-state updates.

This attachment does not request Android network permissions, discover host
networks, create sockets, associate with Wi-Fi, or claim physical multi-radio
support. Android native compilation and device execution must be validated by
the Android-specific build/test workflow; Core CI alone does not establish
those results.


## DDVM Hardware Diagnostics in the primary BIN

The primary `/DroidDiag.bin` now requests a read-only hardware diagnostic
snapshot automatically during startup through guest SVC 17. The machine service
reports completed VB1 BIOS POST checks and probes the attached network
controller through its MMIO registers. The network probe validates controller
version, four-interface discovery, required capability bits, per-interface
status/MTU register access, and unique MAC addresses. It preserves the
currently selected virtual interface and does not enable interfaces, change
link state, send packets, or create Android network connections.

The BIN UART report distinguishes BIOS POST results, an unattached network
controller, and a failed network-controller probe. The display line explicitly
reports `NOT IMPLEMENTED`; it is not a display test or evidence of a
framebuffer device. A network PASS confirms the DDVM virtual controller only,
not Android socket forwarding, Wi-Fi association, internet access, or physical
radio concurrency.

Core regression coverage boots the raw BIN, checks the diagnostic UART report
against an attached four-interface controller, and verifies that the diagnostic
probe preserves the guest-visible interface selection. The VB1 firmware
integration test now loads the actual generated raw BIN from its synthetic
boot disk, verifies the BIOS POST and BIN diagnostic UART report, enters the
real `/kernel.elf` through the existing `elf` command, and checks return to
BIN. On non-VB1 machine profiles BIOS POST is correctly reported as
`NOT RUN`. These are virtual integration tests; they do not replace Android
compilation or physical-device testing.


## C4.0.17A — VB1-addressed primary BIN build

The firmware boot loader places `/DroidDiag.bin` at `0x40000000`, so the
primary firmware image must also be linked for that address. The existing
legacy `raw-bin` remains linked at `0x80008000` for the secondary high-RAM
BIN loader and its existing tests. The new `firmware-bin` target builds the
same raw BIN sources with a VB1 link base of `0x40000000`; the startup stack
and BSS symbols therefore resolve inside the canonical VB1 RAM mapping.
The firmware integration test now places this VB1-addressed image at
`/DroidDiag.bin` on its synthetic ext2 boot disk. This keeps legacy BIN
loading unchanged while testing the real firmware load address. It is still
virtual integration coverage, not physical-device testing.
