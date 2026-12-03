/* Shaolin Recomp: the game's main menu gets a QUIT row, and asks for the story camera.
 * LGPL-2.1-or-later. Original author code. No game art or text is included: every letter is
 * drawn from the game's own textures, at run time.
 *
 * The main menu (title module, ID 0x10 at 0x801A13D8) draws its four rows NEW GAME, CONTINUE,
 * VERSUS, OPTION as ready-made word pictures: one GP0 0x2C quad each, 176 x 16 at x 0x48,
 * y 0x98 + 16 * row, texture page 0x000A (4-bit, VRAM x 640), CLUT 0x78AD, word rows
 * v 0x58 / 0x68 / 0x78 / 0x98; the lit row is drawn at colour 0x80, the others at 0x30. Behind
 * them, one semi-transparent quad (0x2E, CLUT 0x78AE) from y 0x99 to 0xD9 is the box. The cursor
 * is the byte at 0x801DC2EC: 0, 1, 2, 3 TIME ATTACK, 4 OPTION. The row count at 0x801DC2ED is 4
 * (the cursor skips 3) until the game's unlock flags 4, 8 and 0x4000 (0x80030B3C) are all set
 * with one of 0x10-0x2000 (title sub-module 0x31, 0x801DA434), then 5, TIME ATTACK fourth.
 *
 * ONLINE and QUIT: two more rows under OPTION. While the GPU reads them (put back when the walk ends,
 * so the game's memory is unchanged) the four words move up one row and the box quad grows to
 * six rows, and ONLINE and QUIT are drawn after the menu, letter by letter from the game's own
 * word pictures: O, N, I, E, U, T from CONTINUE; L as E's upright (stretched over the bars) on
 * E's bottom bar; Q as CONTINUE's O with the leg of PRACTICE's R (a word the PAL menu never
 * shows) for its tail. Down from OPTION, or Up from NEW GAME, reaches them (the game's cursor
 * stays on OPTION, drawn unlit). Cross on ONLINE leaves "online-request" beside the game and
 * closes it: the launcher, waiting for the game, then opens the online rooms. Cross on QUIT
 * closes the game the way the window's close button does.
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
#define ROWS         0x001DC2EDu               /* the menu's row count: 4, or 5 once TIME ATTACK is unlocked */
/* The game's rows: four at 0x98 + 16 r in a box from y 0x99 to 0xD9; five (TIME ATTACK shown) at
 * 0x90 + 16 r, box 0x91 to 0xE1 (seen live). ONLINE and QUIT go under OPTION at 0xC8 and 0xD8
 * either way: the game's rows move up to end just above them (16 pixels for four, 24 for five)
 * and the box runs from the first row down to 0xE9. */
static int game_rows(void) { const int n = g_psx_ram ? g_psx_ram[ROWS] : 4; return n == 5 ? 5 : 4; }
static int game_top(void) { return game_rows() == 5 ? 0x90 : 0x98; }
#define NEW_TOP      (0xC8 - 16 * game_rows())
#define LIFT         (game_top() - NEW_TOP)
#define ROW_Y(r)     (NEW_TOP + 16 * (r))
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
int sh_online_session(void);   /* shaolin_pc.c: online, the menu stays the PlayStation's own (every player's game alike) */
static int menu_module(void) { return g_psx_ram && !sh_online_session() && rd32(MODULE_SLOT) == MENU_MODULE; }

static uint32_t s_menu_vbl = 0x80000000u;      /* last walk that drew the OPTION word */
static int menu_visible(void) { return menu_module() && vblanks() - s_menu_vbl <= 6u; }

static int quit_sel;                            /* 1: ONLINE is the lit row, 2: QUIT */
static int popup, cam_row;                      /* the camera question; 1 = THIRD PERSON */

/* ---- Letters: (u, v, width) in the word pictures; 16 texels tall from v ---- */
typedef struct { uint8_t u, v, w; } Glyph;
static const Glyph G_C = {52, 0x68, 10}, G_O = {62, 0x68, 10}, G_N = {72, 0x68, 10}, G_T = {82, 0x68, 10}, G_I = {92, 0x68, 4},
                   G_U = {106, 0x68, 10}, G_E = {116, 0x68, 9}, G_R = {61, 0xA8, 10}, G_A = {71, 0xA8, 10},
                   G_M = {107, 0x58, 10};
static const Glyph G_QTAIL = {66, 0xA8 + 10, 5};   /* R's leg, rows 10-12 of PRACTICE */
static const Glyph G_L = {116, 0x68, 9};           /* drawn from E: see draw_word */

