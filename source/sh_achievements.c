/* Shaolin Recomp achievements (list in sh_achievements.h). LGPL-2.1-or-later. Original author code.
 *
 * Everything is read from the game, never changed by it, so online sessions stay identical on
 * every PC (online, the banner is not drawn either: it calls the game's font routine).
 *
 * Story (only while no story cheat is on; the all-characters cheat doesn't count):
 *  - record 0x80186F58: +0x01 level, +0x0C school (STYLE SELECT order), +0x1E copper, +0x34 name
 *    (a name = a story is loaded).
 *  - Meal: the routine that sets record +0x00 (hunger, 0 full .. 100) at 0x80030734, called with
 *    0 from the town restaurants: the field module's food table (two call sites, after might,
 *    defense, max endurance and the price from the table at 0x801BAAEC) and the restaurant of
 *    area module 0xD3 (30 copper, or a meal ticket).
 *  - Inn: each town's inn (area modules 0xCF, 0xD0, 0xD2, 0xD3, 0xD4 at 0x801F3000) pays 10, 8 or 2
 *    copper by the time of day,
 *    or uses a pass, then calls the field module's sleep routine 0x801AFED8 (a0 = hours). That
 *    routine's fade call (0x8003A9DC from 0x801AFF34) is wrapped and its caller read from the
 *    stack frame (ra at sp+44): an area module = a night at an inn.
 *  - Credits: main module 0x11 (staff roll) with a story loaded = that school's story is done.
 *  - Level 15/30, 1,000/9,999 copper: read at every VBlank.
 *  - Coming of age: the hero (player object 0x8016D138, +2 character ID; Jun is IDs 0-5 and 12-16)
 *    has an adult body. Character table 0x8005D780, 3 bytes an ID: +0 sex (0 male), +1 body class.
 *    The field module's own test (0x801A9FBC): a boy is a child at class 0-1, a girl at class 0.
 *  - Black Lotus Temple: record +0x07 is the place (0-7; the field module loads EVTDATA entry
 *    table[school][place] from 0x801A1A08). Place 1 is Han Lao Tai's base in every school's table
 *    ("This is the Black Lotus Temple", "Han has no time for you!"; Hung Gar: the Han mansion).
 *  - Curse You!: a story fight (battle entered from the field) in the Jeet Kune Do story where
 *    fighter ID 24 (Bao Shan Mei, the old woman of Han's band) goes from health to none while the
 *    hero (fighter 0) still stands.
 *  - The Fall of a Hero: main module 0x0E (OVER.FLD member 107), the ending where "Han Lao Tai and
 *    his child roamed the countryside, spreading death and terror": the hero joined Han.
 * Versus: the result banner (battle module 0x04, routine 0x801C5AC4 with a0 = kind, a1 = winner;
 *  1 WINNER, 2 LOSER (player 1 against the computer: seen live), 4 "%dP WINS", 5 school, 6 team) calls the frame-interval getter 0x8003AD8C
 *  each frame (jal at 0x801C6200) while it keeps kind-1 in s6 and the winner in s1: read there.
 *  A Versus fight is one entered from Player Select (module 0x12). Eight fighters = eight with
 *  health (+0xDCC of each 0xF84-byte fighter from 0x8016D138) during the fight. A numbered
 *  winner counts when that seat's controller was used in the fight. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <windows.h>
#include "cpu_state.h"
#include "sh_achievements.h"

extern uint8_t *g_psx_ram;
int sh_online_session(void);     /* shaolin_pc.c */
int sh_story_cheats(void);       /* shaolin_pc.c: a cheat that changes the story is on */
uint32_t psx_mod_call_guest(CPUState *cpu, uint32_t function, uint32_t return_address,
                            uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);

#define REC        0x00186F58u
#define MODULE     0x001A13D8u
#define AREA_MOD   0x001F3000u
#define FONT_FN    0x80020AB0u
#define FONT_LIT   0x80007FEFu
#define FONT_DIM   0x80007FF4u
#define TEXT_AT    0x0000F700u      /* free RAM below the game's code (pc_menu F000-F47F, main menu F600-F63F) */
#define JAL(t)     (0x0C000000u | (((uint32_t)(t) >> 2) & 0x03FFFFFFu))

