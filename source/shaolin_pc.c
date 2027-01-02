/* Shaolin Recomp: 60 Hz timing, fast loading and cheats for the native game. LGPL-2.1-or-later. Original author code.
 * No game code or data is contained here: only addresses the game uses at run time.
 *
 * Frame rate "60" (the default; SHAOLIN_FPS=original restores the PAL disc's own timing):
 *
 *  1. 60 Hz guest timing. The PAL release sets GP1(08h) to PAL, which gives 50 VBlanks a
 *     second. psx_video_timing_set_pal is wrapped so the guest clock runs NTSC VBlank timing
 *     (60 a second, as the original 60 Hz release did) while the GPU keeps decoding the PAL
 *     display layout. CD, SPU and timers keep real time.
 *
 *  2. Battles at the game's own rate. The game draws through one frame routine (0x8003ACAC)
 *     that waits VSync(interval), the interval being the byte at 0x8005FB21, set by 0x8003AD9C
 *     and read by 0x8003AD8C. Forcing the battle engine's interval 0 (every VBlank) was tried
 *     and is off: it doubles fight speed (see __wrap_func_8003AD9C). Fights run at interval 2,
 *     30 frames a second on 60 Hz timing, as on the PlayStation.
 *
 *  3. Frame budget. On 60 Hz timing a battle frame has two VBlanks (33 ms) of PS1 CPU time
 *     where the PAL disc had 40 ms, which three or four fighters would not always fit. game.toml [timing]
 *     guest_cycle_scale charges each instruction a fraction of its PS1 cost; with
 *     guest_cycle_scale_gated = true it applies only while this file opens the gate: in
 *     60 FPS mode, while the battle module is resident. Not in the adventure field: it keeps
 *     its own 30 FPS and busy-waits for VBlank, and a scaled clock makes every such wait spin
 *     several times longer in real time.
 *     VBlank, CD, SPU, DMA and timers always keep hardware time.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "cpu_state.h"
#include "psx_cycles.h"

extern uint8_t *g_psx_ram;
extern int psx_debug_display_aspect(int num, int den, int adaptive);
extern void psx_ws_set_native_wide(int on);
extern int psx_debug_window_size(int w, int h);
void sh_window_fit_aspect(int n, int d);   /* sh_window.cpp */

/* Player builds: the runtime's forensic capture rings read the whole of VRAM back from the GPU
 * every frame (a full pipeline stall). They stay available for development by setting the
 * variables to 1 before starting the game. */
__attribute__((constructor)) static void sh_defaults(void) {
    if (!getenv("PSX_DISPLAY_RING")) _putenv("PSX_DISPLAY_RING=0");
    if (!getenv("PSX_PRESENT_IMAGE_RING")) _putenv("PSX_PRESENT_IMAGE_RING=0");
}

/* HD HUD and text (SHAOLIN_HUD = 0 | 1, on unless the launcher says 0): the OpenGL renderer's
 * sampling mode 5 for 2D primitives, compiled in by runtime-CMakeLists.txt. Read by the
 * renderer for every textured primitive, so a change applies from the next one. */
int g_sh_hud_upscale = 1;
__attribute__((constructor)) static void sh_hud_default(void) {
    const char *e = getenv("SHAOLIN_HUD");
    g_sh_hud_upscale = !(e && !strcmp(e, "0"));
}
int sh_hud_upscale_on(void) { return g_sh_hud_upscale; }
/* Smooth shadows (SHAOLIN_SHADOWS = smooth | original, smooth unless the launcher says
 * original): the renderer samples the shadow blobs with mode 6 (runtime-CMakeLists.txt). */
int g_sh_smooth_shadows = 1;
__attribute__((constructor)) static void sh_shadows_default(void) {
    const char *e = getenv("SHAOLIN_SHADOWS");
    g_sh_smooth_shadows = !(e && !strcmp(e, "original"));
}
void sh_set_hud_upscale(int on) {
    g_sh_hud_upscale = on ? 1 : 0;
    fprintf(stdout, "shaolin: HD HUD and text %s (PC menu)\n", on ? "on" : "off"); fflush(stdout);
}

