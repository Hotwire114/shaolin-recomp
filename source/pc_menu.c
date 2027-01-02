/* Shaolin Recomp: the PC menu, inside the game's own Option screen. LGPL-2.1-or-later.
 * Original author code. No game code, glyphs or text are included: the game draws every
 * letter itself, with its own font routine, colours and layout.
 *
 * Main menu > OPTION (module ID 0x33, linked at 0x801D9E28) lists four rows: VIBRATION,
 * MUSIC, VS. LEVEL, EXIT. Its drawer centres each row with the font routine
 * 0x80020AB0(x, y, text, colour) (width: 0x80020C18, 16 px a character less a few for narrow
 * letters), rows 19 px apart from y 80, colour 0x80007FEF for the cursor row and 0x80007FF4
 * for the others; the cursor is the byte at 0x801DB686, the row texts a table at 0x801DB688.
 *
 * This file:
 *  - adds a fifth row, PC OPTIONS, above EXIT. The game's cursor still moves over its four
 *    rows; on row 3 we show either PC OPTIONS or EXIT lit and take the one Up/Down press that
 *    moves between them (the game never sees it);
 *  - Cross on PC OPTIONS turns the screen into PC OPTION: the same title, rows and colours,
 *    with Frame rate, Screen, Resolution, Filter and Smoothing. Left/Right change a value at
 *    once; Cross/Circle on EXIT (or Triangle) goes back. Values are saved to launcher.ini.
 *    While it is open the game sees no buttons.
 * Extra rows are drawn by calling the game's font routine again from its own call (the
 * runtime's continuation-passing calls: the routine's return sends the CPU back here), so
 * they go through the game's own primitive buffer in the right order.
 * Our texts live at 0x8000F000, RAM below the game's code that no scene uses. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "cpu_state.h"

extern uint8_t *g_psx_ram;
int sh_frame_rate_60(void);
void sh_set_frame_rate_60(int on);
void sh_set_aspect(int n, int d);
int psx_mod_set_internal_resolution(uint32_t target_lines);
int psx_dynres_force(int scale);
int gl_renderer_request_internal_scale(int scale);
void gr_set_texture_filter(int mode);
int gl_renderer_set_post_aa(int mode);
int sh_window_set_mode(int mode);   /* sh_window.cpp */
int sh_window_mode(void);
int sh_fast_loading_on(void);   /* shaolin_pc.c */
void sh_set_fast_loading(int on);
int sh_hud_upscale_on(void);
void sh_set_hud_upscale(int on);

#define OPT_MODULE      0x001D9E28u
#define OPT_MODULE_ID   0x33u
#define OPT_CURSOR      0x001DB686u
#define OPT_TABLE       0x001DB688u
#define FONT_FN         0x80020AB0u
#define COL_LIT         0x80007FEFu
#define COL_DIM         0x80007FF4u
#define TEXT_BASE       0x0000F000u
#define ROW_STEP        19
#define PAGE_STEP       18      /* the PC page's nine rows, a little closer than the game's 19 */
#define PANEL_HALF_W_PAGE 184   /* the PC page panel half-width */

#define BTN_UP 0x0010u
#define BTN_RIGHT 0x0020u
#define BTN_DOWN 0x0040u
#define BTN_LEFT 0x0080u
#define BTN_TRIANGLE 0x1000u
#define BTN_CIRCLE 0x2000u
#define BTN_CROSS 0x4000u

static uint32_t rd32(uint32_t p) { uint32_t v; memcpy(&v, g_psx_ram + (p & 0x1FFFFCu), 4); return v; }
static int16_t rd16s(uint32_t p) { int16_t v; memcpy(&v, g_psx_ram + (p & 0x1FFFFEu), 2); return v; }
static int guest_streq(uint32_t ptr, const char *s) {
    if ((ptr & 0x1FFFFFFFu) >= 0x200000u) return 0;
    const uint8_t *g = g_psx_ram + (ptr & 0x1FFFFFu);
    return !strncmp((const char *)g, s, strlen(s) + 1);
}
int sh_online_session(void);   /* shaolin_pc.c */
static int option_screen(void) { return g_psx_ram && !sh_online_session() && rd32(OPT_MODULE) == OPT_MODULE_ID; }

