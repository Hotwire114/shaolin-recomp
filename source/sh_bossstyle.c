/* Shaolin Recomp: the bosses' hidden style, a seventh choice in Versus.
 * LGPL-2.1-or-later. Original author code. No game art is included: the frame, icon background
 * and OK? sign are cut from the game's own textures at run time; the BOSS figure and picture are
 * the project's own art (art/boss_icon.png, art/boss_style.png, made into sh_boss_art.h by
 * tools/make_boss_art.py).
 *
 * Style 6 is the one Luo Tai and the other bosses fight with. The fight engine takes it like any
 * other (its data is file style + 6, loaded by 0x80014E18), but Player Select (module 0x12) only
 * lets the cursor run 0 to 5: 0x801A9EE0, called once a frame for each player choosing a style,
 * wraps the cursor (a halfword at its struct + 0x10 + 2 * player) and clamps it to 0..5 before it
 * returns. Cheats that force a 6 get a garbled picture: every table there has six entries.
 *
 * So the game's cursor never holds 6. A player on BOSS is a bit in guest RAM, and the game's
 * cursor stays where it was (0 or 5). At the start of 0x801A9EE0 (its call to 0x8005C728, the
 * only one from 0x801A9F2C), before it reads the pad: Right on the last style, or Left on the
 * first, is taken from the pad (0x801880F0 + 8 * player, +4 the directions pressed this frame) and
 * lights BOSS; Right or Left from BOSS goes on to the first or the last style. Cross is the game's
 * own: when the player's confirmed bit (struct + 0x34, 0x1000 << player) sets with BOSS lit, BOSS
 * is the pick. When Player Select loads the fight (its call to 0x80014E18, after it has written
 * every fighter's style to 0x80174D5C + slot), a pick becomes a 6 there.
 *
 * Only in Versus: Player Select entered from the title's VERSUS row (online play goes that way
 * too). The story's school choice and TIME ATTACK keep the six styles.
 *
 * Online play rolls the game back and replays it, so everything the choice depends on lives in
 * guest RAM (four unused bytes in the kernel area, zero in every state seen and read by no game
 * code) and changes only inside the game's own calls: every player's game makes the same
 * changes at the same moments. The drawing below changes the game's packets only while the GPU
 * reads them and puts them back after, so the game's memory is as it was.
 *
 * The look: the row of six octagons (one 240 x 40 frame quad with six holes, UV 0,0x30, texture
 * page 0x0F, and a 0x202020 shadow 4 pixels down-right; each icon a 32 x 32 quad, 36 apart, lit at
 * colour 0x80, the rest at 0x40) grows by one hole: the frame is drawn in three pieces, left part,
 * a repeated hole, right end, and the icons move 18 pixels left. The seventh icon is the six
 * icons' background with the BOSS silhouette as its figure, in their figure colours, so each
 * palette (the rows', the OK? badge's) colours it as it does the others. One player (VS.
 * COMPUTER) also sees a big picture of the style (128 x 112) and its name: on BOSS, the BOSS
 * picture and the name Boss. The OK? screen shows the BOSS icon, the name, and a blank sign
 * (a plank cut from Drunken Boxing's) with BOSS on it. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "cpu_state.h"
#include "sh_boss_art.h"

extern uint8_t *g_psx_ram;
void gpu_write_gp0(uint32_t word);
const uint16_t *gpu_get_vram(void);
uint32_t psx_mod_call_guest(CPUState *cpu, uint32_t function, uint32_t return_address,
                            uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);
int sh_versus_menu(void);   /* sh_achievements.c: Player Select came from the title's VERSUS row */

