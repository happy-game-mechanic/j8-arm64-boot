# ARM32 DTB memory preflight

The experimental PIC ARM32 payload checks its runtime memory layout against the device tree before it clears BSS or switches to its normal stack.

## What is checked

- The flattened-device-tree (FDT) header and block bounds.
- The FDT memory reservation map.
- RAM banks described by root-level memory nodes (device_type = "memory" or a memory@... node).
- Static /reserved-memory child regions described by reg.
- The complete payload footprint: file-backed image (including its temporary preflight stack), BSS, and normal stack.
- The DTB's own address and totalsize.

The payload and DTB must each fit completely inside one described RAM bank. The payload must not overlap any known reserved range or the DTB itself.

## Fail-closed behavior

The validator rejects malformed/incomplete maps, missing RAM descriptions, unsupported cell widths, range overflows, and dynamic reserved-memory children that specify size without a fixed reg. Dynamic reservations need an allocator policy and are not guessed.

## Startup order

1. Preserve LK2ND's ARM32 handoff registers.
2. Use a 16 KiB file-backed temporary stack.
3. Build the runtime layout descriptor in initialized data.
4. Parse and validate the DTB.
5. Only after validation succeeds, clear BSS and switch to the normal 16 KiB stack.
6. Enter the diagnostic payload.

This avoids touching BSS or the normal stack before the memory-map check. The temporary stack is inside the file-backed image.

## Important limitation

LK2ND copies the flat payload to its selected destination **before** transferring control to it. A payload cannot prevent that earlier copy from overwriting a reserved region. The preflight can report a conflicting destination after handoff, but it cannot make an invalid LK2ND load address safe retroactively. If the image destination is unmapped or inaccessible, the validator cannot execute at all.

The check also only knows about reservations represented in the supplied DTB's FDT reservation map and static /reserved-memory entries. It does not independently discover undocumented secure-world carveouts or dynamic allocations that the DTB does not describe.

## QEMU tests

Synthetic DTBs describe 2 GiB of RAM beginning at 0x40000000:
- A valid map with an unrelated reserved range must pass.
- A conflicting map reserving the payload region must be rejected.

Both fixtures are tested with the PIC payload at 0x80008000 and 0x81008000. These tests validate parser behavior, not the Galaxy J8's actual DDR map or physical boot path.