/* ---- Settings ------------------------------------------------------------- */
enum { R_FPS, R_ASPECT, R_DISPLAY, R_RES, R_FILTER, R_AA, R_HUD, R_LOADING, R_EXIT, R_COUNT };
static int v_fps, v_aspect, v_display, v_loading, v_hud, v_res = 2, v_filter, v_aa = 1, loaded;
static const char *fps_names[] = {"60 HZ", "ORIGINAL"};
static const char *aspect_names[] = {"4:3", "16:9", "21:9"};
static const char *display_names[] = {"WINDOW", "BORDERLESS", "FULLSCREEN"};
static const char *res_names[] = {"NATIVE", "720P", "1080P", "1440P", "4K"};
static const char *filter_names[] = {"SHARP", "SMOOTH", "XBR"};
static const char *aa_names[] = {"OFF", "FXAA", "FXAA HQ"};
static const int res_lines[] = {240, 720, 1080, 1440, 2160};
static const int res_scale[] = {1, 3, 5, 6, 9};   /* as the runtime maps the presets at start-up */
static const int filter_modes[] = {0, 1, 3};
static char ini[MAX_PATH];

static void load_settings(void) {
    if (loaded) return; loaded = 1;
    char exe[MAX_PATH]; GetModuleFileNameA(NULL, exe, MAX_PATH);
    char *s = strrchr(exe, '\\'); if (s) *s = 0;                 /* runtime folder */
    s = strrchr(exe, '\\'); if (s) *s = 0;                       /* game folder */
    snprintf(ini, sizeof ini, "%s\\launcher.ini", exe);
    v_fps = sh_frame_rate_60() ? 0 : 1;
    v_aspect = GetPrivateProfileIntA("options", "aspect", 0, ini) % 3;
    v_display = sh_window_mode();
    v_loading = sh_fast_loading_on() ? 0 : 1;
    v_hud = sh_hud_upscale_on() ? 0 : 1;
    v_res = GetPrivateProfileIntA("options", "resolution", 2, ini) % 5;
    v_filter = GetPrivateProfileIntA("options", "filter", 0, ini) % 3;
    v_aa = GetPrivateProfileIntA("options", "antialiasing", 1, ini) % 3;
}
static void save_int(const char *key, int v) { char t[16]; snprintf(t, sizeof t, "%d", v); WritePrivateProfileStringA("options", key, t, ini); }
static void change(int row, int dir) {
    switch (row) {
    case R_FPS: v_fps = !v_fps; sh_set_frame_rate_60(!v_fps); save_int("frame_rate", v_fps); break;
    case R_ASPECT: v_aspect = (v_aspect + 3 + dir) % 3; { const int n[] = {4, 16, 21}, d[] = {3, 9, 9}; sh_set_aspect(n[v_aspect], d[v_aspect]); } save_int("aspect", v_aspect); break;
    case R_DISPLAY: { int next = (v_display + 3 + dir) % 3; if (sh_window_set_mode(next)) { v_display = next; save_int("window", v_display); } break; }
    case R_HUD: v_hud = !v_hud; sh_set_hud_upscale(!v_hud); save_int("hud_upscale", !v_hud); break;
    case R_LOADING: v_loading = !v_loading; sh_set_fast_loading(!v_loading); save_int("fast_loading", !v_loading); break;
    case R_RES: v_res = (v_res + 5 + dir) % 5; psx_mod_set_internal_resolution((uint32_t)res_lines[v_res]);
        /* Live: the render surfaces are allocated at the display's ceiling, so a step only
         * changes the drawn scale (held fixed, not left to dynamic resolution). */
        if (psx_dynres_force(res_scale[v_res]) < 0) gl_renderer_request_internal_scale(res_scale[v_res]);
        save_int("resolution", v_res); break;
    case R_FILTER: v_filter = (v_filter + 3 + dir) % 3; gr_set_texture_filter(filter_modes[v_filter]); save_int("filter", v_filter); break;
    case R_AA: v_aa = (v_aa + 3 + dir) % 3; gl_renderer_set_post_aa(v_aa); save_int("antialiasing", v_aa); break;
    }
}
static const char *row_label[R_COUNT] = {"FRAME RATE", "SCREEN", "DISPLAY", "RESOLUTION", "FILTER", "SMOOTHING", "HUD", "LOADING", "EXIT"};
static const char *row_value(int row) {
    switch (row) {
    case R_FPS: return fps_names[v_fps];
    case R_ASPECT: return aspect_names[v_aspect];
    case R_DISPLAY: return display_names[v_display];
    case R_RES: return res_names[v_res];
    case R_FILTER: return filter_names[v_filter];
    case R_AA: return aa_names[v_aa];
    case R_HUD: return v_hud ? "ORIGINAL" : "HD";
    case R_LOADING: return v_loading ? "NORMAL" : "FAST";
    }
    return NULL;
}