/* Widescreen (SHAOLIN_ASPECT = 4:3 | 16:9 | 21:9, set by the launcher). The GTE projection is
 * widened (a wider field of view, not a stretched picture), the game's own off-screen culling
 * is widened at recompile time ([widescreen.cull] auto_screen_x) and HUD art keeps its shape
 * ([widescreen] auto_ui_squash / hud_sprt_squash). Frames that use the GTE count as gameplay
 * ([widescreen] gte_game_mode); movies and 2D menus stay 4:3 pillarboxed. The projection-
 * widening mode is used: the framework's native-wide mode does not engage on this title's
 * frames. The window is reshaped to the aspect (it opens before this runs, at 4:3). */
static void sh_apply_aspect(void) {
    static int done; if (done) return; done = 1;
    const char *e = getenv("SHAOLIN_ASPECT"); int n = 4, d = 3;
    if (e && sscanf(e, "%d:%d", &n, &d) == 2 && n > 0 && d > 0 && n * 3 > d * 4) {
        psx_ws_set_native_wide(0);
        int ok = psx_debug_display_aspect(n, d, 0);
        if (ok) sh_window_fit_aspect(n, d);
        fprintf(stdout, "shaolin: widescreen %d:%d %s\n", n, d, ok ? "on" : "refused"); fflush(stdout);
    }
}
void psx_guest_cycle_scale_gate_open(int open);

#define SH_MODULE_SLOT   0x001A13D8u   /* first word of the resident main module: its ID */
#define SH_MODULE_BATTLE 4u
#define SH_MODULE_FIELD  9u
#define SH_INTERVAL      0x0005FB21u   /* VSync interval byte */

int sh_online_session(void);
static int sh_mode = -1;   /* 1: 60 FPS, 0: original */
static int sh_60(void) {
    if (sh_online_session()) return 1;   /* online: every player's game runs the same timing */
    if (sh_mode < 0) {
        const char *e = getenv("SHAOLIN_FPS");
        sh_mode = !(e && (!strcmp(e, "original") || !strcmp(e, "50") || !strcmp(e, "0")));
        fprintf(stdout, "shaolin: frame rate %s\n", sh_mode ? "60 Hz timing" : "original (PAL 50 Hz)");
        fflush(stdout);
    }
    return sh_mode;
}
static uint32_t sh_word(uint32_t phys) {
    uint32_t v; memcpy(&v, g_psx_ram + (phys & 0x1FFFFCu), 4); return v;
}
static int sh_battle(void) { return g_psx_ram && sh_word(SH_MODULE_SLOT) == SH_MODULE_BATTLE; }
/* Widescreen HUD (runtime-CMakeLists.txt, gpu.c copy): the field draws its HUD in the five
 * frontmost ordering-table ranks (1095 dialogue fill and portrait backing, 1097 frames and the
 * pause fill, 1098 bars and numbers, 1099 letters and the pause frame's lines). */
/* Fights: bars and frames at 1097-1098, the song title's letters (first seconds of a fight) at
 * 1099; with only the frontmost rank the bars were left wide while the title showed. The
 * fight's 3D stays below rank ~900. */
int sh_ws_hud_ranks(void) {
    if (!g_psx_ram) return 1;
    const uint32_t id = sh_word(SH_MODULE_SLOT);
    return id == 9u ? 5 : id == SH_MODULE_BATTLE ? 3 : 1;
}
/* Field panels wider than half the screen (the dialogue box fill, 470 x 106) are HUD too, and so is
 * the menu of PRACTICE (sh_practice.c). */
int sh_ws_panel(int32_t *x, int32_t *y, int32_t *w, int32_t *h);
int sh_ws_big_ui(void) { return g_psx_ram && (sh_word(SH_MODULE_SLOT) == 9u || sh_ws_panel(NULL, NULL, NULL, NULL)); }
static int sh_gameplay(void) {
    if (!g_psx_ram) return 0;
    uint32_t id = sh_word(SH_MODULE_SLOT);
    return id == SH_MODULE_BATTLE || id == SH_MODULE_FIELD;
}

/* 1. Guest VBlank timing. The game's own request is kept so the PC menu can switch live. */
int __real_psx_video_timing_set_pal(int pal);
static int sh_game_pal = 1;
int __wrap_psx_video_timing_set_pal(int pal) {
    sh_game_pal = pal;
    return __real_psx_video_timing_set_pal(sh_60() ? 0 : pal);
}