#define MODULE_SLOT  0x001A13D8u
#define PSEL_MODULE  0x12u
#define VBLANKS      0x0006197Cu
#define STYLE_FN_JAL 0x001A9F2Cu                /* 0x801A9EE0's jal 0x8005C728 */
#define STYLE_FN_RA  0x801A9F34u
#define LOAD_FN      0x80014E18u
#define PADS         0x001880F0u                /* 8 bytes a player: +4 directions pressed */
#define PAD_RIGHT    0x2000u
#define PAD_LEFT     0x8000u
#define SKIP_TABLE   0x001BF520u                /* a halfword a style: not 0 = the cursor passes it */
#define SETUP_STYLE  0x00174D5Cu                /* the fight's style, a byte a fighter slot */
#define NAME_CALL_RA 0x801AB4F8u                /* the one-player screen's style name (0x80020AB0) */
#define WIDTH_FN     0x80020C18u                /* the font's text width */
#define OK_NAME_RA   0x801B3CE4u                /* the OK? screen's style names */
#define STYLE_NAMES  0x001BE184u                /* the six style names' pointers */
#define PRIM_BASE    0x001C30A8u                /* each player's packets: 968 bytes a player */
#define PRIM_STRIDE  968u
#define BOSS_STYLE   6u
#define LAST_STYLE   5

/* Guest RAM, in the kernel area under the game's code (0x8000E000-0x8000F5FF is never used). */
#define ST_LIT       0x0000EF00u                /* u8: bit per player, BOSS lit */
#define ST_PICK      0x0000EF01u                /* u8: bit per player, BOSS confirmed */
#define ST_VBL       0x0000EF04u                /* u32: the last VBlank a style cursor ran (kept for the drawing) */
#define ST_STRUCT    0x0000EF08u                /* u32: that Player Select's struct (on its stack) */
#define ST_NAME      0x0000EF10u                /* "Boss", for the name line */

#define JAL(t) (0x0C000000u | (((t) >> 2) & 0x03FFFFFFu))
static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFCu), 4); return v; }
static uint16_t rd16(uint32_t a) { uint16_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFEu), 2); return v; }
static uint8_t rd8(uint32_t a) { return g_psx_ram[a & 0x1FFFFFu]; }
static void wr32(uint32_t a, uint32_t v) { memcpy(g_psx_ram + (a & 0x1FFFFCu), &v, 4); }
static void wr16(uint32_t a, uint16_t v) { memcpy(g_psx_ram + (a & 0x1FFFFEu), &v, 2); }
static void wr8(uint32_t a, uint8_t v) { g_psx_ram[a & 0x1FFFFFu] = v; }

static int psel(void) { return g_psx_ram && rd32(MODULE_SLOT) == PSEL_MODULE; }

/* ---- The choice (guest RAM only) ------------------------------------------------------------- */
static int style_open(int s) { return s >= 0 && s <= LAST_STYLE && rd16(SKIP_TABLE + 2u * (uint32_t)s) == 0; }
static int first_style(void) { for (int s = 0; s <= LAST_STYLE; s++) if (style_open(s)) return s; return 0; }
static int last_style(void) { for (int s = LAST_STYLE; s >= 0; s--) if (style_open(s)) return s; return LAST_STYLE; }

/* Seen by the drawing: where each player's row is, the frame's top left (the style cursor's a2,
 * a3; the first icon is 14 right and 4 down). Visual only. */
static struct { int x, y; uint32_t vbl; } s_row[8];

static void style_frame(CPUState *cpu) {
    const uint32_t st = cpu->gpr[23] & 0x1FFFFFu, sp = cpu->gpr[29];
    const unsigned p = rd16(sp + 32u);                       /* the function's a1, stored */
    if (p > 7u) return;
    const uint32_t now = rd32(VBLANKS);
    uint8_t lit = rd8(ST_LIT), pick = rd8(ST_PICK);
    if (rd32(ST_STRUCT) != st) lit = pick = 0;                 /* a new Player Select */
    wr32(ST_VBL, now); wr32(ST_STRUCT, st);
    if (rd32(ST_NAME) != 0x73736F42u) { wr32(ST_NAME, 0x73736F42u); wr32(ST_NAME + 4u, 0); }   /* "Boss" */
    const int rx = (int16_t)rd16(sp + 40u), ry = (int16_t)rd16(sp + 48u);
    s_row[p].x = rx; s_row[p].y = ry; s_row[p].vbl = now;
    if (!sh_versus_menu()) { wr8(ST_LIT, 0); wr8(ST_PICK, 0); return; }
    const uint8_t bit = (uint8_t)(1u << p);
    const uint32_t cur = st + 0x10u + 2u * p;
    if (!((rd32(st + 0x34u) >> (12u + p)) & 1u)) {           /* still choosing */
        pick &= (uint8_t)~bit;
        const uint32_t pad = PADS + 8u * p;
        uint16_t dir = rd16(pad + 4u);
        const int s = (int16_t)rd16(cur);
        if (!(lit & bit)) {
            if (((dir & PAD_RIGHT) && s == last_style()) || ((dir & PAD_LEFT) && !(dir & PAD_RIGHT) && s == first_style())) {
                lit |= bit; dir &= (uint16_t)~(PAD_RIGHT | PAD_LEFT);
            }
        } else if (dir & (PAD_RIGHT | PAD_LEFT)) {
            lit &= (uint8_t)~bit;
            wr16(cur, (uint16_t)((dir & PAD_RIGHT) ? first_style() : last_style()));
            dir &= (uint16_t)~(PAD_RIGHT | PAD_LEFT);
        }
        if (dir != rd16(pad + 4u)) {
            wr16(pad + 4u, dir);
            fprintf(stdout, "shaolin: player %u style cursor %s\n", p, (lit & bit) ? "BOSS" : "back"); fflush(stdout);
        }
    } else if (lit & bit) pick |= bit;                       /* confirmed on BOSS */
    wr8(ST_LIT, lit); wr8(ST_PICK, pick);
}

