# DroidDiag Bare-Metal Diagnostics USB

**Application:** DroidDiag VM  
**Icon/name:** DDVM  
**Active branch:** `feature/ddvm-arm32-core`  
**Initial target:** ARM32

## Current core

The ARM32 bare-metal core starts through the raw ARM32 entry point, initializes its stack and BSS, receives the ARM32 boot handoff values, and runs the core entry function.

## Build

The default build produces the flat binary:

```sh
make
```

Output:

```
build/DroidDiag.bin
```

The ELF file is retained as a link/debug intermediate. The USB payload is the flat `.bin` file, not the ELF.

## Validation

```sh
make raw32
```

The CI workflow checks the ELF entry address, verifies that the binary is non-empty and has no ELF header, then executes the raw ARM32 payload in QEMU.

## Product direction

- ARM32 is the first and only active target in this branch.
- DDVM is responsible for automatic USB-device detection and initialization; there is no file-picker workflow.
- USB preparation/formatting and the boot handoff are separate from building `DroidDiag.bin`.
- The intended USB workflow must not assume that copying a flat binary to a formatted filesystem makes the device bootable. A compatible boot stage must load the payload at its linked address and transfer control to it.
- The immediate core remains a small diagnostics payload. Do not reintroduce unrelated desktop/guest-OS, Ventoy, or historical filesystem milestone plans.

## Branch policy

Keep this work on `feature/ddvm-arm32-core`. Do not merge it into `trunk` without explicit approval.