/* Live changes from the PC menu (pc_menu.c). */
int sh_frame_rate_60(void) { return sh_60(); }
void sh_set_frame_rate_60(int on) {
    sh_mode = on ? 1 : 0;
    __real_psx_video_timing_set_pal(on ? 0 : sh_game_pal);
    fprintf(stdout, "shaolin: frame rate %s (PC menu)\n", on ? "60 Hz" : "original"); fflush(stdout);
}
void sh_set_aspect(int n, int d) {
    psx_ws_set_native_wide(0);
    if (psx_debug_display_aspect(n, d, 0)) sh_window_fit_aspect(n, d);
}

/* 2. SetFrameInterval(a0): byte 0x8005FB21 <- a0, returns the previous one. Only a fresh
 * entry (pc 0) is changed; a resumed call continues untouched.
 *
 * NOT USED (SH_BATTLE_EVERY_VBLANK 0). Forcing interval 0 in battles doubled their game speed:
 * at interval 0 the engine slows only its camera paths, fades and a few timers (0x801AAB20,
 * 0x801AB514, 0x801C5D6C, 0x801C1F08); fighters, animation and AI still take one full step a
 * frame (measured: ~93 world units a frame walking at both intervals; 4,000 units/s at 60
 * frames/s against 2,000 on the PAL disc). The game itself picks interval 0 only for one battle
 * type (0x801A20C0: type byte 22). Battles keep the game's own rate, 30 frames/s on 60 Hz
 * timing. */
#define SH_BATTLE_EVERY_VBLANK 0
/* The story fights' win sequence (battle module routine at 0x801A7704, WINNER) opens with
 * SetFrameInterval(0) (jal at 0x801A7754): every VBlank. Fighters and the camera take a full
 * step a frame, so on the PC it ran at twice the fight's pace (60 steps a second against 30);
 * on the PlayStation that blurred full-screen scene could not keep such a rate. That one call
 * keeps the fight's interval 2. */
#define SH_WIN_INTERVAL_RA   0x801A775Cu
#define SH_WIN_INTERVAL_JAL  0x001A7754u
void __real_func_8003AD9C(CPUState *cpu);
void __wrap_func_8003AD9C(CPUState *cpu) {
    if (SH_BATTLE_EVERY_VBLANK && cpu->pc == 0u && sh_60() && sh_battle() && (cpu->gpr[4] & 0xFFFFu) == 2u)
        cpu->gpr[4] &= ~0xFFFFu;
    if (cpu->pc == 0u && sh_battle() && cpu->gpr[31] == SH_WIN_INTERVAL_RA && (cpu->gpr[4] & 0xFFFFu) == 0u &&
        sh_word(SH_WIN_INTERVAL_JAL) == (0x0C000000u | (0x8003AD9Cu >> 2 & 0x03FFFFFFu))) {
        cpu->gpr[4] = (cpu->gpr[4] & ~0xFFFFu) | 2u;
        fprintf(stdout, "shaolin: win sequence kept at the fight's pace\n"); fflush(stdout);
    }
    __real_func_8003AD9C(cpu);
}

/* 3b. VSync's wait helper v_wait(target, a1) at 0x8003F920 spins until the VBlank count
 * reaches target, giving up after a1 << 15 loop iterations ("VSync: timeout"). That budget is
 * counted in iterations, not time: at a guest cycle scale of N the loop runs N times faster
 * against the VBlank clock and gives up early, so VSync(2) returned after one VBlank (the
 * adventure field ran its per-frame logic twice as often) and VSync(0) could return before
 * the next VBlank. The budget grows with the scale, so every wait ends at its VBlank again. */
#define SH_VCOUNT 0x0006197Cu   /* VBlank count the wait compares against */
/* 3c. Waits that only burn time. Two of the game's loops ask a register over and over until the
 * clock has moved on: v_wait above, and the controller driver, once for every byte a pad sends
 * (1088 cycles each, inside the VBlank interrupt; at a cycle scale of N the loop turns N times as
 * often for it). Here the clock is moved on instead, never past the next event: the loop then
 * finds what it waits for at its first look. What the game sees is the same: the same byte, the
 * same VBlank. Online both machines keep the loops. SHAOLIN_WAITS: 0 none, 1 pads, 2 VSync, 3 both. */
