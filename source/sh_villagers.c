/* Shaolin Recomp: villagers seen from further away in the third-person camera.
 * LGPL-2.1-or-later. Original author code.
 *
 * The field streams villagers in and out by distance (field overlay, every frame):
 *   0x801B4880  for each enabled spawn record (list *0x801C3C14: u16 count, records at +4, 24
 *               bytes each: x +0, z +8, in-range flag +12, slot byte +18; enabled = bit i of
 *               0x801BB850), sqrt(dx^2 + dz^2) to the player (0x8016D304 / 0x8016D30C)
 *               "SLTI v0, v0, 4097" at 0x801B49A8: in range spawns it into the first free of
 *               two spawn entries (0x801C3C20 + 32*i: active +0, record index +2);
 *   0x801B4B28  for each active entry, the same distance to its record
 *               "SLTI v0, v0, 4096" at 0x801B4C00: out of range removes the villager.
 * 4,096 units suits the original overhead camera, which shows about that much around the
 * player; the third-person camera looks down whole streets, so villagers popped in ahead.
 *
 * Both checks take the square root from 0x800406D8. Wrapped here, for those two callers only
 * (return address, the field module, and the instruction words checked), the result becomes a
 * decision: 0 (in range) or 0x7FFF (out). Within the game's own 4,096 units its own result
 * stands (a villager the player is talking to stays, as on the PlayStation), except that a new
 * spawn there waits for a free entry. Beyond it, in third person a record is in range within 12,000
 * units (kept to 12,500) when it is also the nearest enabled record of its villager slot (two
 * records share a slot, such as a villager's morning and evening spots, thousands of units
 * apart; records of one slot standing within 2,500 units of each other are people shown
 * together, like the first town's twins, and both count) and one of the two nearest such
 * records (there are two spawn
 * entries; a record found in range with both taken is marked handled by the game and would not
 * appear until the player left and came back, so it is only reported in range when an entry is
 * free). The original camera keeps the game's own rule. */
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "cpu_state.h"

extern uint8_t *g_psx_ram;
extern int g_sh_camera_third;   /* sh_camera.c */

#define SPAWN_RA    0x801B49A8u   /* after jal sqrt in 0x801B4880 */
#define KEEP_RA     0x801B4C00u   /* after jal sqrt in 0x801B4B28 */
#define SPAWN_WORD  0x28421001u   /* slti v0, v0, 4097 */
#define KEEP_WORD   0x28421000u   /* slti v0, v0, 4096 */
#define REC_LIST    0x801C3C14u
#define REC_MASK    0x801BB850u
#define ENTRIES     0x801C3C20u
#define PLAYER_X    0x8016D304u
#define PLAYER_Z    0x8016D30Cu
#define R_SPAWN     12000.0
#define R_KEEP      12500.0

static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFCu), 4); return v; }
static uint16_t rd16(uint32_t a) { uint16_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFEu), 2); return v; }
static uint8_t rd8(uint32_t a) { return g_psx_ram[a & 0x1FFFFFu]; }

static double rec_dist(uint32_t rec) {
    const double dx = (double)(int32_t)rd32(rec) - (double)(int32_t)rd32(PLAYER_X);
    const double dz = (double)(int32_t)rd32(rec + 8u) - (double)(int32_t)rd32(PLAYER_Z);
    return sqrt(dx * dx + dz * dz);
}

/* Two records of one person byte standing close together are two people shown together (the
 * twins in the first town: records 4 and 5, person 4, same model, about 940 units apart), not
 * one villager's morning and evening spots (those are thousands of units apart). */
#define R_PAIR      2500.0
static double rec_gap(uint32_t a, uint32_t b) {
    const double dx = (double)(int32_t)rd32(a) - (double)(int32_t)rd32(b);
    const double dz = (double)(int32_t)rd32(a + 8u) - (double)(int32_t)rd32(b + 8u);
    return sqrt(dx * dx + dz * dz);
}

static int in_entry(uint32_t idx) {
    for (uint32_t i = 0; i < 2u; i++)
        if (rd8(ENTRIES + 32u * i) && rd8(ENTRIES + 32u * i + 2u) == idx) return 1;
    return 0;
}
static int entry_free(void) { return !rd8(ENTRIES) || !rd8(ENTRIES + 32u); }