/* ---- Menu state ----------------------------------------------------------- */
static int pc_sel;     /* game cursor on row 3: 1 = PC OPTIONS lit, 0 = EXIT lit */
static int page_open, page_row;
static int was_on_screen;

/* The game's width rule (0x80020C18), for centring our rows exactly as it centres its own. */
static int text_width(const char *s) {
    int w = 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c != ' ') {
            if (c >= 'a' && c <= 'z') w -= 3;
            if (c == 't') w -= 2;
            if (c == 'I') w -= 8;
            if (c == 'l') w -= 4;
            if (c == 'i') w -= 4;
        }
        w += 16;
    }
    return w;
}
static int screen_w(void) { return (uint16_t)rd16s(0x0005D9B4u); }

/* ---- Input: the game's pad 1 ----------------------------------------------- */
void __real_sio_set_pad_state_slot(int slot, uint16_t buttons);
static uint16_t last_real = 0xFFFFu, swallowed;
static void pad_menu(int slot, uint16_t buttons);

/* ---- Mouse in the menus ------------------------------------------------------
 * Wheel = up/down, left click = Cross, right click = Triangle (back), pressed for a few frames
 * the way a pad press reaches the game. On the Option screen and the PC page, pointing at a row
 * selects it. Off in fights (module 4), where a click would be a punch. SHAOLIN_MOUSE=0 turns
 * it off (launcher Controls page). */