uint32_t sio_cycles_to_irq(uint32_t i_mask);
uint32_t cycles_to_next_event(void);
int psx_netplay_active(void);
static int sh_waits(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("SHAOLIN_WAITS"); on = e && *e ? atoi(e) & 3 : 3; }
    return psx_netplay_active() ? 0 : on;
}
static void sh_byte_arrives(void) {
    if (!(sh_waits() & 1)) return;
    const uint32_t n = sio_cycles_to_irq(0xFFFFFFFFu);     /* the byte that is under way, or its acknowledge */
    if (n <= 2048u) psx_advance_cycles(n);
}
/* The driver's two callbacks (0x80067F90, 0x80067FA0) that say which byte goes out next. */
void __real_func_80057AF0(CPUState *cpu);
void __wrap_func_80057AF0(CPUState *cpu) { if (cpu->pc == 0u || cpu->pc == 0x80057AF0u) sh_byte_arrives(); __real_func_80057AF0(cpu); }
void __real_func_80057F9C(CPUState *cpu);
void __wrap_func_80057F9C(CPUState *cpu) { if (cpu->pc == 0u || cpu->pc == 0x80057F9Cu) sh_byte_arrives(); __real_func_80057F9C(cpu); }
void __real_func_8003F920(CPUState *cpu);
void psx_check_interrupts_at(CPUState *cpu, uint32_t resume_pc);
void __wrap_func_8003F920(CPUState *cpu) {
    if (cpu->pc == 0u && sh_60()) {
        /* A wait that will spin until a later VBlank gets no extra CPU budget: a scaled clock
         * would make the spin cost several times its real length and slow the whole game.
         * The gate reopens at the VBlank edge (below), for the next frame's work. */
        if ((int32_t)sh_word(SH_VCOUNT) < (int32_t)cpu->gpr[4]) {
            psx_guest_cycle_scale_gate_open(0);
            /* From event to event, each interrupt handled as the loop would have. Where it goes on
             * afterwards is the routine's first instruction, with its arguments untouched, so a
             * save state made in here starts the wait again. */
            if (sh_waits() & 2) while ((int32_t)sh_word(SH_VCOUNT) < (int32_t)cpu->gpr[4]) {
                const uint32_t n = cycles_to_next_event();
                if (n > 1200000u) break;                     /* nothing is due: leave it to the loop */
                psx_advance_cycles(n < 16u ? 16u : n);
                psx_check_interrupts_at(cpu, 0x8003F920u);
            }
        }
        cpu->gpr[5] <<= 6;   /* covers the largest scale (64) */
    }
    __real_func_8003F920(cpu);
}

/* Cheats (SHAOLIN_CHEATS, comma separated, from the launcher's Cheats page). The story's
 * player record lives at a fixed address, 0x80186F58, read and written by the game's own
 * accessors at 0x800305AC..0x80030A40 (each with its cap):
 *   +0x01 level (byte, cap 100)       +0x03 defense (byte)        +0x1E copper (cap 9999)
 *   +0x28 might (cap 999)             +0x2A vitality, +0x2C max vitality (cap 9999)
 *   +0x2E endurance, +0x30 max endurance (cap 9999)               +0x34 player name (SJIS)
 * Values are held at every VBlank while a story is loaded (a name in the record). */
