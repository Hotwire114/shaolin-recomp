/* Shaolin Recomp: stable vertex identities for the runtime's frame generation (not used by the
 * launcher, which always writes frame_generation=false; kept because the renderer patch in
 * runtime-CMakeLists.txt links against it). LGPL-2.1-or-later. Original author code.
 *
 * The runtime's frame generation draws in-between frames from the newer game frame, pairing
 * each projected vertex with its copy in the older frame by an identity: the projecting
 * function plus the GTE's input vertex. Shaolin's character and set routines (0x8002BCB8,
 * 0x8002BEC4, 0x8002C3E0) project vertices the game has already transformed into a buffer that
 * frame, so the input changes whenever a fighter animates or the camera moves and almost no
 * identity survives from one frame to the next (measured: ~100 of ~1,340 a frame).
 *
 * The address a vertex was loaded from does survive: the same model vertex lands in the same
 * buffer slot each frame. The generated files holding the 3D routines report every load and
 * GTE register transfer to the precision tracker (runtime-CMakeLists.txt); wrapping those two
 * hooks records which address each GTE input register (VXY0..2, VZ0..2) came from, through a
 * register (LW then MTC2) or directly (LWC2). The runtime's gte.cpp is compiled from a copy
 * whose identity hash asks sh_fg_vertex_key() first: the address when the register still holds
 * exactly the word loaded from it, else 0 and the runtime's own identity. */
#include <stdint.h>
#include "cpu_state.h"

void __real_psx_pgxp_load(struct CPUState *cpu, uint32_t instr, uint32_t addr, uint32_t value);
void __real_psx_pgxp_cop2(struct CPUState *cpu, uint32_t instr, uint32_t value, uint32_t addr);

static uint32_t s_gaddr[32], s_gval[32];   /* GPR: address of the word it was loaded from */
static uint32_t s_vaddr[6], s_vval[6];     /* GTE VXY0, VZ0, VXY1, VZ1, VXY2, VZ2 */

void __wrap_psx_pgxp_load(struct CPUState *cpu, uint32_t instr, uint32_t addr, uint32_t value) {
    const uint32_t rt = (instr >> 16) & 31u, op = instr >> 26;
    if (rt) {
        /* LW, and LWL at byte 3 / LWR at byte 0 (each loads the whole aligned word) */
        if (op == 0x23u || (op == 0x22u && (addr & 3u) == 3u) || (op == 0x26u && (addr & 3u) == 0u)) {
            s_gaddr[rt] = (addr & 0x1FFFFFFCu) | 1u; s_gval[rt] = value;
        } else s_gaddr[rt] = 0;
    }
    __real_psx_pgxp_load(cpu, instr, addr, value);
}

void __wrap_psx_pgxp_cop2(struct CPUState *cpu, uint32_t instr, uint32_t value, uint32_t addr) {
    const uint32_t op = instr >> 26;
    if (op == 0x32u) {                                   /* LWC2 gte[rt] <- [addr] */
        const uint32_t rt = (instr >> 16) & 31u;
        if (rt < 6u) { s_vaddr[rt] = (addr & 0x1FFFFFFCu) | 1u; s_vval[rt] = value; }
    } else if (op == 0x12u && ((instr >> 21) & 31u) == 4u) {   /* MTC2 gte[rd] <- gpr[rt] */
        const uint32_t rt = (instr >> 16) & 31u, rd = (instr >> 11) & 31u;
        if (rd < 6u) {
            s_vaddr[rd] = rt && s_gaddr[rt] && s_gval[rt] == value ? s_gaddr[rt] : 0u;
            s_vval[rd] = value;
        }
    }
    __real_psx_pgxp_cop2(cpu, instr, value, addr);
}

/* Called by the patched gte.cpp while it records a projection of input vertex k (0..2) with
 * the given coordinates: the key for its identity, or 0 for the runtime's own. */
uint32_t sh_fg_vertex_key(int k, int16_t x, int16_t y, int16_t z) {
    if (k < 0 || k > 2) return 0;
    const uint32_t a = s_vaddr[2 * k];
    if (!a) return 0;
    if (s_vval[2 * k] != (((uint32_t)(uint16_t)y << 16) | (uint16_t)x)) return 0;
    if ((uint16_t)s_vval[2 * k + 1] != (uint16_t)z) return 0;
    return a;
}