static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFCu), 4); return v; }
static uint16_t rd16(uint32_t a) { uint16_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFEu), 2); return v; }
static uint8_t rd8(uint32_t a) { return g_psx_ram[a & 0x1FFFFFu]; }

/* ---- State: achievements.ini / achievements.json next to launcher.ini ---------------------- */
static char ini[MAX_PATH], json[MAX_PATH];
static long long unlocked[SH_A_COUNT];
static int inn_nights, schools, loaded;
static void paths(void) {
    const char *e = getenv("SHAOLIN_ACHIEVEMENTS");   /* tests: another file */
    if (e && *e) snprintf(ini, sizeof ini, "%s", e);
    else {   /* the game runs from <game folder>\runtime */
        char exe[MAX_PATH]; GetModuleFileNameA(NULL, exe, MAX_PATH);
        char *s = strrchr(exe, '\\'); if (s) *s = 0; s = strrchr(exe, '\\'); if (s) *s = 0;
        snprintf(ini, sizeof ini, "%s\\achievements.ini", exe);
    }
    snprintf(json, sizeof json, "%s", ini);
    char *dot = strrchr(json, '.'); if (dot) strcpy(dot, ".json");
}
static void load(void) {
    if (loaded) return;
    loaded = 1; paths();
    for (int i = 0; i < SH_A_COUNT; i++) {
        char v[32]; GetPrivateProfileStringA("achievements", sh_achievements[i].id, "0", v, sizeof v, ini);
        unlocked[i] = _atoi64(v);
    }
    inn_nights = (int)GetPrivateProfileIntA("progress", "inn_nights", 0, ini);
    schools = (int)GetPrivateProfileIntA("progress", "schools", 0, ini) & 63;
}
static void json_str(FILE *f, const char *s) {
    fputc('"', f); for (; *s; s++) { if (*s == '"' || *s == '\\') fputc('\\', f); fputc(*s, f); } fputc('"', f);
}
static void save(void) {
    char v[32];
    for (int i = 0; i < SH_A_COUNT; i++) if (unlocked[i]) {
        snprintf(v, sizeof v, "%lld", unlocked[i]); WritePrivateProfileStringA("achievements", sh_achievements[i].id, v, ini); }
    snprintf(v, sizeof v, "%d", inn_nights); WritePrivateProfileStringA("progress", "inn_nights", v, ini);
    snprintf(v, sizeof v, "%d", schools); WritePrivateProfileStringA("progress", "schools", v, ini);
    /* achievements.json: the whole list with points, for launchers that show achievements */
    char tmp[MAX_PATH + 8]; snprintf(tmp, sizeof tmp, "%s.tmp", json);
    FILE *f = fopen(tmp, "wb"); if (!f) return;
    int total = 0, earned = 0;
    for (int i = 0; i < SH_A_COUNT; i++) { total += sh_achievements[i].points; if (unlocked[i]) earned += sh_achievements[i].points; }
    fprintf(f, "{\n  \"game\": \"Shaolin\",\n  \"id\": \"SLES-01658\",\n  \"points_total\": %d,\n  \"points_earned\": %d,\n  \"achievements\": [\n", total, earned);
    for (int i = 0; i < SH_A_COUNT; i++) {
        const ShAchievement *a = &sh_achievements[i];
        fprintf(f, "    {\"id\": "); json_str(f, a->id); fprintf(f, ", \"name\": "); json_str(f, a->name);
        fprintf(f, ", \"description\": "); json_str(f, a->desc);
        fprintf(f, ", \"points\": %d, \"unlocked\": %lld", a->points, unlocked[i]);
        if (a->progress_goal) fprintf(f, ", \"progress\": %d, \"goal\": %d", i == SH_A_INN_10 ? inn_nights : __builtin_popcount((unsigned)schools), a->progress_goal);
        fprintf(f, "}%s\n", i + 1 < SH_A_COUNT ? "," : "");
    }
    fprintf(f, "  ]\n}\n"); fclose(f);
    MoveFileExA(tmp, json, MOVEFILE_REPLACE_EXISTING);
}