#define SH_REC 0x00186F58u
enum { SH_CH_VITALITY = 1, SH_CH_ENDURANCE = 2, SH_CH_MONEY = 4, SH_CH_STATS = 8, SH_CH_ROSTER = 16 };
static int sh_cheats = -1;
static int sh_cheat_mask(void) {
    if (sh_cheats < 0) {
        const char *e = getenv("SHAOLIN_CHEATS"); sh_cheats = 0;
        if (e) {
            if (strstr(e, "vitality")) sh_cheats |= SH_CH_VITALITY;
            if (strstr(e, "endurance")) sh_cheats |= SH_CH_ENDURANCE;
            if (strstr(e, "money")) sh_cheats |= SH_CH_MONEY;
            if (strstr(e, "stats")) sh_cheats |= SH_CH_STATS;
            if (strstr(e, "roster")) sh_cheats |= SH_CH_ROSTER;
            fprintf(stdout, "shaolin: cheats %s\n", e); fflush(stdout);
        }
    }
    return sh_cheats;
}
static void sh_put16(uint32_t phys, uint16_t v) { memcpy(g_psx_ram + (phys & 0x1FFFFEu), &v, 2); }
static uint16_t sh_get16(uint32_t phys) { uint16_t v; memcpy(&v, g_psx_ram + (phys & 0x1FFFFEu), 2); return v; }
/* All characters (cheat "roster", and always in online play): the Player Select module (ID
 * 0x12 at 0x801A13D8) keeps its roster at 0x801C2D08, 57 entries of 16 bytes: +0 character ID,
 * +2 selectable (the cursor skips entries where it is 0), +12 name. The game marks the eight
 * starting fighters selectable and the rest (Jun in each style, Alex and the 37 people met in
 * the story, from Han Lao Tai to the masters and Machine Panda) as they are unlocked. Marked
 * selectable at every VBlank while that module is resident, checked by its table's shape. */
#define SH_ROSTER   0x001C2D08u
#define SH_ROSTER_N 57u
int psx_netplay_active(void);
int sh_online_session(void) { return psx_netplay_active(); }   /* online: everyone has every character */
extern int g_sh_camera_third;   /* sh_camera.c */
static void sh_unlock_roster(void) {
    uint32_t mod; memcpy(&mod, g_psx_ram + 0x1A13D8u, 4);
    if (mod != 0x12u) return;
    for (uint32_t i = 0; i < 20u; i++) if (sh_get16(SH_ROSTER + 16u * i) != i) return;   /* IDs 0..19 in order */
    uint32_t name; memcpy(&name, g_psx_ram + SH_ROSTER + 16u * 6u + 12u, 4);
    if ((name >> 21) != (0x80000000u >> 21) || memcmp(g_psx_ram + (name & 0x1FFFFFu), "Guang Long", 10)) return;
    for (uint32_t i = 0; i < SH_ROSTER_N; i++) if (!sh_get16(SH_ROSTER + 16u * i + 2u)) sh_put16(SH_ROSTER + 16u * i + 2u, 1);
}
/* Achievements (sh_achievements.c): story ones need the story as the disc plays it. */
int sh_story_cheats(void) { return !sh_online_session() && (sh_cheat_mask() & ~SH_CH_ROSTER) != 0; }
static void sh_apply_cheats(void) {
    int m = sh_online_session() ? SH_CH_ROSTER : sh_cheat_mask();   /* online: no cheats but every character */
    if ((m & SH_CH_ROSTER) || sh_online_session()) sh_unlock_roster();
    if (!(m & ~SH_CH_ROSTER) || !g_psx_ram[SH_REC + 0x34]) return;   /* no story loaded */
    if (m & SH_CH_STATS) {
        g_psx_ram[SH_REC + 0x01] = 99; g_psx_ram[SH_REC + 0x03] = 99;
        sh_put16(SH_REC + 0x28, 999); sh_put16(SH_REC + 0x2C, 999); sh_put16(SH_REC + 0x30, 999);
    }
    if (m & SH_CH_VITALITY) sh_put16(SH_REC + 0x2A, sh_get16(SH_REC + 0x2C));
    if (m & SH_CH_ENDURANCE) sh_put16(SH_REC + 0x2E, sh_get16(SH_REC + 0x30));
    if (m & SH_CH_MONEY) sh_put16(SH_REC + 0x1E, 9999);
}

/* Fast loading (SHAOLIN_DISC_SPEED: 1 = the PlayStation's own drive, N = N times faster,
 * set by the launcher; default 4). Divides the emulated delay of data sectors only: XA audio
 * and the movies keep real time (the runtime keeps streaming reads authentic), so speech,
 * music and FMV are unchanged. Applied from the first VBlank: the BIOS boot stays 1x. */
void cdrom_set_speed(int divisor);
void cdrom_set_game_speed(int divisor);
int fntrace_is_game_started(void);
/* Loads also run faster than real time (the runtime's turbo loads: while the drive streams
 * data, not XA/movies, the guest is not paced to the wall clock; every VBlank, timer and
 * disc deadline still happens in order, so the game sees the same machine, only sooner).
 * Shaolin's loads are paced by the game's own timers, not the drive, so this is what makes
 * them short (Option screen 4.9 s -> 1.8 s). Play itself never reads data (measured: none in
 * 20 s of a fight or of walking the field; fight and field loads read every ~25 frames until
 * the fight starts), so play always runs at real time. SHAOLIN_FAST_LOADING=0 turns it off. */