void __real_func_8005C728(CPUState *cpu);
void __wrap_func_8005C728(CPUState *cpu) {                    /* memset; first call of the style cursor */
    if ((cpu->pc == 0u || cpu->pc == 0x8005C728u) && cpu->gpr[31] == STYLE_FN_RA && psel() &&
        rd32(STYLE_FN_JAL) == JAL(0x8005C728u))
        style_frame(cpu);
    __real_func_8005C728(cpu);
}

void __real_func_80014E18(CPUState *cpu);
void sh_gauntlet_load(void);   /* sh_gauntlet.c: who starts a Gauntlet */
void __wrap_func_80014E18(CPUState *cpu) {                    /* load the fight's data */
    if ((cpu->pc == 0u || cpu->pc == LOAD_FN) && psel() && sh_versus_menu()) {
        const uint8_t pick = rd8(ST_PICK) | rd8(ST_LIT);      /* lit at the end: Cross was taken on BOSS */
        for (uint32_t p = 0; p < 8u; p++)
            if (pick & (1u << p)) {
                fprintf(stdout, "shaolin: fighter slot %u takes the boss style (was %u)\n", p, rd8(SETUP_STYLE + p)); fflush(stdout);
                wr8(SETUP_STYLE + p, BOSS_STYLE);
            }
        wr8(ST_LIT, 0); wr8(ST_PICK, 0); wr32(ST_STRUCT, 0);   /* the next Player Select starts afresh */
    }
    if (cpu->pc == 0u || cpu->pc == LOAD_FN) sh_gauntlet_load();
    __real_func_80014E18(cpu);
}

/* Every VBlank: away from Player Select and its fights, no choice is left over. */
void sh_boss_vblank(void) {
    if (!g_psx_ram) return;
    const uint32_t mod = rd32(MODULE_SLOT);
    if (mod != PSEL_MODULE && mod != 4u && mod != 6u && (rd8(ST_LIT) | rd8(ST_PICK) | rd32(ST_STRUCT))) {
        wr8(ST_LIT, 0); wr8(ST_PICK, 0); wr32(ST_STRUCT, 0);
    }
}

/* The style name on the one-player screen (0x801AB274, player 0's cursor at its a0 + 0x10, kept
 * in s6): Boss while BOSS is lit, centred by the game's own width rule (0x80020C18) as the
 * game centres the name it measured. */