int sh_mouse_poll(double *fx, double *fy, int *moved, int *left, int *right, int *wheel);   /* sh_window.cpp */
static int mouse_on = -1, pulse_btn, pulse_t, q_up, q_down, q_cross, q_back;
#define PAGE_ROW_Y0 80   /* the PC page's first row (where the game's first row is) */
static void mouse_hover(double fx, double fy) {
    const int W = screen_w(), H = (uint16_t)rd16s(0x0005D9B6u);
    const int x = (int)(fx * W), y = (int)(fy * H);
    if (page_open) {
        if (abs(x - W / 2) > PANEL_HALF_W_PAGE) return;
        const int r = (y - PAGE_ROW_Y0 + 2) / PAGE_STEP;
        if (y >= PAGE_ROW_Y0 - 2 && r >= 0 && r < R_COUNT) page_row = r;
    } else {
        if (abs(x - W / 2) > 100) return;
        const int r = (y - 80 + 2) / ROW_STEP;   /* VIBRATION, MUSIC, VS. LEVEL, PC OPTIONS, EXIT */
        if (y < 78 || r < 0 || r > 4) return;
        g_psx_ram[OPT_CURSOR] = (uint8_t)(r < 3 ? r : 3); pc_sel = r == 3;
    }
}
static uint16_t mouse_apply(uint16_t buttons) {
    if (mouse_on < 0) { const char *e = getenv("SHAOLIN_MOUSE"); mouse_on = !(e && !strcmp(e, "0")); }
    double fx = 0, fy = 0; int moved = 0, left = 0, right = 0, wheel = 0;
    const int inside = sh_mouse_poll(&fx, &fy, &moved, &left, &right, &wheel);
    if (!mouse_on || !g_psx_ram || rd32(0x001A13D8u) == 4u) { q_up = q_down = q_cross = q_back = pulse_t = 0; return buttons; }
    if (inside && moved && option_screen()) { load_settings(); mouse_hover(fx, fy); }
    if (wheel > 0) q_up = q_up + wheel > 3 ? 3 : q_up + wheel;
    if (wheel < 0) q_down = q_down - wheel > 3 ? 3 : q_down - wheel;
    if (left && inside) q_cross = 1;
    if (right) q_back = 1;
    if (!pulse_t) {                        /* next press: held 3 frames, then 3 frames released */
        if (q_cross) { q_cross = 0; pulse_btn = BTN_CROSS; pulse_t = 6; }
        else if (q_back) { q_back = 0; pulse_btn = BTN_TRIANGLE; pulse_t = 6; }
        else if (q_up) { q_up--; pulse_btn = BTN_UP; pulse_t = 6; }
        else if (q_down) { q_down--; pulse_btn = BTN_DOWN; pulse_t = 6; }
    }
    if (pulse_t) { if (pulse_t-- > 3) buttons = (uint16_t)(buttons & ~pulse_btn); }
    return buttons;
}

uint16_t sh_keyboard_word(void);   /* sh_window.cpp */
uint16_t sh_mm_pad(uint16_t buttons);   /* sh_mainmenu.c: QUIT row, camera question */
uint16_t sh_online_flow(int slot, uint16_t buttons);   /* sh_mainmenu.c: online, straight to Versus */
int sh_online_flow_test(void);
uint16_t sh_practice_pad(int slot, uint16_t buttons);   /* sh_practice.c: its menu */
void sh_ach_pad(int slot, uint16_t buttons);   /* sh_achievements.c: controllers used in a fight */
void __wrap_sio_set_pad_state_slot(int slot, uint16_t buttons) {
    sh_ach_pad(slot, buttons);
    /* Online, the pads are the session's (the same on every player's PC): nothing local is
     * added, and no PC menu takes input, so every game sees exactly the same buttons. The one
     * change, the same on every PC, keeps the game in Versus (sh_online_flow). */
    if (sh_online_session()) { __real_sio_set_pad_state_slot(slot, sh_online_flow(slot, buttons)); return; }
    if (sh_online_flow_test()) { __real_sio_set_pad_state_slot(slot, sh_online_flow(slot, buttons)); return; }
    if (slot == 0) { buttons &= sh_keyboard_word(); buttons = mouse_apply(buttons); buttons = sh_mm_pad(buttons); }   /* pad + keyboard + mouse */
    buttons = sh_practice_pad(slot, buttons);
    pad_menu(slot, buttons);
}
static void pad_menu(int slot, uint16_t buttons) {
    if (slot != 0 || !option_screen()) {
        if (slot == 0) { last_real = buttons; swallowed = 0; page_open = 0; pc_sel = 0; was_on_screen = 0; }
        __real_sio_set_pad_state_slot(slot, buttons);
        return;
    }
    load_settings();
    if (!was_on_screen) { was_on_screen = 1; pc_sel = 0; page_open = 0; }
    uint16_t held = (uint16_t)~buttons, pressed = (uint16_t)(held & last_real);   /* active-low */
    last_real = buttons;
    swallowed &= held;                                   /* a released button is the game's again */
    int cursor = (int8_t)g_psx_ram[OPT_CURSOR];
    if (page_open) {
        if (pressed & BTN_UP) page_row = (page_row + R_COUNT - 1) % R_COUNT;
        if (pressed & BTN_DOWN) page_row = (page_row + 1) % R_COUNT;
        if (pressed & (BTN_LEFT | BTN_RIGHT)) change(page_row, (pressed & BTN_LEFT) ? -1 : 1);
        if ((pressed & (BTN_CROSS | BTN_CIRCLE)) && page_row != R_EXIT) change(page_row, 1);
        if ((pressed & BTN_TRIANGLE) || ((pressed & (BTN_CROSS | BTN_CIRCLE)) && page_row == R_EXIT)) { page_open = 0; pc_sel = 1; }
        swallowed |= held;
    } else if (cursor == 3) {
        if (pc_sel && (pressed & BTN_CROSS)) { page_open = 1; page_row = 0; swallowed |= held; }
        else if (pc_sel && (pressed & BTN_DOWN)) { pc_sel = 0; swallowed |= BTN_DOWN; }
        else if (!pc_sel && (pressed & BTN_UP)) { pc_sel = 1; swallowed |= BTN_UP; }
    } else if (cursor == 2 && (pressed & BTN_DOWN)) pc_sel = 1;          /* VS. LEVEL -> PC OPTIONS */
    else if (cursor == 0 && (pressed & BTN_UP)) pc_sel = 0;              /* wraps to EXIT */
    __real_sio_set_pad_state_slot(slot, (uint16_t)(buttons | swallowed));
}

