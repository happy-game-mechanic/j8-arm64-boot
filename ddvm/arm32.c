#include "arm32.h"

#include <string.h>

static bool range_ok(const ddvm_arm32 *c, uint32_t address, size_t size) {
    return (uint64_t)address + size <= c->memory_size;
}

static uint32_t read32(const ddvm_arm32 *c, uint32_t a) {
    return (uint32_t)c->memory[a] |
           ((uint32_t)c->memory[a + 1] << 8) |
           ((uint32_t)c->memory[a + 2] << 16) |
           ((uint32_t)c->memory[a + 3] << 24);
}

static void write32(ddvm_arm32 *c, uint32_t a, uint32_t v) {
    c->memory[a] = (uint8_t)v;
    c->memory[a + 1] = (uint8_t)(v >> 8);
    c->memory[a + 2] = (uint8_t)(v >> 16);
    c->memory[a + 3] = (uint8_t)(v >> 24);
}

static bool condition_passed(uint32_t cpsr, unsigned cond) {
    const bool n = (cpsr & DDVM_ARM32_N) != 0;
    const bool z = (cpsr & DDVM_ARM32_Z) != 0;
    const bool carry = (cpsr & DDVM_ARM32_C) != 0;
    const bool v = (cpsr & DDVM_ARM32_V) != 0;

    switch (cond) {
    case 0x0: return z;
    case 0x1: return !z;
    case 0x2: return carry;
    case 0x3: return !carry;
    case 0x4: return n;
    case 0x5: return !n;
    case 0x6: return v;
    case 0x7: return !v;
    case 0x8: return carry && !z;
    case 0x9: return !carry || z;
    case 0xa: return n == v;
    case 0xb: return n != v;
    case 0xc: return !z && (n == v);
    case 0xd: return z || (n != v);
    case 0xe: return true;
    default: return false;
    }
}

static uint32_t ror32(uint32_t value, unsigned amount) {
    amount &= 31u;
    return amount ? (value >> amount) | (value << (32u - amount)) : value;
}

static void set_nz(ddvm_arm32 *c, uint32_t value) {
    c->cpsr &= ~(DDVM_ARM32_N | DDVM_ARM32_Z);
    if (value & 0x80000000u) c->cpsr |= DDVM_ARM32_N;
    if (value == 0) c->cpsr |= DDVM_ARM32_Z;
}

bool ddvm_arm32_init(ddvm_arm32 *c, void *memory, size_t memory_size) {
    if (!c || !memory || memory_size < 4) return false;
    memset(c, 0, sizeof(*c));
    c->memory = (uint8_t *)memory;
    c->memory_size = memory_size;
    return true;
}

void ddvm_arm32_reset(ddvm_arm32 *c, uint32_t entry) {
    if (!c) return;
    memset(c->r, 0, sizeof(c->r));
    c->cpsr = 0x10u; /* User mode; privileged modes are not implemented yet. */
    c->r[15] = entry;
    c->halted = false;
    c->instructions = 0;
}