void sh_boss_font(CPUState *cpu) {
    if (cpu->gpr[31] != NAME_CALL_RA || !psel() || !sh_versus_menu() || !(rd8(ST_LIT) & 1u)) return;
    if ((cpu->gpr[22] & 0x1FFFFFu) != rd32(ST_STRUCT)) return;
    const uint32_t old = cpu->gpr[6], ra = cpu->gpr[31], name = 0x80000000u | ST_NAME;
    uint32_t save[32]; memcpy(save, cpu->gpr, sizeof save);
    const int w_old = (int16_t)psx_mod_call_guest(cpu, WIDTH_FN, ra, old, 0, 0, 0);
    const int w_new = (int16_t)psx_mod_call_guest(cpu, WIDTH_FN, ra, name, 0, 0, 0);
    memcpy(cpu->gpr, save, sizeof save);
    cpu->gpr[4] = (uint32_t)(int32_t)((int16_t)cpu->gpr[4] + w_old / 2 - w_new / 2);
    cpu->gpr[6] = name;
}
/* The OK? screen's style names. Two players: player 1's at x 161 (0x801B1920, cursor at its
 * struct + 0x10), player 2's ending at x 192 (0x801B2308, struct + 0x12; x = 192 - 8 a letter).
 * The other screens' names (0x801B3CDC) keep 2 * player at sp + 92. */
#define OK_NAME_P1_RA 0x801B1928u
#define OK_NAME_P2_RA 0x801B2310u
void sh_boss_font_ok(CPUState *cpu) {
    const uint32_t ra = cpu->gpr[31];
    if ((ra != OK_NAME_RA && ra != OK_NAME_P1_RA && ra != OK_NAME_P2_RA) || !psel() || !sh_versus_menu()) return;
    const uint32_t p = ra == OK_NAME_P1_RA ? 0u : ra == OK_NAME_P2_RA ? 1u : rd32(cpu->gpr[29] + 92u) / 2u, a2 = cpu->gpr[6];
    if (p > 7u || !(rd8(ST_LIT) & (1u << p))) return;
    for (uint32_t s = 0; s <= LAST_STYLE; s++)
        if (rd32(STYLE_NAMES + 4u * s) == a2) {
            if (ra == OK_NAME_P2_RA) {
                int n = 0; while (n < 64 && rd8(a2 + (uint32_t)n)) n++;
                cpu->gpr[4] = (uint32_t)(int32_t)((int16_t)cpu->gpr[4] + 8 * (n - 4));
            }
            cpu->gpr[6] = 0x80000000u | ST_NAME;
            return;
        }
}

/* ---- Drawing, while the GPU reads the game's packets ------------------------------------------ */
#define ICON_TPAGE   0x000Fu
#define FRAME_W      240
#define FRAME_H      40
#define ICON         32
#define ICON_STEP    36
#define SHIFT        18                          /* half a step: seven icons where six were */
#define PANEL_W      128
#define PANEL_H      112

#define SAVE_MAX 128
static struct { uint32_t a, v; } s_saved[SAVE_MAX];
static int s_nsaved;
static uint8_t s_drawn;                         /* rows whose seventh icon is in this walk */
static void patch(uint32_t a, uint32_t v) {
    if (s_nsaved >= SAVE_MAX) return;
    s_saved[s_nsaved].a = a; s_saved[s_nsaved].v = rd32(a); s_nsaved++;
    wr32(a, v);
}
static uint32_t xy(int x, int y) { return ((uint32_t)(uint16_t)y << 16) | (uint16_t)x; }
static int px(uint32_t w) { return (int16_t)(w & 0xFFFFu); }
static int py(uint32_t w) { return (int16_t)(w >> 16); }
static uint32_t rgb(int r, int g, int b) { return (uint32_t)(r & 0xFF) | ((uint32_t)(g & 0xFF) << 8) | ((uint32_t)(b & 0xFF) << 16); }
static uint32_t dim(uint32_t c, int k) {      /* colour * k / 128 */
    return rgb((int)(c & 0xFF) * k / 128, (int)((c >> 8) & 0xFF) * k / 128, (int)((c >> 16) & 0xFF) * k / 128);
}

