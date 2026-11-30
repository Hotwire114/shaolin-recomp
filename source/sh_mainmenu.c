/* Shaolin Recomp: the game's main menu gets a QUIT row, and asks for the story camera.
 * LGPL-2.1-or-later. Original author code. No game art or text is included: every letter is
 * drawn from the game's own textures, at run time.
 *
 * The main menu (title module, ID 0x10 at 0x801A13D8) draws its four rows NEW GAME, CONTINUE,
 * VERSUS, OPTION as ready-made word pictures: one GP0 0x2C quad each, 176 x 16 at x 0x48,
 * y 0x98 + 16 * row, texture page 0x000A (4-bit, VRAM x 640), CLUT 0x78AD, word rows
 * v 0x58 / 0x68 / 0x78 / 0x98; the lit row is drawn at colour 0x80, the others at 0x30. Behind
 * them, one semi-transparent quad (0x2E, CLUT 0x78AE) from y 0x99 to 0xD9 is the box. The cursor
 * is the byte at 0x801DC2EC: 0, 1, 2, then 4 for OPTION (3 is TIME ATTACK, skipped here).
 *
 * QUIT: a fifth row. The box quad is made one row taller while the GPU reads it (put back when
 * the walk ends, so the game's memory is unchanged), and QUIT is drawn after the menu, letter by
 * letter from the game's own word pictures: U, I, T from CONTINUE, and Q as CONTINUE's O with
 * the leg of PRACTICE's R (a word the PAL menu never shows) for its tail. Down from OPTION, or
 * Up from NEW GAME, selects it (the game's cursor stays on OPTION, drawn unlit); Cross closes
 * the game the way the window's close button does.
 *
 * Story camera: Cross on NEW GAME or CONTINUE first asks TOP-DOWN or THIRD PERSON in the same
 * box: the four words are hidden, CAMERA is drawn from the menu's own letters, and the two
 * choices with the game's font routine (0x80020AB0, the font of the Option screen; its texture
 * stays loaded on the main menu), called just before the game links its 2D lists (0x80020910).
 * Cross takes the choice (saved for next time in launcher.ini), then hands the game its Cross;
 * Triangle or Circle goes back to the menu. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "cpu_state.h"

extern uint8_t *g_psx_ram;
extern int g_sh_camera_third;                 /* sh_camera.c */
void sh_set_camera_third(int on);
void gpu_write_gp0(uint32_t word);
void sh_window_quit(void);                     /* sh_window.cpp */
uint32_t psx_mod_call_guest(CPUState *cpu, uint32_t function, uint32_t return_address,
                            uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);

#define MODULE_SLOT  0x001A13D8u
#define MENU_MODULE  0x10u
#define CURSOR       0x001DC2ECu
#define CUR_OPTION   4                          /* 3 is TIME ATTACK, which the PAL menu skips */
#define VBLANKS      0x0006197Cu
#define WORD_CLUT    0x78ADu
#define BOX_CLUT     0x78AEu
#define WORD_TPAGE   0x000Au
#define LIT          0x808080u
#define DIM          0x303030u
#define ROW_Y(r)     (0x98 + 16 * (r))
#define FONT_FN      0x80020AB0u
#define LINK_FN      0x80020910u
#define FONT_LIT     0x80007FEFu
#define FONT_DIM     0x80007FF4u
#define TEXT_BASE    0x0000F600u               /* RAM below the game's code; pc_menu uses F000-F47F */

#define BTN_UP 0x0010u
#define BTN_DOWN 0x0040u
#define BTN_TRIANGLE 0x1000u
#define BTN_CIRCLE 0x2000u
#define BTN_CROSS 0x4000u

static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFCu), 4); return v; }
static void wr32(uint32_t a, uint32_t v) { memcpy(g_psx_ram + (a & 0x1FFFFCu), &v, 4); }
static uint32_t vblanks(void) { return rd32(VBLANKS); }
static int menu_module(void) { return g_psx_ram && rd32(MODULE_SLOT) == MENU_MODULE; }

static uint32_t s_menu_vbl = 0x80000000u;      /* last walk that drew the OPTION word */
static int menu_visible(void) { return menu_module() && vblanks() - s_menu_vbl <= 6u; }

static int quit_sel;                            /* QUIT is the lit row */
static int popup, cam_row;                      /* the camera question; 1 = THIRD PERSON */

/* ---- Letters: (u, v, width) in the word pictures; 16 texels tall from v ---- */
typedef struct { uint8_t u, v, w; } Glyph;
static const Glyph G_C = {52, 0x68, 10}, G_O = {62, 0x68, 10}, G_T = {82, 0x68, 10}, G_I = {92, 0x68, 4},
                   G_U = {106, 0x68, 10}, G_E = {116, 0x68, 9}, G_R = {61, 0xA8, 10}, G_A = {71, 0xA8, 10},
                   G_M = {107, 0x58, 10};