/* A w x h piece of the word pictures at (u, v), th texels tall, drawn h pixels tall. */
static void quad_s(int x, int y, int w, int h, int u, int v, int th, uint32_t colour) {
    gpu_write_gp0(0x2C000000u | colour);
    gpu_write_gp0(((uint32_t)(uint16_t)y << 16) | (uint16_t)x);
    gpu_write_gp0(((uint32_t)WORD_CLUT << 16) | ((uint32_t)v << 8) | (uint32_t)u);
    gpu_write_gp0(((uint32_t)(uint16_t)y << 16) | (uint16_t)(x + w));
    gpu_write_gp0(((uint32_t)WORD_TPAGE << 16) | ((uint32_t)v << 8) | (uint32_t)(u + w));
    gpu_write_gp0(((uint32_t)(uint16_t)(y + h) << 16) | (uint16_t)x);
    gpu_write_gp0(((uint32_t)(v + th) << 8) | (uint32_t)u);
    gpu_write_gp0(((uint32_t)(uint16_t)(y + h) << 16) | (uint16_t)(x + w));
    gpu_write_gp0(((uint32_t)(v + th) << 8) | (uint32_t)(u + w));
}
static void quad(int x, int y, int w, int h, int u, int v, uint32_t colour) { quad_s(x, y, w, h, u, v, h, colour); }
static int word_width(const Glyph *const *g, int n) { int w = 0; for (int i = 0; i < n; i++) w += g[i]->w; return w; }
static void draw_word(const Glyph *const *g, int n, int y, uint32_t colour, int q_tail) {
    int x = 160 - word_width(g, n) / 2;
    for (int i = 0; i < n; i++) {
        if (g[i] == &G_L) {
            /* E (rows 3-12 of its cell): the outline row 3, its upright (columns 0-3 of row 6,
             * between the bars) stretched over rows 4-8, then its bottom bar, rows 9-12. */
            quad(x, y + 3, 4, 1, G_L.u, G_L.v + 3, colour);
            quad_s(x, y + 4, 4, 5, G_L.u, G_L.v + 6, 1, colour);
            quad(x, y + 9, G_L.w, 4, G_L.u, G_L.v + 9, colour);
            x += g[i]->w; continue;
        }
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
        const uint32_t box_top = (uint32_t)game_top() + 1u;
        if (cmd == 0x2Eu && clut == BOX_CLUT && xy0 == ((box_top << 16) | 0x48u) && shown) {
            set_y(p + 4u, (int)box_top - LIFT); set_y(p + 12u, (int)box_top - LIFT);   /* up with the rows, */
            set_y(p + 20u, 0xE9); set_y(p + 28u, 0xE9);                     /* and two rows taller */
            if (popup) { set_x(p + 4u, 0x38); set_x(p + 20u, 0x38); set_x(p + 12u, 0x108); set_x(p + 28u, 0x108); }
        } else if (cmd == 0x2Cu && clut == WORD_CLUT && tpage == WORD_TPAGE && (xy0 & 0xFFFFu) == 0x48u) {
            if (v0 == 0x98u) s_menu_vbl = vblanks();
            if (shown && popup) for (uint32_t k = 0; k < 9u; k++) patch(p + 4u * k, 0u);   /* GP0 NOPs */
            else if (shown) {
                for (uint32_t k = 4u; k <= 28u; k += 8u) set_y(p + k, (int)(rd32(p + k) >> 16) - LIFT);
                if (quit_sel && v0 == 0x98u) patch(p, 0x2C000000u | DIM);      /* OPTION unlit */
            }
        }
        i += 9u;
    }
}

