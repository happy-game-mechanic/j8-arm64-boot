# J8 LK2ND runtime memory diagnostic build

This branch adds a reproducible, diagnostic-only patcher for a pinned LK2ND
source revision. It does not change the DroidDiag payload and does not flash,
write, or erase anything on a handset.

## What the patch records

The patch adds `J8MEM` log records for:

- Every entry in Qualcomm's usable-RAM SMEM partition table, including start,
  size, category, type, domain, and attributes.
- The exact aligned entry selected by `get_ddr_start()`.
- Every SMEM entry considered by MSM8953's DTB memory updater, including which
  entries meet its `SDRAM + SYS_MEMORY` condition.
- The final DTB address and totalsize after the device-tree fixups.
- The final raw `/memory/reg` cells, FDT reservation-map entries, and each
  `/reserved-memory` child's fixed `reg` or dynamic `size` property.
- The kernel entry, DTB physical address, machine type, and boot type at
  `boot_linux()` handoff.

The raw DT cells are printed as 32-bit words in big-endian property order.
Interpret `/memory/reg` using the parent `#address-cells` and `#size-cells`
values from the DTB. The SMEM categories and types are printed numerically so
we do not guess enum labels.

## Pinned upstream source

The build uses LK2ND commit
`14de0e39a0347a3040369654a3a42fc92df00139` from
[msm8916-mainline/lk2nd](https://github.com/msm8916-mainline/lk2nd).

The workflow clones that exact revision, applies
`tools/patch_lk2nd_j8_memdiag.py`, checks the patch diff, builds
`lk2nd-msm8953`, and uploads the resulting image as a CI artifact.

## Important capture limitation

LK2ND's `fastboot oem log` can export its ring buffer while LK2ND is still in
Fastboot mode:

```sh
fastboot oem log
fastboot get_staged lk2nd-log.txt
```

That is useful for the early SMEM-table and DDR_START messages emitted during
LK2ND initialization. However, the final DTB and handoff messages are generated
later, when an OS is being handed off. Once control leaves LK2ND, Fastboot is no
longer available to retrieve that log. Do not assume those later records can be
retrieved with `fastboot oem log` after handoff.

The MSM8953 build enables the existing UART debug output. The known UARTDM
controller base is `0x078AF000`, with the J8 board DTS routing TX/RX through
GPIO 4 and 5. Physical access to those signals and successful console capture
have not been established. Display logging is not assumed to work either.

## Safety and scope

- CI build success proves only that the diagnostic LK2ND image compiles.
- It does not prove that Samsung's locked boot chain will load it.
- No boot image is flashed by this workflow.
- Do not use this artifact on the J8 until the locked-bootloader constraints,
  image packaging, and a safe non-destructive launch path are independently
  established.
- The diagnostic DTB map only describes reservations represented in that DTB;
  it cannot discover undocumented secure-world carveouts.