/* A textured quad like the template packet at t, its x from x0 to x1 and u from u0 to u1. */
static void piece(uint32_t t, int x0, int x1, int u0, int u1) {
    const int y0 = py(rd32(t + 4u)), y1 = py(rd32(t + 20u));
    const uint32_t v0 = (rd32(t + 8u) >> 8) & 0xFFu, v1 = (rd32(t + 24u) >> 8) & 0xFFu;
    gpu_write_gp0(rd32(t));
    gpu_write_gp0(xy(x0, y0)); gpu_write_gp0((rd32(t + 8u) & 0xFFFF0000u) | (v0 << 8) | (uint32_t)u0);
    gpu_write_gp0(xy(x1, y0)); gpu_write_gp0((rd32(t + 16u) & 0xFFFF0000u) | (v0 << 8) | (uint32_t)u1);
    gpu_write_gp0(xy(x0, y1)); gpu_write_gp0((v1 << 8) | (uint32_t)u0);
    gpu_write_gp0(xy(x1, y1)); gpu_write_gp0((v1 << 8) | (uint32_t)u1);
}
static void rect(int x, int y, int w, int h, uint32_t c) {
    gpu_write_gp0(0x60000000u | c); gpu_write_gp0(xy(x, y)); gpu_write_gp0(xy(w, h));
}
/* BOSS, 5 x 7 a letter, one pixel apart: 23 x 7. */
static const uint8_t L_B[7] = {0x1E, 0x1B, 0x1B, 0x1E, 0x1B, 0x1B, 0x1E};
static const uint8_t L_O[7] = {0x0E, 0x1B, 0x1B, 0x1B, 0x1B, 0x1B, 0x0E};
static const uint8_t L_S[7] = {0x0F, 0x18, 0x18, 0x0E, 0x03, 0x03, 0x1E};
static void boss_word(int x, int y, int scale, uint32_t c) {
    const uint8_t *letters[4] = {L_B, L_O, L_S, L_S};
    for (int l = 0; l < 4; l++, x += 6 * scale)
        for (int r = 0; r < 7; r++) {
            const uint8_t bits = letters[l][r];
            for (int b = 4; b >= 0; ) {                       /* runs of set pixels, left to right */
                if (!(bits & (1u << b))) { b--; continue; }
                int e = b; while (e >= 0 && (bits & (1u << e))) e--;
                rect(x + (4 - b) * scale, y + r * scale, (b - e) * scale, scale, c);
                b = e;
            }
        }
}

/* The seventh icon: a figure like the other six, the BOSS silhouette (art/boss_icon.png, made
 * into sh_boss_icon_mask by tools/make_boss_art.py). The icons are 4-bit, 32 x 32, in the page at
 * VRAM x 960; this one is put together from them each walk and goes in at texel (0x80, 0x58),
 * eight halfwords by 32 rows the page leaves empty, then what was there goes back with the
 * picture's (sh_boss_end). Its background is, pixel by pixel, the colour most of the six have
 * there that is not a figure colour (5 to 8); the figure takes theirs (7, edge 6). Drawn with the
 * row's or badge's own palette, it is coloured as the others are. */