static const Glyph G_QTAIL = {66, 0xA8 + 10, 5};   /* R's leg, rows 10-12 of PRACTICE */

static void quad(int x, int y, int w, int h, int u, int v, uint32_t colour) {
    gpu_write_gp0(0x2C000000u | colour);
    gpu_write_gp0(((uint32_t)(uint16_t)y << 16) | (uint16_t)x);
    gpu_write_gp0(((uint32_t)WORD_CLUT << 16) | ((uint32_t)v << 8) | (uint32_t)u);
    gpu_write_gp0(((uint32_t)(uint16_t)y << 16) | (uint16_t)(x + w));
    gpu_write_gp0(((uint32_t)WORD_TPAGE << 16) | ((uint32_t)v << 8) | (uint32_t)(u + w));
    gpu_write_gp0(((uint32_t)(uint16_t)(y + h) << 16) | (uint16_t)x);
    gpu_write_gp0(((uint32_t)(v + h) << 8) | (uint32_t)u);
    gpu_write_gp0(((uint32_t)(uint16_t)(y + h) << 16) | (uint16_t)(x + w));
    gpu_write_gp0(((uint32_t)(v + h) << 8) | (uint32_t)(u + w));
}
static int word_width(const Glyph *const *g, int n) { int w = 0; for (int i = 0; i < n; i++) w += g[i]->w; return w; }
static void draw_word(const Glyph *const *g, int n, int y, uint32_t colour, int q_tail) {
    int x = 160 - word_width(g, n) / 2;
    for (int i = 0; i < n; i++) {
        quad(x, y, g[i]->w, 16, g[i]->u, g[i]->v, colour);
        if (q_tail && i == 0) quad(x + 6, y + 11, G_QTAIL.w, 3, G_QTAIL.u, G_QTAIL.v, colour);
        x += g[i]->w;
    }
}

/* ---- Packets, while the GPU reads them ------------------------------------- */
#define SAVE_MAX 64
static struct { uint32_t a, v; } s_saved[SAVE_MAX];
static int s_nsaved;
static void patch(uint32_t a, uint32_t v) {
    if (s_nsaved >= SAVE_MAX) return;
    s_saved[s_nsaved].a = a; s_saved[s_nsaved].v = rd32(a); s_nsaved++;
    wr32(a, v);
}
static void set_y(uint32_t a, int y) { patch(a, (rd32(a) & 0xFFFFu) | ((uint32_t)(uint16_t)y << 16)); }
static void set_x(uint32_t a, int x) { patch(a, (rd32(a) & 0xFFFF0000u) | (uint16_t)x); }

/* Every non-empty ordering-table node (sh_ghost.c, before the GPU reads its words). */
void sh_mm_node(uint32_t addr, uint32_t wc) {
    if (!menu_module()) return;
    const int shown = menu_visible();
    for (uint32_t i = 0; i + 9u <= wc; ) {
        const uint32_t p = addr + 4u + i * 4u, w0 = rd32(p), cmd = w0 >> 24;
        if (cmd != 0x2Cu && cmd != 0x2Eu) { i++; continue; }
        const uint32_t clut = rd32(p + 8u) >> 16, tpage = (rd32(p + 16u) >> 16) & 0x1FFu;
        const uint32_t xy0 = rd32(p + 4u), v0 = (rd32(p + 8u) >> 8) & 0xFFu;
        if (cmd == 0x2Eu && clut == BOX_CLUT && xy0 == ((0x99u << 16) | 0x48u) && shown) {
            set_y(p + 20u, 0xE9); set_y(p + 28u, 0xE9);                     /* one row taller */
            if (popup) { set_x(p + 4u, 0x38); set_x(p + 20u, 0x38); set_x(p + 12u, 0x108); set_x(p + 28u, 0x108); }
        } else if (cmd == 0x2Cu && clut == WORD_CLUT && tpage == WORD_TPAGE && (xy0 & 0xFFFFu) == 0x48u) {
            if (v0 == 0x98u) s_menu_vbl = vblanks();
            if (shown && popup) for (uint32_t k = 0; k < 9u; k++) patch(p + 4u * k, 0u);   /* GP0 NOPs */
            else if (shown && quit_sel && v0 == 0x98u) patch(p, 0x2C000000u | DIM);        /* OPTION unlit */
        }
        i += 9u;
    }
}