bool ddvm_arm32_step(ddvm_arm32 *c) {
    if (!c || c->halted) return false;

    const uint32_t pc = c->r[15];
    if ((pc & 3u) || !range_ok(c, pc, 4)) return false;
    const uint32_t insn = read32(c, pc);
    c->r[15] = pc + 4u;
    c->instructions++;

    const unsigned cond = insn >> 28;
    if (!condition_passed(c->cpsr, cond)) return true;

    /* MUL / MLA: 32-bit multiply, optionally accumulating Rn. */
    if ((insn & 0x0fc000f0u) == 0x00000090u) {
        const bool accumulate = (insn & (1u << 21)) != 0;
        const bool set_flags = (insn & (1u << 20)) != 0;
        const unsigned rd = (insn >> 16) & 15u;
        const unsigned rn = (insn >> 12) & 15u;
        const unsigned rs = (insn >> 8) & 15u;
        const unsigned rm = insn & 15u;
        if (rd == 15u || rs == 15u || rm == 15u ||
            (accumulate && rn == 15u)) return false;
        uint32_t result = c->r[rm] * c->r[rs];
        if (accumulate) result += c->r[rn];
        c->r[rd] = result;
        if (set_flags) set_nz(c, result);
        return true;
    }

    /* LDM / STM: transfer a register list in ascending register order. */
    if ((insn & 0x0e000000u) == 0x08000000u) {
        const bool pre = (insn & (1u << 24)) != 0;
        const bool up = (insn & (1u << 23)) != 0;
        const bool writeback = (insn & (1u << 21)) != 0;
        const bool load = (insn & (1u << 20)) != 0;
        const unsigned rn = (insn >> 16) & 15u;
        const uint32_t list = insn & 0xffffu;
        if (rn == 15u || list == 0u) return false;
        if (writeback && (list & (1u << rn))) return false;

        unsigned count = 0;
        for (unsigned reg = 0; reg < 16u; ++reg)
            if (list & (1u << reg)) ++count;

        const uint32_t base = c->r[rn];
        const uint32_t bytes = (uint32_t)count * 4u;
        const int64_t start_wide = up
            ? (int64_t)base + (pre ? 4 : 0)
            : (int64_t)base - (int64_t)bytes + (pre ? 0 : 4);
        if (start_wide < 0 || start_wide > UINT32_MAX) return false;
        const uint32_t start = (uint32_t)start_wide;
        if ((start & 3u) || !range_ok(c, start, bytes)) return false;

        uint32_t address = start;
        for (unsigned reg = 0; reg < 16u; ++reg) {
            if (!(list & (1u << reg))) continue;
            if (load) {
                const uint32_t value = read32(c, address);
                if (reg == 15u) c->r[15] = value & ~3u;
                else c->r[reg] = value;
            } else {
                const uint32_t value = reg == 15u ? pc + 8u : c->r[reg];
                write32(c, address, value);
            }
            address += 4u;
        }
        if (writeback)
            c->r[rn] = up ? base + bytes : base - bytes;
        return true;
    }

    /* ARM data-processing instructions and immediate/register operands. */
    if (((insn >> 26) & 3u) == 0u && ((insn >> 25) & 1u) <= 1u) {
        const bool immediate = ((insn >> 25) & 1u) != 0;
        const unsigned opcode = (insn >> 21) & 15u;
        const bool set_flags = ((insn >> 20) & 1u) != 0;
        const unsigned rn = (insn >> 16) & 15u;
        const unsigned rd = (insn >> 12) & 15u;
        uint32_t op2;
        bool shifter_carry = (c->cpsr & DDVM_ARM32_C) != 0;

        if (immediate) {
            const unsigned rotate = ((insn >> 8) & 15u) * 2u;
            op2 = ror32(insn & 255u, rotate);
            if (rotate) shifter_carry = (op2 >> 31) != 0;
        } else {
            if (insn & (1u << 4)) return false; /* Register-specified shifts not yet supported. */
            const unsigned rm = insn & 15u;
            const unsigned shift = (insn >> 7) & 31u;
            const unsigned type = (insn >> 5) & 3u;
            op2 = c->r[rm];
            if (type == 0u) {
                if (shift) {
                    shifter_carry = ((op2 >> (32u - shift)) & 1u) != 0;
                    op2 <<= shift;
                }
            } else if (type == 1u) {
                const unsigned amount = shift ? shift : 32u;
                shifter_carry = ((op2 >> (amount - 1u)) & 1u) != 0;
                op2 = amount == 32u ? 0u : op2 >> amount;
            } else if (type == 2u) {
                const unsigned amount = shift ? shift : 32u;
                shifter_carry = ((op2 >> (amount - 1u)) & 1u) != 0;
                op2 = amount == 32u
                    ? ((op2 & 0x80000000u) ? 0xffffffffu : 0u)
                    : (uint32_t)((int32_t)op2 >> amount);
            } else {
                if (shift == 0u) {
                    const bool old_carry = (c->cpsr & DDVM_ARM32_C) != 0;
                    shifter_carry = (op2 & 1u) != 0;
                    op2 = (op2 >> 1) | (old_carry ? 0x80000000u : 0u);
                } else {
                    op2 = ror32(op2, shift);
                    shifter_carry = (op2 >> 31) != 0;
                }
            }
        }

        const uint32_t a = c->r[rn];
        uint32_t result = 0;
        bool write_result = true;
        bool arithmetic = false;
        bool carry = false;
        bool overflow = false;

        switch (opcode) {
        case 0x0: result = a & op2; break;                 /* AND */
        case 0x1: result = a ^ op2; break;                 /* EOR */
        case 0x2: result = a - op2; arithmetic = true; carry = a >= op2;
                  overflow = (((a ^ op2) & (a ^ result)) >> 31) != 0; break;
        case 0x4: result = a + op2; arithmetic = true;
                  carry = (uint64_t)a + op2 > 0xffffffffu;
                  overflow = ((~(a ^ op2) & (a ^ result)) >> 31) != 0; break;
        case 0x8: result = a & op2; write_result = false; break; /* TST */
        case 0x9: result = a ^ op2; write_result = false; break; /* TEQ */
        case 0xa: result = a - op2; write_result = false; arithmetic = true;
                  carry = a >= op2;
                  overflow = (((a ^ op2) & (a ^ result)) >> 31) != 0; break; /* CMP */
        case 0xc: result = a | op2; break;                 /* ORR */
        case 0xd: result = op2; break;                     /* MOV */
        case 0xe: result = a & ~op2; break;                /* BIC */
        case 0xf: result = ~op2; break;                    /* MVN */
        default: return false;
        }

        if (write_result) c->r[rd] = result;
        if (set_flags || !write_result) {
            set_nz(c, result);
            if (arithmetic) {
                c->cpsr &= ~(DDVM_ARM32_C | DDVM_ARM32_V);
                if (carry) c->cpsr |= DDVM_ARM32_C;
                if (overflow) c->cpsr |= DDVM_ARM32_V;
            } else {
                c->cpsr = (c->cpsr & ~DDVM_ARM32_C) |
                          (shifter_carry ? DDVM_ARM32_C : 0u);
            }
        }
        return true;
    }

    /* B / BL. */
    if (((insn >> 25) & 7u) == 5u) {
        int32_t immediate24 = (int32_t)(insn & 0x00ffffffu);
        if (immediate24 & 0x00800000) immediate24 -= 0x01000000;
        const int32_t displacement = immediate24 * 4;
        if (insn & (1u << 24)) c->r[14] = c->r[15];
        c->r[15] = c->r[15] + 4u + (uint32_t)displacement;
        return true;
    }

    /* ARM single data transfer: immediate offset, pre/post-index, byte/word. */
    if (((insn >> 26) & 3u) == 1u) {
        const bool register_offset = (insn & (1u << 25)) != 0;
        const bool pre = (insn & (1u << 24)) != 0;
        const bool up = (insn & (1u << 23)) != 0;
        const bool byte = (insn & (1u << 22)) != 0;
        const bool writeback = (insn & (1u << 21)) != 0;
        const bool load = (insn & (1u << 20)) != 0;
        const unsigned rn = (insn >> 16) & 15u;
        const unsigned rd = (insn >> 12) & 15u;
        if (register_offset && (insn & (1u << 4))) return false;
        uint32_t offset = insn & 0xfffu;
        if (register_offset) {
            const unsigned rm = insn & 15u;
            const unsigned shift = (insn >> 7) & 31u;
            offset = c->r[rm] << shift;
        }
        const uint32_t base = c->r[rn];
        const uint32_t adjusted = up ? base + offset : base - offset;
        const uint32_t address = pre ? adjusted : base;
        const size_t width = byte ? 1u : 4u;
        if (!range_ok(c, address, width) || (!byte && (address & 3u))) return false;
        if (load) {
            c->r[rd] = byte ? c->memory[address] : read32(c, address);
        } else if (byte) {
            c->memory[address] = (uint8_t)c->r[rd];
        } else {
            write32(c, address, c->r[rd]);
        }
        if (!pre || writeback) c->r[rn] = adjusted;
        return true;
    }

    /* Software interrupt is the initial guest-to-host stop/exit mechanism. */
    if ((insn & 0x0f000000u) == 0x0f000000u) {
        c->halted = true;
        return true;
    }

    return false; /* Unsupported instruction: caller can report the PC/opcode. */
}