#define ICON_PAGE_X  960
#define ICON_U       0x80u
#define ICON_V       0x58u
#define ICON_HW      (ICON / 4)                   /* halfwords a row */
static uint16_t s_icon[ICON_HW * ICON], s_icon_saved[ICON_HW * ICON];
static int s_icon_live;
static int texel(const uint16_t *vram, int u, int v) {
    return (vram[v * 1024 + ICON_PAGE_X + u / 4] >> ((u & 3) * 4)) & 0xF;
}
static void icon_upload(const uint16_t *px) {
    gpu_write_gp0(0x01000000u);
    gpu_write_gp0(0xA0000000u);
    gpu_write_gp0(xy(ICON_PAGE_X + (int)ICON_U / 4, (int)ICON_V)); gpu_write_gp0(xy(ICON_HW, ICON));
    for (int i = 0; i < ICON_HW * ICON; i += 2) gpu_write_gp0((uint32_t)px[i] | ((uint32_t)px[i + 1] << 16));
    gpu_write_gp0(0x01000000u);
}
static int icon_ready(void) {
    if (s_icon_live) return 1;
    const uint16_t *vram = gpu_get_vram();
    if (!vram) return 0;
    static const uint8_t src[6][2] = {{0, 0x58}, {0, 0x78}, {0, 0x98}, {0x20, 0x58}, {0x20, 0x78}, {0x20, 0x98}};
    memset(s_icon, 0, sizeof s_icon);
    for (int y = 0; y < ICON; y++)
        for (int x = 0; x < ICON; x++) {
            int n[16] = {0}, best = 14;
            for (int i = 0; i < 6; i++) n[texel(vram, src[i][0] + x, src[i][1] + y)]++;
            for (int c = 5; c <= 8; c++) n[c] = 0;
            for (int c = 0; c < 16; c++) if (n[c] > n[best]) best = c;
            const uint8_t m = sh_boss_icon_mask[y * ICON + x];
            const int c = m == 2 ? 7 : m == 1 ? 6 : best;
            s_icon[y * ICON_HW + x / 4] |= (uint16_t)(c << ((x & 3) * 4));
        }
    for (int r = 0; r < ICON; r++)
        memcpy(s_icon_saved + r * ICON_HW, vram + (ICON_V + r) * 1024 + ICON_PAGE_X + ICON_U / 4, ICON_HW * 2);
    icon_upload(s_icon);
    s_icon_live = 1;
    return 1;
}
/* The seventh icon at (x, y), as the template icon at t is drawn (its palette and page), lit or dim. */
static void boss_icon(uint32_t t, int x, int y, int lit) {
    if (!icon_ready()) return;
    const uint32_t k = lit ? 0x80u : 0x40u;
    gpu_write_gp0((rd32(t) & 0xFF000000u) | (k * 0x010101u));
    gpu_write_gp0(xy(x, y));               gpu_write_gp0((rd32(t + 8u) & 0xFFFF0000u) | (ICON_V << 8) | ICON_U);
    gpu_write_gp0(xy(x + ICON, y));        gpu_write_gp0((rd32(t + 16u) & 0xFFFF0000u) | (ICON_V << 8) | (ICON_U + ICON));
    gpu_write_gp0(xy(x, y + ICON));        gpu_write_gp0(((ICON_V + ICON) << 8) | ICON_U);
    gpu_write_gp0(xy(x + ICON, y + ICON)); gpu_write_gp0(((ICON_V + ICON) << 8) | (ICON_U + ICON));
}

/* The big picture's place: the BOSS picture (art/boss_style.png, made into sh_boss_art.h by
 * tools/make_boss_art.py). It goes into VRAM just before it is drawn, as 15-bit colour at
 * (832, 340), an area Player Select leaves empty, and what was there goes back at the end of
 * the walk, so the game's VRAM is as it was every frame. */
#define ART_X 832
#define ART_Y 340
static uint16_t s_art_saved[SH_BOSS_ART_W * SH_BOSS_ART_H];
static int s_art_live;
static void upload(const uint16_t *px) {
    gpu_write_gp0(0x01000000u);                                       /* texture cache */
    gpu_write_gp0(0xA0000000u); gpu_write_gp0(xy(ART_X, ART_Y)); gpu_write_gp0(xy(SH_BOSS_ART_W, SH_BOSS_ART_H));
    for (int i = 0; i < SH_BOSS_ART_W * SH_BOSS_ART_H; i += 2) gpu_write_gp0((uint32_t)px[i] | ((uint32_t)px[i + 1] << 16));
    gpu_write_gp0(0x01000000u);
}
static void boss_panel(int x, int y) {
    if (!s_art_live) {
        const uint16_t *vram = gpu_get_vram();
        if (!vram) return;
        for (int r = 0; r < SH_BOSS_ART_H; r++)
            memcpy(s_art_saved + r * SH_BOSS_ART_W, vram + (ART_Y + r) * 1024 + ART_X, SH_BOSS_ART_W * 2);
        s_art_live = 1;
    }
    upload(sh_boss_art);
    const uint32_t tpage = (ART_X / 64) | ((ART_Y / 256) << 4) | (2u << 7);   /* 15-bit */
    const uint32_t v0 = ART_Y % 256, v1 = v0 + SH_BOSS_ART_H, u1 = SH_BOSS_ART_W;
    gpu_write_gp0(0x2D808080u);
    gpu_write_gp0(xy(x, y));                     gpu_write_gp0((v0 << 8));
    gpu_write_gp0(xy(x + PANEL_W, y));           gpu_write_gp0((tpage << 16) | (v0 << 8) | u1);
    gpu_write_gp0(xy(x, y + PANEL_H));           gpu_write_gp0((v1 << 8));
    gpu_write_gp0(xy(x + PANEL_W, y + PANEL_H)); gpu_write_gp0((v1 << 8) | u1);
}
/* Before the runtime's end of the walk (sh_ghost.c): VRAM under the picture as it was. */
void sh_boss_end(void) {
    if (s_icon_live) { icon_upload(s_icon_saved); s_icon_live = 0; }
    if (!s_art_live) return;
    upload(s_art_saved);
    s_art_live = 0;
}