/* ---- Unlocks and the banner ------------------------------------------------------------------ */
static int banner_queue[SH_A_COUNT], banner_n;
static void unlock(int i) {
    load();
    if (unlocked[i]) return;
    unlocked[i] = (long long)time(NULL);
    save();
    fprintf(stdout, "shaolin: achievement %s (%d points)\n", sh_achievements[i].id, sh_achievements[i].points); fflush(stdout);
    if (banner_n < SH_A_COUNT) banner_queue[banner_n++] = i;
}
/* ---- The pop-up: a small card at the top left that opens, holds and goes -------------------- *
 * The game's text routine 0x80020AB0 has three faces picked by its colour word a3: bit 31 the
 * large 16-pixel letters, bit 30 a second set, neither = small 8 x 8 letters (0x80020B28, a3 =
 * the CLUT). Each letter is a 16-byte sprite packet in this frame's text buffer (0x80180208 +
 * frame 0x80176A78 * 0x1900, count at 0x8005EDEC); the list linker 0x80020910 puts them on the
 * ordering table head first, so a packet added later is drawn earlier. The card's tiles (same
 * 16 bytes: tag, GP0 0x60 tile, xy, wh) go after the letters: drawn first, under them.
 * Not drawn in fights (module 0x04 and its intro 0x06): what was earned there shows afterwards.
 * Off with SHAOLIN_ACH_POPUPS=0 (launcher: Options > Achievement pop-ups); earned all the same. */
