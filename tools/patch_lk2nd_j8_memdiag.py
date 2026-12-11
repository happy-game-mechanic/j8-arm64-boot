#!/usr/bin/env python3
"""Apply read-only J8 SMEM/DTB diagnostics to a pinned LK2ND checkout.

This script edits only the LK2ND source tree passed as argv[1]. It does not
flash devices, alter partitions, or modify the DroidDiag payload.
"""
from pathlib import Path
import sys

ROOT = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else None
if ROOT is None or not (ROOT / "platform/msm_shared/smem_ptable.c").is_file():
    raise SystemExit("usage: patch_lk2nd_j8_memdiag.py /path/to/lk2nd")

def patch(rel, old, new, marker):
    path = ROOT / rel
    text = path.read_text()
    if marker in text:
        print(f"already instrumented: {rel}")
        return
    count = text.count(old)
    if count != 1:
        raise SystemExit(f"expected one patch anchor in {rel}, found {count}")
    path.write_text(text.replace(old, new, 1))
    print(f"instrumented: {rel}")

# Dump every usable-RAM partition once the SMEM table has been copied locally.
patch(
    "platform/msm_shared/smem_ptable.c",
    """	smem_copy_ram_ptable((void*)buffer);

	dprintf(SPEW, "smem ram ptable found: ver: %u len: %u\\n",
		ram_ptable_hdr->version, ram_ptable_hdr->len);""",
    """	smem_copy_ram_ptable((void*)buffer);

	/* J8 read-only diagnostic: expose the actual SMEM RAM partition table. */
	for (i = 0; i < ptable.hdr.len; ++i) {
		ram_partition *p = &ptable.parts[i];
		dprintf(INFO, "J8MEM SMEM[%u] start=0x%08x%08x size=0x%08x%08x category=%u type=%u domain=%u attr=0x%08x\\n",
			i, (uint32_t)(p->start >> 32), (uint32_t)p->start,
			(uint32_t)(p->size >> 32), (uint32_t)p->size,
			p->category, p->type, p->domain, p->attr);
	}

	dprintf(SPEW, "smem ram ptable found: ver: %u len: %u\\n",
		ram_ptable_hdr->version, ram_ptable_hdr->len);""",
    "J8MEM SMEM["
)

patch(
    "platform/msm_shared/smem_ptable.c",
    """\tsmem_copy_ram_ptable((void*)buffer);

\t/* J8 read-only diagnostic: expose the actual SMEM RAM partition table. */
\tfor (i = 0; i < ptable.hdr.len; ++i) {
\t\tram_partition *p = &ptable.parts[i];
\t\tdprintf(INFO, "J8MEM SMEM[%u] start=0x%08x%08x size=0x%08x%08x category=%u type=%u domain=%u attr=0x%08x\\n",
\t\t\ti, (uint32_t)(p->start >> 32), (uint32_t)p->start,
\t\t\t(uint32_t)(p->size >> 32), (uint32_t)p->size,
\t\t\tp->category, p->type, p->domain, p->attr);
\t}

\tdprintf(SPEW, "smem ram ptable found: ver: %u len: %u\\n",
\t\tram_ptable_hdr->version, ram_ptable_hdr->len);""",
    "J8MEM SMEM["
)

patch(
    "platform/msm_shared/smem_ptable.c",
    """\t\t\tif ((ptn_entry.start & (MB-1)) == 0)
\t\t\t\treturn ptn_entry.start;""",
    """\t\t\tif ((ptn_entry.start & (MB-1)) == 0) {
\t\t\t\tdprintf(INFO, "J8MEM DDR_START=0x%08x%08x selected_entry=%u size=0x%08x%08x category=%u type=%u\n",
\t\t\t\t\t(uint32_t)(ptn_entry.start >> 32), (uint32_t)ptn_entry.start,
\t\t\t\t\ti, (uint32_t)(ptn_entry.size >> 32), (uint32_t)ptn_entry.size,
\t\t\t\t\tptn_entry.category, ptn_entry.type);
\t\t\t\treturn ptn_entry.start;
\t\t\t}""",
    "J8MEM DDR_START="
)

# Record which SMEM entries are actually inserted into /memory/reg.
patch(
    "target/msm8953/meminfo.c",
    """\t\tsmem_get_ram_ptable_entry(&ptn_entry, index);

\t\tif((ptn_entry.category == SDRAM) &&""",
    """\t\tsmem_get_ram_ptable_entry(&ptn_entry, index);

\t\tdprintf(INFO, "J8MEM DTB_SOURCE[%u] start=0x%08x%08x size=0x%08x%08x category=%u type=%u\n",
\t\t\tindex, (uint32_t)(ptn_entry.start >> 32), (uint32_t)ptn_entry.start,
\t\t\t(uint32_t)(ptn_entry.size >> 32), (uint32_t)ptn_entry.size,
\t\t\tptn_entry.category, ptn_entry.type);

\t\tif((ptn_entry.category == SDRAM) &&""",
    "J8MEM DTB_SOURCE["
)