#define BADGE_CLUT 0x406Du
#define SIGN_TPAGE 0x000Eu
/* The player whose packet this is, if that player is on BOSS (the OK? screen draws from them). */
static int badge_player(uint32_t a, uint32_t lit) {
    a &= 0x1FFFFFu;
    if (a < PRIM_BASE || a >= PRIM_BASE + 8u * PRIM_STRIDE) return -1;
    const uint32_t p = (a - PRIM_BASE) / PRIM_STRIDE;
    return (lit >> p) & 1u ? (int)p : -1;
}
/* A sign: the plank's ends and its clean middle column stretched (the grain runs across), and
 * BOSS in the signs' ink. Drunken Boxing's sign is at u 0x40, v 0xE0. */
static void boss_sign(uint32_t t, int x, int y) {
    const uint32_t clut = rd32(t + 8u) & 0xFFFF0000u, tp = rd32(t + 16u) & 0xFFFF0000u;
    static const int cut[3][4] = {{0, 9, 0, 9}, {9, 55, 29, 37}, {55, 64, 55, 64}};   /* x0 x1 u0 u1 */
    for (int i = 0; i < 3; i++) {
        const int x0 = x + cut[i][0], x1 = x + cut[i][1];
        const uint32_t u0 = 0x40u + (uint32_t)cut[i][2], u1 = 0x40u + (uint32_t)cut[i][3], v0 = 0xE0u, v1 = 0xFFu;
        gpu_write_gp0(0x2D808080u);
        gpu_write_gp0(xy(x0, y));      gpu_write_gp0(clut | (v0 << 8) | u0);
        gpu_write_gp0(xy(x1, y));      gpu_write_gp0(tp | (v0 << 8) | u1);
        gpu_write_gp0(xy(x0, y + 31)); gpu_write_gp0((v1 << 8) | u0);
        gpu_write_gp0(xy(x1, y + 31)); gpu_write_gp0((v1 << 8) | u1);
    }
    boss_word(x + 9, y + 9, 2, rgb(0x48, 0x28, 0xA0));
}

static int frame_row(int fx, int fy, uint32_t now) {   /* the player whose row's frame is here */
    for (int p = 0; p < 8; p++)
        if (now - s_row[p].vbl <= 2u && s_row[p].x == fx && s_row[p].y == fy) return p;
    return -1;
}