#define TEXT_BUF     0x00180208u
#define TEXT_FRAME   0x00176A78u
#define TEXT_COUNT   0x0005EDECu
#define TEXT_MAX     384u                  /* the buffer holds 0x1900 / 16 = 400 packets */
#define SMALL_LIT    0x7FEFu               /* CLUTs of the large font's lit and dim colours */
#define SMALL_DIM    0x7FF4u
#define CARD_IN_MS   220u                  /* opening */
#define CARD_TYPE_MS 22u                   /* a letter of the name */
#define CARD_HOLD_MS 3700u
#define CARD_OUT_MS  0u                    /* it goes at once: anything else would trail on uncleared screens */
static void wr32(uint32_t a, uint32_t v) { memcpy(g_psx_ram + (a & 0x1FFFFCu), &v, 4); }
static int popups_off(void) { const char *e = getenv("SHAOLIN_ACH_POPUPS"); return e && *e == '0'; }
static int add_tile(uint32_t code_bgr, int x, int y, int w, int h) {
    const uint32_t n = rd32(TEXT_COUNT);
    if (n >= TEXT_MAX || w <= 0 || h <= 0) return 0;
    const uint32_t p = TEXT_BUF + (rd32(TEXT_FRAME) & 1u) * 0x1900u + n * 16u;
    wr32(p, 0x03000000u); wr32(p + 4u, code_bgr);
    wr32(p + 8u, ((uint32_t)(uint16_t)y << 16) | (uint16_t)x); wr32(p + 12u, ((uint32_t)h << 16) | (uint32_t)w);
    wr32(TEXT_COUNT, n + 1u);
    return 1;
}
static uint32_t bgr(int r, int g, int b) { return ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r; }
static ULONGLONG card_start;
static uint32_t card_vbl = 0xFFFFFFFFu;
/* SHAOLIN_ACH_PREVIEW=<index>: show that card over and over without earning it (screenshots). */
static int preview_index(void) {
    const char *e = getenv("SHAOLIN_ACH_PREVIEW"); if (!e || !*e) return -1;
    const int i = atoi(e); return i >= 0 && i < SH_A_COUNT ? i : -1;
}
/* From the main menu's hook on the game's list linker 0x80020910 (sh_mainmenu.c). */
void sh_ach_draw(CPUState *cpu) {
    if (!g_psx_ram || sh_online_session()) return;
    if (popups_off()) { banner_n = 0; return; }
    const int pv = preview_index();
    if (!banner_n && pv >= 0) banner_queue[banner_n++] = pv;
    if (!banner_n) return;
    const uint32_t mod = rd32(MODULE);
    if (mod == 4u || mod == 6u) { card_start = 0; return; }   /* in a fight: wait, then show it whole */
    const uint32_t vbl = rd32(0x0006197Cu);
    if (vbl == card_vbl) return;                              /* once a frame, whatever the linker does */
    const ULONGLONG now = GetTickCount64();
    if (!card_start) card_start = now;
    ULONGLONG t = now - card_start;
    if (t >= CARD_IN_MS + CARD_HOLD_MS + CARD_OUT_MS) {
        memmove(banner_queue, banner_queue + 1, sizeof banner_queue[0] * (size_t)--banner_n);
        card_start = 0;
        return;
    }
    card_vbl = vbl;
    const ShAchievement *a = &sh_achievements[banner_queue[0]];
    char label[32]; snprintf(label, sizeof label, "ACHIEVEMENT  +%d", a->points);
    const int lw = (int)strlen(label) * 8, nw = (int)strlen(a->name) * 8, tw = lw > nw ? lw : nw;
    const int cw = 3 + 7 + tw + 8, ch = 31;
    /* Top left: the field's status panel holds the top right. In: the card opens rightwards from
     * its gold edge (ease out), then its text appears. */
    const double p = t < CARD_IN_MS ? 1.0 - (double)t / CARD_IN_MS : 0.0;
    const int wv = cw - (int)(cw * p * p * p), x0 = 8, y0 = 10;
    /* The letters first (they must be on the list before the tiles that go under them). */
    uint32_t save_regs[32]; memcpy(save_regs, cpu->gpr, sizeof save_regs);
    const uint32_t ra = cpu->gpr[31];
    if (t >= CARD_IN_MS) {   /* the label at once, the name typed out a letter at a time */
        char name[32]; snprintf(name, sizeof name, "%s", a->name);
        const size_t shown = (size_t)((t - CARD_IN_MS) / CARD_TYPE_MS) + 1u;
        if (shown < strlen(name)) name[shown] = 0;
        const char *rows[2] = {label, name};
        for (int r = 0; r < 2; r++) {
            const uint32_t at = TEXT_AT + 32u * (uint32_t)r;
            memset(g_psx_ram + at, 0, 32); memcpy(g_psx_ram + at, rows[r], strlen(rows[r]));
            psx_mod_call_guest(cpu, FONT_FN, ra, (uint32_t)(x0 + 10), (uint32_t)(y0 + 6 + 13 * r),
                               0x80000000u | at, r ? SMALL_LIT : SMALL_DIM);
        }
    }
    memcpy(cpu->gpr, save_regs, sizeof save_regs);
    /* Then the card, drawn under them: a gold edge that flashes bright as it lands, a thin gold
     * rule under the label, hairlines top and bottom, on solid red lacquer. Solid, and only ever
     * growing, so screens the game doesn't clear (the loading card) keep no trail of it. */
    const double flash = t < CARD_IN_MS + 400u ? 1.0 - (double)t / (CARD_IN_MS + 400u) : 0.0;
    const int gr = 222 + (int)(33 * flash), gg = 178 + (int)(70 * flash), gb = 84 + (int)(150 * flash);
    add_tile(0x60000000u | bgr(gr, gg, gb), x0, y0, 3, ch);
    if (t >= CARD_IN_MS) add_tile(0x60000000u | bgr(132, 100, 44), x0 + 10, y0 + 16, lw - 8, 1);
    add_tile(0x60000000u | bgr(110, 80, 36), x0, y0, wv, 1);
    add_tile(0x60000000u | bgr(110, 80, 36), x0, y0 + ch - 1, wv, 1);
    add_tile(0x60000000u | bgr(46, 9, 7), x0, y0, wv, ch);
}

/* ---- Controllers used in the current fight (pc_menu.c's pad hook) ---------------------------- */
static uint8_t seat_used[8];
void sh_ach_pad(int slot, uint16_t buttons) {
    if (slot >= 0 && slot < 8 && (uint16_t)~buttons) seat_used[slot] = 1;   /* active-low: anything held */
}