extern int g_turbo_loads_enabled;
static int sh_fast_loading = -1;
static int sh_fast(void) {
    if (sh_online_session()) return 1;
    if (sh_fast_loading < 0) { const char *e = getenv("SHAOLIN_FAST_LOADING"); sh_fast_loading = !(e && !strcmp(e, "0")); }
    return sh_fast_loading;
}
int sh_fast_loading_on(void) { return sh_fast(); }
static int sh_disc;
/* The drive runs 2x faster during loads, not 8x: with the multitaps in the ports (the game's
 * 3- to 8-player support, always connected), the game's pad driver reads all four pads of each
 * tap in its interrupt handler, and with sectors arriving faster a data sector could come
 * while it was still busy and be lost: at 8x a menu picture decoded from a lost sector ran past
 * its buffer (crash entering VERSUS with one tap), at 4x with two taps the first load at boot
 * never finished (1 Dec). 2x lost none; the loads stay short (they are mostly the turbo above). */
#define SH_FAST_DISC 2
void sh_set_fast_loading(int on) {
    sh_fast_loading = on ? 1 : 0; sh_disc = on ? SH_FAST_DISC : 1;
    cdrom_set_game_speed(sh_disc); cdrom_set_speed(sh_disc);
    fprintf(stdout, "shaolin: fast loading %s (PC menu)\n", on ? "on" : "off"); fflush(stdout);
}
static void sh_gate_turbo_loads(void) { g_turbo_loads_enabled = sh_fast() && fntrace_is_game_started(); }

static int sh_disc_ready;
static void sh_apply_disc_speed(void) {
    if (!sh_disc_ready) {
        sh_disc_ready = 1;
        const char *e = getenv("SHAOLIN_DISC_SPEED"); sh_disc = e ? atoi(e) : (sh_fast() ? SH_FAST_DISC : 1);
        if (sh_disc < 1 || sh_disc > 16) sh_disc = 1;
        cdrom_set_game_speed(sh_disc);
        fprintf(stdout, "shaolin: disc speed %dx\n", sh_disc); fflush(stdout);
    }
    if (sh_online_session()) sh_disc = SH_FAST_DISC;   /* online: the same drive on every player's PC */
    /* Kept applied after the game starts (a restored snapshot carries its own speed). */
    if (sh_disc != 1 && fntrace_is_game_started()) cdrom_set_speed(sh_disc);
}

/* 2 and 3, at every guest VBlank edge (interrupts.c), before the framework judges its own
 * RAM gates. */
void __real_psx_guest_cycle_scale_vblank(void);
void sh_hdart_vblank(void);   /* sh_hdart.c */
void sh_ach_vblank(void);     /* sh_achievements.c */
void sh_boss_vblank(void);    /* sh_bossstyle.c */
void sh_gauntlet_vblank(void);    /* sh_gauntlet.c */
void __wrap_psx_guest_cycle_scale_vblank(void) {
    sh_hdart_vblank();
    sh_apply_aspect();
    sh_apply_disc_speed();
    if (g_psx_ram) sh_apply_cheats();
    sh_ach_vblank();
    sh_boss_vblank();
    sh_gauntlet_vblank();
    if (sh_online_session()) g_sh_camera_third = 0;   /* online: the original camera (it moves villagers) */
    if (g_psx_ram) {
        int on = sh_60();
        if (SH_BATTLE_EVERY_VBLANK && on && sh_battle() && g_psx_ram[SH_INTERVAL] == 2u)
            g_psx_ram[SH_INTERVAL] = 0u;
        /* Battles keep extra CPU time per frame: 60 Hz timing gives a frame 33 ms of PS1 time
         * where the PAL disc had 40, and four fighters would otherwise drop frames. */
        psx_guest_cycle_scale_gate_open(on && sh_battle());
        sh_gate_turbo_loads();
    }
    __real_psx_guest_cycle_scale_vblank();
}