/* Every non-empty ordering-table node, just before the GPU takes its words (sh_ghost.c). */
void sh_boss_node(uint32_t addr, uint32_t wc) {
    if (!psel() || !sh_versus_menu()) return;
    const uint32_t now = rd32(VBLANKS), lit = rd8(ST_LIT);
    for (uint32_t i = 0; i + 9u <= wc; ) {
        const uint32_t p = addr + 4u + i * 4u, w0 = rd32(p), cmd = w0 >> 24;
        if (cmd < 0x2Cu || cmd > 0x2Fu) { i++; continue; }
        const uint32_t tpage = (rd32(p + 16u) >> 16) & 0x1FFu;
        const int x0 = px(rd32(p + 4u)), y0 = py(rd32(p + 4u)), x1 = px(rd32(p + 12u)), y2 = py(rd32(p + 20u));
        const int u0 = (int)(rd32(p + 8u) & 0xFFu), v0 = (int)((rd32(p + 8u) >> 8) & 0xFFu), u1 = (int)(rd32(p + 16u) & 0xFFu);
        const int w = x1 - x0, h = y2 - y0;
        if (tpage == ICON_TPAGE && w == FRAME_W && h == FRAME_H && u0 == 0 && v0 == 0x30 && u1 == FRAME_W) {
            /* The frame, or its shadow 4 pixels down-right: three pieces, 36 pixels wider. */
            const int shadow = (w0 & 0xFFFFFFu) == 0x202020u && cmd == 0x2Eu;
            const int fx = x0 - (shadow ? 4 : 0), fy = y0 - (shadow ? 4 : 0);
            if (frame_row(fx, fy, now) >= 0 && fx - SHIFT >= 0 && fx - SHIFT + FRAME_W + ICON_STEP <= 320) {
                const int nx = x0 - SHIFT;
                piece(p, nx + 192, nx + 228, 156, 192);          /* a hole and its edges, again */
                piece(p, nx + 228, nx + 276, 192, 240);          /* the last hole and the right end */
                patch(p + 12u, xy(nx + 192, y0)); patch(p + 28u, xy(nx + 192, y2));
                patch(p + 4u, xy(nx, y0));        patch(p + 20u, xy(nx, y2));
                patch(p + 16u, (rd32(p + 16u) & 0xFFFFFF00u) | 192u);
                patch(p + 32u, (rd32(p + 32u) & 0xFFFFFF00u) | 192u);
            }
        } else if (badge_player(p, lit) >= 0 && tpage == ICON_TPAGE && w == ICON && h == ICON && (rd32(p + 8u) >> 16) == BADGE_CLUT) {
            /* The OK? screen's badge icon of a player on BOSS. */
            boss_icon(p, x0, y0, 1);
            for (uint32_t k = 0; k < 9u; k++) patch(p + 4u * k, 0u);
        } else if (badge_player(p, lit) >= 0 && tpage == SIGN_TPAGE && w == 64 && h == 32) {
            /* Its sign: a blank plank (the Drunken Boxing sign's clean columns) and BOSS. */
            boss_sign(p, x0, y0);
            for (uint32_t k = 0; k < 9u; k++) patch(p + 4u * k, 0u);
        } else if (tpage == ICON_TPAGE && w == ICON && h == ICON && (v0 == 0x58 || v0 == 0x78 || v0 == 0x98) && (u0 == 0 || u0 == 0x20)) {
            /* An icon: which row and which place in it. */
            for (int pl = 0; pl < 8; pl++) {
                if (now - s_row[pl].vbl > 2u || s_row[pl].y + 4 != y0) continue;
                const int d = x0 - (s_row[pl].x + 14);
                if (d < 0 || d % ICON_STEP || d / ICON_STEP > LAST_STYLE) continue;
                if (s_row[pl].x - SHIFT < 0 || s_row[pl].x - SHIFT + FRAME_W + ICON_STEP > 320) break;
                if (!(s_drawn & (1u << pl))) {                   /* above the frame, before the six */
                    s_drawn |= (uint8_t)(1u << pl);
                    boss_icon(p, s_row[pl].x + 14 - SHIFT + (LAST_STYLE + 1) * ICON_STEP, y0, (lit >> pl) & 1u);
                }
                patch(p + 4u, xy(x0 - SHIFT, y0));  patch(p + 12u, xy(x1 - SHIFT, y0));
                patch(p + 20u, xy(x0 - SHIFT, y2)); patch(p + 28u, xy(x1 - SHIFT, y2));
                if (((lit >> pl) & 1u) && (w0 & 0xFFu) == 0x80u) patch(p, (w0 & 0xFF000000u) | 0x404040u);
                break;
            }
        } else if (w == PANEL_W && h == PANEL_H && ((tpage >> 7) & 3u) == 1u && lit) {
            /* The one-player screen's big picture: the card instead, if its player is on BOSS. */
            int pl = -1;
            for (int q = 0; q < 8; q++) if (now - s_row[q].vbl <= 2u) { if (pl >= 0) { pl = -2; break; } pl = q; }
            if (pl >= 0 && ((lit >> pl) & 1u)) {
                boss_panel(x0, y0);
                for (uint32_t k = 0; k < 9u; k++) patch(p + 4u * k, 0u);   /* GP0 NOPs */
            }
        }
        i += 9u;
    }
}

/* After the runtime's end of the walk: the game's packets as they were. */
void sh_boss_restore(void) {
    while (s_nsaved > 0) { s_nsaved--; wr32(s_saved[s_nsaved].a, s_saved[s_nsaved].v); }
    s_drawn = 0;
}