/* ---- Every VBlank ------------------------------------------------------------------------------ */
static uint32_t last_menu_module;   /* the last module that isn't a fight (0x04) or its intro (0x06) */
static int title_cursor, time_attack, versus_menu;   /* TIME ATTACK (title row 3) also goes through Player Select */
int sh_versus_menu(void) { return versus_menu; }   /* sh_bossstyle.c: Player Select came from VERSUS (row 2) */
static int fighters_max, credits_seen, result_seen, bao_up, lotus_frames;
static uint32_t logged_module = 0xFFFFFFFFu; static int logged_place = -1;
static int story_loaded(void) { return rd8(REC + 0x34) != 0; }
#define FIGHTER(k) (0x0016D138u + 0xF84u * (uint32_t)(k))
#define BAO_SHAN_MEI 24u
static int jun_adult(void) {
    const unsigned id = rd16(FIGHTER(0) + 2u);
    if (!(id <= 5u || (id >= 12u && id <= 16u))) return 0;   /* only the hero's own bodies */
    const unsigned sex = rd8(0x0005D780u + id * 3u), cls = rd8(0x0005D780u + id * 3u + 1u);
    return sex == 0 ? cls >= 2u : cls >= 1u;
}
void sh_ach_vblank(void) {
    if (!g_psx_ram) return;
    load();
    if (schools && !unlocked[SH_A_STORY_END]) unlock(SH_A_STORY_END);   /* a story finished before 1.1.1 */
    const uint32_t mod = rd32(MODULE);
    if (mod != logged_module) { fprintf(stdout, "shaolin: module %02X\n", mod); fflush(stdout); logged_module = mod; }
    if (mod == 0x10u) title_cursor = rd8(0x001DC2ECu);   /* the title menu's cursor (sub-module 0x31) */
    if (mod == 0x12u && last_menu_module == 0x10u) { time_attack = title_cursor == 3; versus_menu = title_cursor == 2; }
    if (mod == 0x10u || mod == 9u) versus_menu = 0;
    if (mod != 4u && mod != 6u) last_menu_module = mod;
    if (mod == 4u) {
        int n = 0;
        for (uint32_t k = 0; k < 8; k++) if ((int16_t)rd16(FIGHTER(k) + 0xDCCu) > 0) n++;
        if (n > fighters_max) fighters_max = n;
        if (n >= 2) result_seen = 0;   /* a fight (or the next round) is on: its result is still to come */
        /* Curse You!: Bao Shan Mei had health and now has none, while the hero stands. */
        if (last_menu_module == 9u && story_loaded() && !sh_story_cheats() && rd8(REC + 0x0C) == 1u) {
            const int hero = (int16_t)rd16(FIGHTER(0) + 0xDCCu) > 0;
            for (uint32_t k = 1; k < 8; k++) {
                if (rd16(FIGHTER(k) + 2u) != BAO_SHAN_MEI) continue;
                const int hp = (int16_t)rd16(FIGHTER(k) + 0xDCCu);
                if (hp > 0) bao_up = 1;
                else if (bao_up) {
                    fprintf(stdout, "shaolin: Bao Shan Mei down (hero standing %d)\n", hero); fflush(stdout);
                    if (hero) unlock(SH_A_CURSE_YOU);
                    bao_up = 0;
                }
            }
        }
    } else { fighters_max = 0; result_seen = 0; bao_up = 0; memset(seat_used, 0, sizeof seat_used); }
    if (mod == 0x0Eu && story_loaded() && !sh_story_cheats()) unlock(SH_A_FALL_OF_HERO);
    if (mod == 0x11u) {
        if (!credits_seen && story_loaded() && !sh_story_cheats()) {
            const int school = rd8(REC + 0x0C);
            if (school < 6) {
                schools |= 1 << school; save();
                unlock(SH_A_STORY_END);
                unlock(SH_A_SCHOOL_0 + school);
                if (schools == 63) unlock(SH_A_ALL_SCHOOLS);
            }
        }
        credits_seen = 1;
    } else credits_seen = 0;
    if (mod != 9u || !story_loaded() || sh_story_cheats()) return;   /* the rest: in the story's towns and fields */
    unlock(SH_A_STORY_START);
    const int level = rd8(REC + 0x01); const unsigned copper = rd16(REC + 0x1E);
    if (level >= 15) unlock(SH_A_LEVEL_15);
    if (level >= 30) unlock(SH_A_LEVEL_30);
    if (copper >= 1000) unlock(SH_A_COPPER_1000);
    if (copper >= 9999) unlock(SH_A_COPPER_9999);
    if (jun_adult()) unlock(SH_A_COMING_OF_AGE);
    const int place = rd8(REC + 0x07);
    if (place != logged_place) { fprintf(stdout, "shaolin: place %d\n", place); fflush(stdout); logged_place = place; }
    if (place == 1) { if (++lotus_frames >= 120) unlock(SH_A_BLACK_LOTUS); }   /* there for two seconds */
    else lotus_frames = 0;
}