/* The end of the walk: our rows, after the game's (sh_ghost.c, before the runtime's end). */
void sh_mm_draw(void) {
    if (!menu_visible()) return;
    static const Glyph *const online[] = {&G_O, &G_N, &G_L, &G_I, &G_N, &G_E};
    static const Glyph *const quit[] = {&G_O, &G_U, &G_I, &G_T};
    static const Glyph *const camera[] = {&G_C, &G_A, &G_M, &G_E, &G_R, &G_A};
    if (popup) draw_word(camera, 6, ROW_Y(0), LIT, 0);
    else {
        draw_word(online, 6, ROW_Y(game_rows()), quit_sel == 1 ? LIT : DIM, 0);
        draw_word(quit, 4, ROW_Y(game_rows() + 1), quit_sel == 2 ? LIT : DIM, 1);
    }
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
void sh_ach_draw(CPUState *cpu);   /* sh_achievements.c: the unlock banner */
void __wrap_func_80020910(CPUState *cpu) {
    if (cpu->pc == 0u || cpu->pc == LINK_FN) sh_ach_draw(cpu);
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
static void request_online(void) {
    char exe[MAX_PATH], req[MAX_PATH]; GetModuleFileNameA(NULL, exe, MAX_PATH);
    char *s = strrchr(exe, '\\'); if (s) *s = 0;
    snprintf(req, sizeof req, "%s\\online-request", exe);
    FILE *f = fopen(req, "wb"); if (f) { fputs("online\n", f); fclose(f); }
    sh_window_quit();
}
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
        if (pressed & BTN_CROSS) { if (quit_sel == 1) request_online(); else sh_window_quit(); }
        else if (pressed & BTN_UP) quit_sel--;
        else if (pressed & BTN_DOWN) { if (quit_sel == 1) quit_sel = 2; else { quit_sel = 0; g_psx_ram[CURSOR] = 0; } }
        swallowed |= held;
    } else if (cursor == CUR_OPTION && (pressed & BTN_DOWN)) { quit_sel = 1; swallowed |= BTN_DOWN; }
    else if (cursor == 0 && (pressed & BTN_UP)) { quit_sel = 2; g_psx_ram[CURSOR] = CUR_OPTION; swallowed |= BTN_UP; }
    else if ((cursor == 0 || cursor == 1) && (pressed & BTN_CROSS)) {
        popup = 1; cam_row = g_sh_camera_third ? 1 : 0; swallowed |= BTN_CROSS;
    }
    return (uint16_t)(buttons | swallowed);
}

/* ---- Online: straight to Versus, and no way back out --------------------------------------------
 * An online game boots like any other, so without this player 1 could pick NEW GAME and take
 * everyone into the story. Instead, while the title module (0x10) runs, the pads are a virtual
 * controller: player 1's presses Start through the logos and Press START, then, on the menu
 * (title sub-module 0x31 at 0x801D9E28, menu state 0x801DC2EB = 2, still open while 0x801DC2EA is
 * 1), Down until the cursor 0x801DC2EC is VERSUS (2) and Cross. Every real button is ignored there.
 * In Player Select (0x12), Mode Select is the screen whose state 0x801BF028 is 0 (character select
 * 2 or 3, OK? 4, the VS. screen 0x0C, seen live); Triangle there would go back to the title, so it
 * is dropped. Every other way out (a lost VS. COMPUTER's EXIT) lands on the title, which sends
 * everyone straight back to VERSUS. A fight's QUIT GAME already returns to Mode Select.
 *
 * Called from pc_menu.c's pad hook as the session applies each frame's pads (every frame,
 * replayed ones too). Each press depends only on the game's memory at that moment and the frame
 * count (held 4 frames, released 4), so every player's game sees the same presses.
 * SHAOLIN_TEST_ONLINE_FLOW=1 runs it offline too (development). */
#define SUB_SLOT      0x001D9E28u
#define TITLE_SUB     0x31u
#define TITLE_OPEN    0x001DC2EAu
#define TITLE_STATE   0x001DC2EBu
#define PSEL_MODULE   0x12u
#define PSEL_SCREEN   0x001BF028u
#define BTN_START     0x0008u
#define CUR_VERSUS    2
uint16_t sh_online_flow(int slot, uint16_t buttons) {
    if (!g_psx_ram) return buttons;
    const uint32_t mod = rd32(MODULE_SLOT);
    if (mod == MENU_MODULE) {
        if (slot != 0 || ((vblanks() >> 2) & 1u)) return 0xFFFFu;           /* active-low: all released */
        if (rd32(SUB_SLOT) == TITLE_SUB && g_psx_ram[TITLE_STATE] == 2) {
            if (!g_psx_ram[TITLE_OPEN]) return 0xFFFFu;                        /* VERSUS taken: wait */
            return (uint16_t)~(g_psx_ram[CURSOR] == CUR_VERSUS ? BTN_CROSS : BTN_DOWN);
        }
        return (uint16_t)~BTN_START;
    }
    if (mod == PSEL_MODULE && rd32(PSEL_SCREEN) == 0) return (uint16_t)(buttons | BTN_TRIANGLE);
    return buttons;
}
int sh_online_flow_test(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("SHAOLIN_TEST_ONLINE_FLOW"); on = e && !strcmp(e, "1"); }
    return on;
}