/* ---- Drawing --------------------------------------------------------------- */
typedef struct { int16_t x, y; uint32_t colour; char text[40]; } Item;
static Item queue[24]; static int q_len, q_pos;
static uint32_t call_ra, call_sp; static int in_call, chained;

static void put_item(CPUState *cpu, const Item *it, int slot) {
    uint32_t addr = TEXT_BASE + (uint32_t)slot * 48u;
    memset(g_psx_ram + addr, 0, 48); memcpy(g_psx_ram + addr, it->text, strlen(it->text));
    cpu->gpr[4] = (uint32_t)(int32_t)it->x; cpu->gpr[5] = (uint32_t)(int32_t)it->y;
    cpu->gpr[6] = 0x80000000u | addr; cpu->gpr[7] = it->colour;
}
/* align: 0 centred on the screen, 1 left edge at x, 2 right edge at x. */
static void add_at(int x, int align, int y, const char *text, int lit) {
    if (q_len >= (int)(sizeof queue / sizeof queue[0])) return;
    Item *it = &queue[q_len++];
    snprintf(it->text, sizeof it->text, "%s", text);
    int w = text_width(it->text);
    it->x = (int16_t)(align == 1 ? x : align == 2 ? x - w : screen_w() / 2 - w / 2); it->y = (int16_t)y;
    it->colour = lit ? COL_LIT : COL_DIM;
}
static void add(int y, const char *text, int lit) { add_at(0, 0, y, text, lit); }

/* The dark panel behind the rows: a GP0 0x62 tile the Option screen writes each frame just
 * before its rows (x W/2-72, y H/2-48, 144 x 84). Resized here, after that write and before
 * the frame is sent, to fit five rows (the list) or the PC page. */
static uint32_t panel_at;
static int panel_matches(uint32_t a) {
    if (a < 0x10000u || a + 16u > 0x200000u) return 0;
    const uint8_t *p = g_psx_ram + a;
    int16_t x, y; uint16_t w, h; memcpy(&x, p + 8, 2); memcpy(&y, p + 10, 2); memcpy(&w, p + 12, 2); memcpy(&h, p + 14, 2);
    int W = screen_w(), H = (uint16_t)rd16s(0x0005D9B6u);
    return p[7] == 0x62 && x == W / 2 - 72 && y == H / 2 - 48 && w == 144 && h == 84;
}
static void resize_panel(int half_w, int h) {
    if (!panel_matches(panel_at)) {
        panel_at = 0;
        for (uint32_t a = 0x100000u; a < 0x1F0000u && !panel_at; a += 4) if (panel_matches(a)) panel_at = a;
        if (!panel_at) return;
    }
    uint8_t *p = g_psx_ram + panel_at;
    int16_t x = (int16_t)(screen_w() / 2 - half_w); uint16_t w = (uint16_t)(2 * half_w), hh = (uint16_t)h;
    memcpy(p + 8, &x, 2); memcpy(p + 12, &w, 2); memcpy(p + 14, &hh, 2);
}