/* The decision for record idx (held: it occupies a spawn entry now).
 *   Each slot (one villager) is represented by one record: the one it holds, unless another of
 *   its records is clearly nearer (under 85% of its distance), else its nearest enabled record.
 *   Representatives within R_KEEP are ranked by distance to the player.
 *   A record not held spawns when it represents its slot, ranks first or second, is within
 *   R_SPAWN and an entry is free. A held record stays while it represents its slot within
 *   R_KEEP, unless it ranks third or worse and a representative not held ranks first or second
 *   and is clearly nearer: then it gives its entry up (the newcomer spawns the same frame, as
 *   the game runs the removal pass first).
 * So a villager whose spot the player walks up to always gets an entry, unless two other
 * villagers' spots are nearer still, which no rule with two entries can avoid (the game's own
 * 4,096 rule cannot either: there the first two in range keep their entries). */
#define MAXR 32u
static int decide(uint32_t idx, int held) {
    const uint32_t list = rd32(REC_LIST);
    if ((list >> 24) != 0x80u) return 0;
    uint32_t n = rd16(list); const uint32_t recs = rd32(list + 4u);
    if (n > MAXR) n = MAXR;
    if (idx >= n || (recs >> 24) != 0x80u) return 0;
    const uint32_t mask = rd32(REC_MASK);
    double d[MAXR]; uint8_t slot[MAXR]; int en[MAXR], hold[MAXR], rep[MAXR];
    for (uint32_t j = 0; j < n; j++) {
        en[j] = (mask >> j) & 1u;
        d[j] = rec_dist(recs + 24u * j);
        slot[j] = rd8(recs + 24u * j + 18u);
        hold[j] = in_entry(j);
    }
    for (uint32_t j = 0; j < n; j++) {
        rep[j] = 0;
        if (!en[j]) continue;
        int best = 1;
        for (uint32_t k = 0; k < n && best; k++) {
            if (k == j || !en[k] || slot[k] != slot[j]) continue;
            if (rec_gap(recs + 24u * j, recs + 24u * k) < R_PAIR) continue;   /* companions */
            if (hold[j] && !hold[k]) { if (d[k] < 0.85 * d[j]) best = 0; }
            else if (hold[k] && !hold[j]) { if (!(d[j] < 0.85 * d[k])) best = 0; }
            else if (d[k] < d[j] || (d[k] == d[j] && k < j)) best = 0;
        }
        rep[j] = best;
    }
    int rank[MAXR];
    for (uint32_t j = 0; j < n; j++) {
        rank[j] = 0;
        if (!rep[j]) continue;
        for (uint32_t k = 0; k < n; k++)
            if (k != j && rep[k] && d[k] <= R_KEEP && (d[k] < d[j] || (d[k] == d[j] && k < j))) rank[j]++;
    }
    if (!rep[idx]) return 0;
    if (!held) return rank[idx] < 2 && d[idx] <= R_SPAWN && entry_free();
    if (d[idx] > R_KEEP) return 0;
    if (rank[idx] < 2) return 1;
    for (uint32_t k = 0; k < n; k++)
        if (rep[k] && !hold[k] && rank[k] < 2 && d[k] <= R_SPAWN && d[k] < 0.85 * d[idx]) return 0;
    return 1;
}

void __real_func_800406D8(CPUState *cpu);
void __wrap_func_800406D8(CPUState *cpu) {
    const uint32_t ra = cpu->gpr[31];
    const uint32_t s1 = cpu->gpr[17];
    __real_func_800406D8(cpu);
    if ((ra != SPAWN_RA && ra != KEEP_RA) || !g_sh_camera_third || !g_psx_ram) return;
    if (rd32(0x801A13D8u) != 9u) return;                       /* the field module */
    if (rd32(ra) != (ra == SPAWN_RA ? SPAWN_WORD : KEEP_WORD)) return;
    /* Within the game's own radius its own rule decides, as on the PlayStation: a villager next
     * to the player (talking, say) is never taken away by the rules below. A spawn in that
     * radius waits for a free entry (with both taken the game would mark the record handled
     * and not show it until the player left and came back); the keep pass of a farther villager
     * frees one for it. */
    const uint32_t dist = cpu->gpr[2];
    if (ra == SPAWN_RA ? dist <= 4096u : dist < 4096u) {
        if (ra == SPAWN_RA && !entry_free() && !in_entry(s1)) cpu->gpr[2] = 0x7FFFu;
        return;
    }
    int in;
    if (ra == SPAWN_RA) {                                      /* s1 = record index */
        in = decide(s1, in_entry(s1));
    } else {                                                   /* s1 = the entry */
        in = decide(rd8(s1 + 2u), 1);
    }
    cpu->gpr[2] = in ? 0u : 0x7FFFu;
}
