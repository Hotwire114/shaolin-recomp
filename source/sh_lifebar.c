/* Shaolin Recomp: lifebar colour. LGPL-2.1-or-later. Original author code.
 *
 * Every lifebar (PLAYER, TARGET and the others' bars in fights) is two smooth-shaded quads
 * (GP0 0x38), one 8-word packet each: dark green at the bar's edges, light green along its
 * middle, the same at any health:
 *   0x38 | dark,  xy, dark,  xy, light, xy, light, xy   (upper half)
 *   0x38 | light, xy, light, xy, dark,  xy, dark,  xy   (lower half)
 * dark = 0x007800, light = 0x50A050 (0xBBGGRR). Packets that match exactly get the chosen
 * colour's pair while the GPU reads them, and are put back when the walk ends, so the game's
 * memory is unchanged (online games stay in step whatever colour each player picks).
 * SHAOLIN_LIFEBAR=<name> (launcher: Options > Lifebar colour); green or unset leaves them alone. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern uint8_t *g_psx_ram;

#define DARK  0x007800u
#define LIGHT 0x50A050u
#define RGB_(r, g, b) ((uint32_t)(r) | ((uint32_t)(g) << 8) | ((uint32_t)(b) << 16))

static const struct { const char *name; uint32_t dark, light; } colours[] = {
    {"red",    RGB_(0x90, 0x00, 0x00), RGB_(0xE0, 0x50, 0x48)},
    {"blue",   RGB_(0x00, 0x30, 0xB0), RGB_(0x50, 0x88, 0xF0)},
    {"pink",   RGB_(0xB0, 0x20, 0x70), RGB_(0xF8, 0x88, 0xC8)},
    {"yellow", RGB_(0xA0, 0x88, 0x00), RGB_(0xF0, 0xE0, 0x50)},
    {"orange", RGB_(0xB0, 0x50, 0x00), RGB_(0xF8, 0xA8, 0x40)},
    {"purple", RGB_(0x60, 0x10, 0xA8), RGB_(0xB0, 0x78, 0xF0)},
    {"cyan",   RGB_(0x00, 0x80, 0x90), RGB_(0x50, 0xD8, 0xE8)},
    {"white",  RGB_(0x80, 0x80, 0x88), RGB_(0xF0, 0xF0, 0xF0)},
};
static int chosen = -2;                /* -2 not read yet, -1 green (the game's own) */

static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFCu), 4); return v; }
static void wr32(uint32_t a, uint32_t v) { memcpy(g_psx_ram + (a & 0x1FFFFCu), &v, 4); }

#define SAVE_MAX 128                   /* 8 fighters x 2 quads x 4 colour words */
static struct { uint32_t a, v; } s_saved[SAVE_MAX];
static int s_nsaved;

static int pick(void) {
    if (chosen == -2) {
        const char *e = getenv("SHAOLIN_LIFEBAR");
        chosen = -1;
        for (int i = 0; e && i < (int)(sizeof colours / sizeof colours[0]); i++)
            if (!strcmp(e, colours[i].name)) chosen = i;
    }
    return chosen;
}

void sh_lifebar_node(uint32_t addr, uint32_t wc) {
    if (wc != 8u || !g_psx_ram) return;
    const uint32_t p = addr + 4u, w0 = rd32(p);
    if ((w0 >> 24) != 0x38u) return;
    const uint32_t c0 = w0 & 0xFFFFFFu, c1 = rd32(p + 8u), c2 = rd32(p + 16u), c3 = rd32(p + 24u);
    const int upper = c0 == DARK && c1 == DARK && c2 == LIGHT && c3 == LIGHT;
    const int lower = c0 == LIGHT && c1 == LIGHT && c2 == DARK && c3 == DARK;
    if (!upper && !lower) return;
    const int k = pick();
    if (k < 0 || s_nsaved + 4 > SAVE_MAX) return;
    const uint32_t a = upper ? colours[k].dark : colours[k].light, b = upper ? colours[k].light : colours[k].dark;
    const uint32_t at[4] = {p, p + 8u, p + 16u, p + 24u}, to[4] = {0x38000000u | a, a, b, b};
    for (int i = 0; i < 4; i++) { s_saved[s_nsaved].a = at[i]; s_saved[s_nsaved].v = rd32(at[i]); s_nsaved++; wr32(at[i], to[i]); }
}

void sh_lifebar_restore(void) {
    while (s_nsaved > 0) { s_nsaved--; wr32(s_saved[s_nsaved].a, s_saved[s_nsaved].v); }
}