void __real_func_80020AB0(CPUState *cpu);
void sh_boss_font(CPUState *cpu);   /* sh_bossstyle.c: the name Boss */
void sh_boss_font_ok(CPUState *cpu);
int sh_gauntlet_font(CPUState *cpu);   /* sh_gauntlet.c: Mode Select's GAUNTLET entry; 1 = leave this text out */
void __wrap_func_80020AB0(CPUState *cpu) {
    int fresh = cpu->pc == 0u || cpu->pc == FONT_FN;
    if (fresh) { sh_boss_font(cpu); sh_boss_font_ok(cpu); if (sh_gauntlet_font(cpu)) { cpu->pc = cpu->gpr[31]; return; } }
    if (fresh && !chained && option_screen() && (cpu->gpr[7] & 0x80000000u)) {
        uint32_t text = cpu->gpr[6];
        int y = (int16_t)cpu->gpr[5];
        q_len = 0; q_pos = 0;
        if (page_open) {
            if (guest_streq(text, "OPTION")) {
                Item t = {0}; snprintf(t.text, sizeof t.text, "PC OPTION");
                t.x = (int16_t)(screen_w() / 2 - text_width(t.text) / 2); t.y = (int16_t)y; t.colour = cpu->gpr[7];
                queue[q_len++] = t;
            } else if (guest_streq(text, "EXIT") && guest_streq(rd32(OPT_TABLE + 12u), "EXIT")) {
                int y0 = y - 3 * ROW_STEP, cx = screen_w() / 2;   /* first row where the game's first row is */
                for (int r = 0; r < R_COUNT; r++) {
                    const char *v = row_value(r);
                    if (!v) { add(y0 + r * PAGE_STEP, row_label[r], r == page_row); continue; }
                    add_at(cx - PANEL_HALF_W_PAGE + 16, 1, y0 + r * PAGE_STEP, row_label[r], r == page_row);
                    add_at(cx + PANEL_HALF_W_PAGE - 16, 2, y0 + r * PAGE_STEP, v, r == page_row);
                }
            } else {
                int i; for (i = 0; i < 3; i++) if (text == rd32(OPT_TABLE + 4u * (uint32_t)i)) break;
                if (i == 0) resize_panel(PANEL_HALF_W_PAGE, (R_COUNT - 1) * PAGE_STEP + 27);   /* the game's 11 px below the last row */
                if (i < 3) { cpu->pc = cpu->gpr[31]; return; }      /* the game's own rows: hidden */
            }
        } else if (text == rd32(OPT_TABLE)) {
            resize_panel(92, 84 + ROW_STEP);                         /* room for PC OPTIONS */
        } else if (guest_streq(text, "EXIT") && text == rd32(OPT_TABLE + 12u)) {
            int lit = (int8_t)g_psx_ram[OPT_CURSOR] == 3;
            add(y, "PC OPTIONS", lit && pc_sel);
            add(y + ROW_STEP, "EXIT", lit && !pc_sel);
        }
        if (q_len) { put_item(cpu, &queue[0], 0); q_pos = 1; }
    }
    if (fresh) { in_call = 1; call_ra = cpu->gpr[31]; call_sp = cpu->gpr[29]; chained = 0; }
    __real_func_80020AB0(cpu);
    if (in_call && cpu->pc == call_ra && cpu->gpr[29] == call_sp) {       /* the call finished */
        in_call = 0;
        if (q_pos < q_len) {                                                /* draw the next row */
            put_item(cpu, &queue[q_pos], q_pos); q_pos++;
            cpu->gpr[31] = call_ra; cpu->pc = FONT_FN; chained = 1;
        } else q_len = q_pos = 0;
    }
}