/* ---- Wrapped game routines ------------------------------------------------------------------- */
void __real_func_80030734(CPUState *cpu);
void __wrap_func_80030734(CPUState *cpu) {      /* set hunger (record +0x00) */
    const uint32_t ra = cpu->gpr[31], a0 = cpu->gpr[4] & 0xFFu;
    if (g_psx_ram && a0 == 0 && rd32(ra - 8u) == JAL(0x80030734u) && story_loaded() && !sh_story_cheats()) {
        const uint32_t mod = rd32(MODULE);
        if ((mod == 9u && (ra == 0x801A744Cu || ra == 0x801A7920u)) || (ra == 0x801F4870u && rd32(AREA_MOD) == 0xD3u))
            unlock(SH_A_FIRST_MEAL);
    }
    __real_func_80030734(cpu);
}
/* The five inns: area module ID and the return address of its call to the sleep routine, made right
 * after the stay is paid (or a pass used). Area module 0xD1 also calls it, for a free sleep of a
 * stored length that is not an inn. */
static int inn_call(uint32_t caller) {
    static const uint32_t inns[][2] = {{0xCF, 0x801F3F5Cu}, {0xD0, 0x801F46F0u}, {0xD2, 0x801F3EB4u},
                                       {0xD3, 0x801F3E68u}, {0xD4, 0x801F3A44u}};
    for (unsigned i = 0; i < sizeof inns / sizeof inns[0]; i++)
        if (caller == inns[i][1] && rd32(AREA_MOD) == inns[i][0] && rd32(caller - 8u) == JAL(0x801AFED8u)) return 1;
    return 0;
}
void __real_func_8003A9DC(CPUState *cpu);
void __wrap_func_8003A9DC(CPUState *cpu) {      /* a fade; from 0x801AFF34 it is the sleep routine's */
    const uint32_t ra = cpu->gpr[31];
    if (g_psx_ram && ra == 0x801AFF3Cu && rd32(MODULE) == 9u && rd32(0x001AFF34u) == JAL(0x8003A9DCu) &&
        story_loaded() && !sh_story_cheats()) {
        const uint32_t caller = rd32(cpu->gpr[29] + 44u);   /* the sleep routine's own return address */
        if (inn_call(caller)) {
            load(); inn_nights++; save();
            fprintf(stdout, "shaolin: inn night %d (from %08X)\n", inn_nights, caller); fflush(stdout);
            if (inn_nights >= 10) unlock(SH_A_INN_10);
        }
    }
    __real_func_8003A9DC(cpu);
}
void __real_func_8003AD8C(CPUState *cpu);
void sh_gauntlet_pose_over(CPUState *cpu);      /* sh_gauntlet.c */
void __wrap_func_8003AD8C(CPUState *cpu) {      /* frame-interval getter; the result banner calls it */
    const uint32_t ra = cpu->gpr[31];
    if (cpu->pc == 0u || cpu->pc == 0x8003AD8Cu) sh_gauntlet_pose_over(cpu);
    if (g_psx_ram && !result_seen && ra == 0x801C6208u && rd32(MODULE) == 4u && rd32(0x001C6200u) == JAL(0x8003AD8Cu)) {
        result_seen = 1;
        const int kind = (int)cpu->gpr[22] + 1, winner = (int)cpu->gpr[17];
        const int versus = last_menu_module == 0x12u && !time_attack;
        int win = 0;
        if (kind == 1) win = 1;                                              /* WINNER */
        else if (kind == 4 && winner >= 1 && winner <= 8) win = seat_used[winner - 1];   /* nP WINS */
        fprintf(stdout, "shaolin: fight result kind %d winner %d fighters %d versus %d human win %d\n",
                kind, winner, fighters_max, versus, win); fflush(stdout);
        if (sh_online_session()) unlock(SH_A_ONLINE);
        if (versus && win) {
            unlock(SH_A_VS_WIN);
            if (fighters_max >= 8) unlock(SH_A_VS_EIGHT);
        }
    }
    __real_func_8003AD8C(cpu);
}