# Emit the final, post-fixup memory map and reservation data from the actual DTB.
helper = r'''
/* J8 diagnostic-only dump. Values are printed as raw big-endian DT cells. */
static void j8_diag_dump_cells(const char *label, const fdt32_t *cells, int len)
{
	int i;
	dprintf(INFO, "J8MEM %s bytes=%d", label, len);
	for (i = 0; cells && i + 4 <= len; i += 4)
		dprintf(INFO, " %08x", fdt32_to_cpu(cells[i / 4]));
	dprintf(INFO, "\n");
}

static void j8_diag_dump_final_dtb(void *fdt)
{
	int off, len, count, i;
	const fdt32_t *prop;
	uint64_t address, size;

	dprintf(INFO, "J8MEM FINAL_DTB address=0x%08x totalsize=0x%08x\n",
		(uint32_t)(uintptr_t)fdt, fdt_totalsize(fdt));

	off = fdt_path_offset(fdt, "/memory");
	if (off >= 0) {
		prop = fdt_getprop(fdt, off, "reg", &len);
		j8_diag_dump_cells("/memory/reg", prop, prop ? len : 0);
	} else {
		dprintf(INFO, "J8MEM /memory node missing: %d\n", off);
	}

	count = fdt_num_mem_rsv(fdt);
	dprintf(INFO, "J8MEM FDT_RESERVATIONS count=%d\n", count);
	for (i = 0; i < count; ++i) {
		if (fdt_get_mem_rsv(fdt, i, &address, &size) == 0)
			dprintf(INFO, "J8MEM FDT_RSV[%d] start_hi=0x%08x start_lo=0x%08x size_hi=0x%08x size_lo=0x%08x\n",
				i, (uint32_t)(address >> 32), (uint32_t)address,
				(uint32_t)(size >> 32), (uint32_t)size);
	}

	off = fdt_path_offset(fdt, "/reserved-memory");
	if (off >= 0) {
		int child;
		for (child = fdt_first_subnode(fdt, off); child >= 0;
		     child = fdt_next_subnode(fdt, child)) {
			const char *name = fdt_get_name(fdt, child, NULL);
			dprintf(INFO, "J8MEM RESERVED_NODE %s\n", name);
			prop = fdt_getprop(fdt, child, "reg", &len);
			if (prop) {
				j8_diag_dump_cells("/reserved-memory child reg", prop, len);
			} else {
				prop = fdt_getprop(fdt, child, "size", &len);
				if (prop)
					j8_diag_dump_cells("/reserved-memory child size(dynamic)", prop, len);
			}
		}
	}
}
'''
patch(
    "platform/msm_shared/dev_tree.c",
    "/* Top level function that updates the device tree. */",
    helper + "\n/* Top level function that updates the device tree. */",
    "static void j8_diag_dump_final_dtb"
)

patch(
    "platform/msm_shared/dev_tree.c",
    """#if ENABLE_PARTIAL_GOODS_SUPPORT
\tupdate_partial_goods_dtb_nodes(fdt);
#endif

\treturn ret;""",
    """#if ENABLE_PARTIAL_GOODS_SUPPORT
\tupdate_partial_goods_dtb_nodes(fdt);
#endif

\t/* Capture the final DTB after all bootloader fixups and fdt_pack(). */
\tj8_diag_dump_final_dtb(fdt);

\treturn ret;""",
    "j8_diag_dump_final_dtb(fdt);"
)

# Record exact entry, DTB pointer and board machine type at the ARM32 handoff.
patch(
    "app/aboot/aboot.c",
    """\tfinal_cmdline = update_cmdline2(cmdline, boot_type);

\tif (boot_type & BOOT_ATAGS_COPY) {""",
    """\tfinal_cmdline = update_cmdline2(cmdline, boot_type);

\tdprintf(INFO, "J8MEM HANDOFF kernel=0x%08x dtb=0x%08x machtype=0x%08x boot_type=0x%08x\n",
\t\t(uint32_t)(uintptr_t)kernel, tags_phys, machtype, boot_type);

\tif (boot_type & BOOT_ATAGS_COPY) {""",
    "J8MEM HANDOFF kernel="
)

print("J8 LK2ND memory diagnostics applied.")