/* The end of the walk: our rows, after the game's (sh_ghost.c, before the runtime's end). */
void sh_mm_draw(void) {
    if (!menu_visible()) return;
    static const Glyph *const quit[] = {&G_O, &G_U, &G_I, &G_T};
    static const Glyph *const camera[] = {&G_C, &G_A, &G_M, &G_E, &G_R, &G_A};
    if (popup) draw_word(camera, 6, ROW_Y(0), LIT, 0);
    else draw_word(quit, 4, ROW_Y(4), quit_sel ? LIT : DIM, 1);
}
/* After the runtime's end: the game's packets as they were. */
void sh_mm_restore(void) {
    while (s_nsaved > 0) { s_nsaved--; wr32(s_saved[s_nsaved].a, s_saved[s_nsaved].v); }
}

/* ---- The two choices, in the game's font ------------------------------------ */
static int text_width(const char *s) {               /* the game's rule (0x80020C18) */
    int w = 0;
    for (; *s; s++) { if (*s == 'I') w -= 8; w += 16; }
    return w;
}
void __real_func_80020910(CPUState *cpu);
void __wrap_func_80020910(CPUState *cpu) {
    if ((cpu->pc == 0u || cpu->pc == LINK_FN) && popup && menu_visible()) {
        static const char *rows[2] = {"TOP-DOWN", "THIRD PERSON"};
        uint32_t save[32]; memcpy(save, cpu->gpr, sizeof save);
        const uint32_t ra = cpu->gpr[31];
        for (int r = 0; r < 2; r++) {
            const uint32_t a = TEXT_BASE + 32u * (uint32_t)r;
            memset(g_psx_ram + a, 0, 32); memcpy(g_psx_ram + a, rows[r], strlen(rows[r]));
            psx_mod_call_guest(cpu, FONT_FN, ra, (uint32_t)(160 - text_width(rows[r]) / 2), (uint32_t)(ROW_Y(1) + 3 + 21 * r),
                               0x80000000u | a, r == cam_row ? FONT_LIT : FONT_DIM);
        }
        memcpy(cpu->gpr, save, sizeof save);
    }
    __real_func_80020910(cpu);
}

/* ---- Input: pad 1, before the game sees it (pc_menu.c) ---------------------- */
static void save_camera(int third) {
    char exe[MAX_PATH], ini[MAX_PATH]; GetModuleFileNameA(NULL, exe, MAX_PATH);
    char *s = strrchr(exe, '\\'); if (s) *s = 0; s = strrchr(exe, '\\'); if (s) *s = 0;
    snprintf(ini, sizeof ini, "%s\\launcher.ini", exe);
    WritePrivateProfileStringA("options", "camera", third ? "1" : "0", ini);
}
uint16_t sh_mm_pad(uint16_t buttons) {
    static uint16_t last = 0xFFFFu, swallowed;
    static int inject;
    if (!menu_visible()) { quit_sel = popup = inject = 0; last = buttons; swallowed = 0; return buttons; }
    const uint16_t held = (uint16_t)~buttons, pressed = (uint16_t)(held & last);   /* active-low */
    last = buttons;
    swallowed &= held;
    if (inject) {                       /* the game's Cross after the camera choice: 3 frames held, 3 released */
        inject--;
        return inject >= 3 ? (uint16_t)((buttons | swallowed) & ~BTN_CROSS) : (uint16_t)(buttons | swallowed | BTN_CROSS);
    }
    const int cursor = g_psx_ram[CURSOR];
    if (popup) {
        if (pressed & (BTN_UP | BTN_DOWN)) cam_row = !cam_row;
        if (pressed & BTN_CROSS) {
            popup = 0; sh_set_camera_third(cam_row); save_camera(cam_row); inject = 6;
        } else if (pressed & (BTN_TRIANGLE | BTN_CIRCLE)) popup = 0;
        swallowed |= held;
    } else if (quit_sel) {
        if (pressed & BTN_CROSS) sh_window_quit();
        else if (pressed & BTN_UP) quit_sel = 0;
        else if (pressed & BTN_DOWN) { quit_sel = 0; g_psx_ram[CURSOR] = 0; }
        swallowed |= held;
    } else if (cursor == CUR_OPTION && (pressed & BTN_DOWN)) { quit_sel = 1; swallowed |= BTN_DOWN; }
    else if (cursor == 0 && (pressed & BTN_UP)) { quit_sel = 1; g_psx_ram[CURSOR] = CUR_OPTION; swallowed |= BTN_UP; }
    else if ((cursor == 0 || cursor == 1) && (pressed & BTN_CROSS)) {
        popup = 1; cam_row = g_sh_camera_third ? 1 : 0; swallowed |= BTN_CROSS;
    }
    return (uint16_t)(buttons | swallowed);
}
