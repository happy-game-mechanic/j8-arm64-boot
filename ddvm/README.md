# DroidDiag Virtual Machine (DDVM)

DDVM is a project-owned virtual machine. Its guest architecture is **ARM32 / AArch32**. The initial implementation is a portable C11 instruction interpreter; it does not depend on QEMU.

## Milestone 1: ARM32 CPU interpreter

The first core supports a deliberately small A32 subset:

- ARM condition-code evaluation.
- Data-processing operations: AND, EOR, SUB, ADD, TST, TEQ, CMP, ORR, MOV, BIC and MVN.
- Immediate operands and common immediate/register barrel shifts.
- B and BL branches.
- Single byte/word loads and stores with immediate or shifted-register offsets.
- SWI as a temporary guest halt/exit mechanism.
- Bounds/alignment checks for guest instruction and data memory.

Unsupported instructions return `false`; they are not silently treated as NOPs. The interpreter currently has one flat RAM array, little-endian accesses, User-mode CPSR initialization, no MMU, no exceptions/privileged modes, no coprocessors, and no hardware devices. This is a CPU-core milestone, not yet a bootable PC or Linux-capable machine.

## Build and test

On Termux or a Linux host with a C11 compiler:

```sh
cd ddvm
make test
```

The core is portable C and is intended to be reused by the Android NDK/JNI layer. Android packaging will be integrated separately using the existing WebGL Audacity Gradle/NDK setup as a reference; that repository is not modified.
