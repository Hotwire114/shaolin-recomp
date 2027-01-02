/* Shaolin Recomp: GAUNTLET, one fight that never stops.
 * LGPL-2.1-or-later. Original author code. No game data is included: characters, names' letters
 * and fighting styles come from the player's own disc while the game runs.
 *
 * A sixth entry in Versus' Mode Select, next to VS. COMPUTER. The player picks a character, a
 * style and a place as for VS. COMPUTER; then one opponent, and as they fall (and as time goes
 * by) more walk in, up to three at once, all after the player. A boss comes in alone every tenth.
 * It lasts until the player is knocked out; the score is the number of knock-outs. That is not a
 * defeat: the others go, the player's fighter gets up, "12 DEFEATED" comes in in the big letters
 * of WINNER, then the fighter's own winning pose and a box with REPLAY and QUIT.
 *
 * How it stands on the game's own fight:
 *   - It is VS. COMPUTER's fight (kind 4, battle mode 3, 4 fighters): each of the four slots has
 *     its own model, texture and code, and a body that is knocked out flickers and goes. (The
 *     game's own survival mode, battle mode 2, gives every opponent the model of slot 1.)
 *   - The fight's loop 0x801A44D8 ends when the player is out, or when every other slot holds a
 *     fighter with 0x1000 (computer) and 0x200/0x400 (out). A slot that is out here has 0x1000
 *     taken away, so the loop never sees the second case.
 *   - A new fighter: the character's file (\MAIN\MAIN.FLD, entry 15 + id) is read straight from
 *     the disc image and put where the game's loader 0x80014A38 puts it: skeleton (piece 0),
 *     model (1, built into the slot's part of the heap by the game's 0x80024380), texture (2) and
 *     the slot's code (3 + slot). Then the game's own way back in, fighter state 0x19
 *     (0x801B233C): it resets the fighter (0x801ABD64) and walks it in from the ring's edge.
 *   - Room for that: the loader packs the four models one after another. In a Gauntlet each slot
 *     gets the size of the largest one (the loader's heap register is moved up between slots).
 *     Four of the largest models and the two largest styles is what the game has room for anyway.
 *   - The opponents fight in one style at a time (the game keeps two styles in memory: the
 *     player's and theirs). It changes when nobody else is standing: before and after a boss.
 *   - Fairness: only some opponents may attack at once (1, later 2). The others circle at a
 *     distance, using the computer brain's own orders (fighter + 0xF1C: 0 decide, 1 walk to an
 *     angle and distance from the target, 4 wait), and take turns. The one the player goes for
 *     gets the turn at once, so nobody just takes a beating. Nobody attacks a player who is on
 *     the ground or getting up.
 *
 *   - The end: 0x801A44D8 fades the music out (a loop of 32 frames), asks 0x801A8098 who is still
 *     up, starts the banner's thread and plays that fighter's winning pose (0x801A26F4). Here the
 *     fade is held until the player's knock-out is taken back and they are on their way up, so
 *     the answer is the player. The banner is drawn here (its thread is not started): WINNER's
 *     letters and quads, but any words. After it, the game's box, with two rows for its three.
 *
 * Offline only: online, Mode Select stays the game's own. State lives in guest RAM (unused kernel
 * area), so save states carry it. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "cpu_state.h"
#include "sh_fight.h"

extern uint8_t *g_psx_ram;
int sh_online_session(void);   /* shaolin_pc.c */
int sh_versus_menu(void);      /* sh_achievements.c: Player Select came from the title's VERSUS row */
uint32_t psx_mod_call_guest(CPUState *cpu, uint32_t function, uint32_t return_address,
                            uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);
uint32_t psx_mod_call_guest_uncharged(CPUState *cpu, uint32_t function, uint32_t return_address,
                                      uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
                                      uint32_t budget_cycles, int *charged);
int psx_mod_read_disc_file(const char *path, void *buffer, uint32_t capacity, uint32_t *size);
int psx_mod_dma_write_ram(uint32_t address, const void *data, uint32_t bytes, int lba);
int psx_mod_psyq_load_image(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t guest_source);

/* ---- The game ---------------------------------------------------------------------------------- */
#define MODULE       0x001A13D8u
#define VBLANKS      0x0006197Cu
#define SETUP_CHAR   0x00174D58u                /* a byte a slot */
#define SETUP_STYLE  0x00174D5Cu
#define FIGHT        0x00174D88u                /* +0 kind, +2 battle mode, +8 flags, +0x10 goal */
#define N_FIGHTERS   0x000680F0u
#define PAD0_PRESSED 0x001880F2u
#define SCREEN_W     0x0005D9B4u                /* 320 in menus, 512 in fights */
#define F(k)         (0x0016D138u + 0xF84u * (uint32_t)(k))
#define F_CHAR   0x002u
#define F_STYLE  0x004u
#define F_TARGET 0x006u
#define F_STATE  0x034u
#define F_FLAGS  0x058u
#define F_POSX   0x0A0u
#define F_POSZ   0x0A8u
#define F_SDATA  0xC50u
#define F_D98    0xD98u
#define F_DRAWN  0xD9Cu
#define F_HP     0xDCCu
#define F_HPMAX  0xDCEu
#define F_DOWN   0xDD6u
#define F_BRAIN  0xF1Cu                         /* order, +4 flag, +8 and +12 its two numbers, +20 event */
#define F_EVENTN 0xF54u
#define F_LEVEL  0xF64u
#define F_AITYPE 0xF66u
#define FL_CPU   0x00001000u
#define FL_OUT   0x00000600u
#define FL_KO    0x00000200u
#define FL_STILL 0x80000000u                    /* the slot's thread leaves the fighter alone */

#define TEXT_MODE_SELECT 0x801A1674u            /* Mode Select's words */
#define TEXT_VS          0x801A1680u
#define TEXT_COMPUTER    0x801A1684u
#define FONT_FN      0x80020AB0u
#define SMALL_LIT    0x00007FEFu
#define SMALL_DIM    0x00007FF4u

#define HEAP         0x80090780u
#define SLOT_BYTES   0x00018C90u                /* the largest model built (101,516 bytes; the Demon's is larger and stays out) */
#define STAGING      0x80161800u                /* above the largest two styles, below the fighters */
#define SKELETON(k)  (0x80174DB0u + 1500u * (uint32_t)(k))
#define CODE(k)      (0x801E6B00u + 0x16C8u * (uint32_t)(k))
#define STYLE_B_AT   0x0017697Cu                /* where the second style's data is */
#define STYLE_A_AT   0x00176978u
#define STYLE_FILE   0x00176A28u                /* a word a slot: 0 the player's style, 1 the other */
#define STYLE_CODES  0x0005D638u                /* OVER.FLD entries, two a style (first slot, others) */
#define STYLE_CODE_B 0x801F3138u
#define SECOND_STYLE 0x0005D8BCu

#define RA_LOADER_YIELD 0x80014CC0u             /* 0x80014A38: after each fighter's model */
#define RA_LOADER_END   0x80014D38u
#define RA_INTRO        0x801A470Cu             /* 0x801A44D8's loops: before the bell */
#define RA_FIGHT        0x801A4760u             /*   the fight */
#define RA_FADE         0x801A492Cu             /*   it is over: the music fades ($s0, 128 to 0 by 4) */
#define RA_BANNER       0x801A4A4Cu             /*   WINNER, LOSER... */
#define RA_BANNER_START 0x801A4A24u             /* 0x8002F2A0: start the banner's thread */
#define RA_BANNER_CHECK 0x801A4A5Cu             /* 0x8002F414: is it still running? */
#define RA_POSE_OVER    0x801A2A80u             /* 0x8003AD8C, after the pose: next, $80174D90 |= 0x10 if a player won */
#define RA_BOX_CONTINUE 0x801A4DCCu             /* 0x80020AB0: the box's three rows */
#define RA_BOX_MENU     0x801A4E1Cu
#define RA_BOX_EXIT     0x801A4EF8u
#define RA_BOX_YIELD    0x801A5028u             /* the box's frame: $s3 is the row, not yet checked for Cross */
#define RA_BOX_TAKEN    0x801A5060u             /* a row was taken */
#define BOX_ONCE        278u                    /* $fp + this: CONTINUE was taken before, leave it out (the game offers it once) */
#define DRAW_BUFFER  0x00176A78u                /* 0 or 1 */
#define DRAW_ENV     0x0017FA74u                /* +0x70: the ordering table */
#define BIG_QUADS    0x801D8BB8u                /* the banner's quads: 26 letters x 2 buffers x 40 bytes */
#define BIG_SHADOWS  0x801D9428u
#define BIG_CLUT     ((499u << 6) | (704u >> 4))
#define BIG_TPAGE    0x001Au                    /* (640, 256), 4 bits a pixel */

static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFCu), 4); return v; }
static uint16_t rd16(uint32_t a) { uint16_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFEu), 2); return v; }
static uint8_t rd8(uint32_t a) { return g_psx_ram[a & 0x1FFFFFu]; }
static void wr32(uint32_t a, uint32_t v) { memcpy(g_psx_ram + (a & 0x1FFFFCu), &v, 4); }
static void wr16(uint32_t a, uint16_t v) { memcpy(g_psx_ram + (a & 0x1FFFFEu), &v, 2); }
static void wr8(uint32_t a, uint8_t v) { g_psx_ram[a & 0x1FFFFFu] = v; }

/* A call of the game's own code from inside one of its calls: everything the game holds is put back,
 * the program counter too (the wrappers look at it). */
typedef struct { uint32_t gpr[32], pc; } Held;
static Held hold(const CPUState *cpu) { Held h; memcpy(h.gpr, cpu->gpr, sizeof h.gpr); h.pc = cpu->pc; return h; }
static void release(CPUState *cpu, const Held *h) { memcpy(cpu->gpr, h->gpr, sizeof h->gpr); cpu->pc = h->pc; }

/* ---- State (guest RAM 0x8000E400: the kernel area below 0x8000F600 is never used) --------------- */
enum { S_EMPTY, S_ENTERING, S_FIGHTING, S_FALLING };
typedef struct {
    uint8_t state, order, chr, boss;
    uint16_t t, turn;                           /* frames in this state; frames of this turn left */
    uint32_t until;                             /* the brain's order runs out (VBlanks) */
} Slot;
typedef struct {
    uint32_t magic;
    uint8_t chosen;                             /* Mode Select stands on GAUNTLET (1) or PRACTICE (2), or its fight is on */
    uint8_t phase;                              /* 0 none, 1 before the bell, 2 fighting, 3 over */
    uint8_t style, boss_wave;
    uint16_t kos, entered, wait, news_t;
    uint16_t best, record;
    uint32_t rng, frame;
    uint8_t news;                               /* whose name is up */
    uint8_t recent[7];
    uint16_t over_t, banner_t;                  /* the end: frames since the knock-out; frames of the banner */
    uint8_t up, row, fresh, laid;               /* the player is getting up; the box's row; a new round is loaded; the
                                                 * slots whose memory was set out here (bits 1-3, and 4: the styles) */
    Slot s[4];
} State;
#define ST ((State *)(void *)(g_psx_ram + 0xE400u))
#define MAGIC 0x32554147u                       /* "GAU2" */
#define ALL_LAID 0x1Eu
#define TEXT_AT 0x0000E500u                     /* four lines of 32 letters for the game's text routine */
_Static_assert(sizeof(State) <= 0x100, "state fits below the text lines");

static uint32_t rnd(uint32_t n) { uint32_t x = ST->rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; ST->rng = x; return n ? x % n : 0; }
static int ready(void) { return g_psx_ram && ST->magic == MAGIC; }
int sh_fight_mode(void) { return ready() && !sh_online_session() ? ST->chosen : SH_MODE_NONE; }
static int laid_fight(void) { return sh_fight_mode() && rd8(FIGHT) == 4u && rd8(FIGHT + 2u) == 3u && rd32(N_FIGHTERS) == 4u; }   /* set out for any fighter */
static int gauntlet_fight(void) { return sh_fight_mode() == SH_MODE_GAUNTLET && laid_fight(); }

/* ---- The best score: [gauntlet] in achievements.ini --------------------------------------------- */
static void ini_path(char *out, size_t n) {
    const char *e = getenv("SHAOLIN_ACHIEVEMENTS");   /* tests: another file */
    if (e && *e) { snprintf(out, n, "%s", e); return; }
    char exe[MAX_PATH]; GetModuleFileNameA(NULL, exe, MAX_PATH);
    char *s = strrchr(exe, '\\'); if (s) *s = 0;
    s = strrchr(exe, '\\'); if (s) *s = 0;
    snprintf(out, n, "%s\\achievements.ini", exe);
}
static int load_best(void) { char p[MAX_PATH + 24]; ini_path(p, sizeof p); return (int)GetPrivateProfileIntA("gauntlet", "best", 0, p); }
static void save_best(int v) { char p[MAX_PATH + 24], t[16]; ini_path(p, sizeof p); snprintf(t, sizeof t, "%d", v); WritePrivateProfileStringA("gauntlet", "best", t, p); }
/* The file has the last word: a save state can bring an older best back. */
static void keep_score(void) {
    State *g = ST;
    const int best = load_best();
    g->record = g->kos > best;
    g->best = (uint16_t)(g->record ? g->kos : best);
    if (g->record) save_best(g->kos);
}

/* ---- Who comes in ------------------------------------------------------------------------------- */
typedef struct { uint8_t id; const char *name; } Who;
static const Who town[] = {{49,"TOWNSMAN"},{52,"TOWNSMAN"},{54,"CREWMAN"},{47,"THIEF"},{71,"OLD MAN"},
                           {55,"OLD WOMAN"},{57,"TOWNSWOMAN"},{70,"CHEF"},{69,"INN KEEPER"},{45,"DOCTOR"}};
static const Who students[] = {{6,"GUANG LONG"},{7,"YANG HUI"},{8,"FEI GONG"},{9,"XIU HEI"},{10,"XING BO"},{11,"ALEX"},
                               {17,"XIAO MEI"},{18,"XU BING"},{19,"LING LEI"},{35,"WU"},{37,"DISCIPLE"},{50,"ZI CHANG"},
                               {72,"PANDA BEAR"},{73,"KAN-KAN"},{74,"LAN-LAN"},{46,"DAI FENG"}};
static const Who masters[] = {{79,"MASTER HUANG"},{80,"MASTER SUN"},{81,"MASTER XIAO"},{82,"MASTER CHEN"},{83,"MASTER LIANG"},
                              {84,"MASTER KUAI"},{76,"ABBOT"},{43,"OLD LAO"},{44,"HERMIT"},{89,"LUO TAI'S DAUGHTER"},{75,"MACHINE PANDA"}};
static const Who bosses[] = {{25,"XIE HU WANG"},{24,"BAO SHAN MEI"},{23,"JIA QIAO TONG ZI"},{22,"YEN BAO KAI"},{21,"XI SE LAN"},{20,"HAN LAO TAI"},{28,"LUO TAI"}};
#define COUNT(a) ((uint32_t)(sizeof(a) / sizeof((a)[0])))
static const char *name_of(uint8_t id) {
    const struct { const Who *w; uint32_t n; } g[] = {{town, COUNT(town)}, {students, COUNT(students)}, {masters, COUNT(masters)}, {bosses, COUNT(bosses)}};
    for (int i = 0; i < 4; i++) for (uint32_t k = 0; k < g[i].n; k++) if (g[i].w[k].id == id) return g[i].w[k].name;
    return "";
}
/* Voices are loaded with the fight, one bank a slot, by the character that starts in it. So slot 3
 * is the women's, 1 and 2 the men's (a child's voice has no slot: the brat stays out). */
#define WOMEN_SLOT 3
static int woman(uint8_t id) { return id == 17u || id == 18u || id == 19u || id == 24u || id == 55u || id == 57u || id == 89u; }
static int boss_turn(uint32_t n) { return n % 10u == 9u; }          /* the tenth, the twentieth... */
static uint8_t pick_boss(uint32_t n) { return bosses[(n / 10u) % COUNT(bosses)].id; }
static int recently(uint8_t id) {
    State *g = ST;
    for (int i = 0; i < 7; i++) if (g->recent[i] == id) return 1;
    for (int k = 1; k < 4; k++) if (g->s[k].state != S_EMPTY && g->s[k].chr == id) return 1;
    return id == rd8(SETUP_CHAR);                                   /* not the player's own double */
}
static uint8_t pick_fighter(uint32_t n, int women) {
    for (int tries = 0; tries < 200; tries++) {
        const uint32_t r = rnd(100);
        const Who *w; uint32_t c;
        if (n < 9u)       { if (r < 65u) { w = town; c = COUNT(town); } else { w = students; c = COUNT(students); } }
        else if (n < 19u) { if (r < 15u) { w = town; c = COUNT(town); } else if (r < 85u) { w = students; c = COUNT(students); } else { w = masters; c = COUNT(masters); } }
        else              { if (r < 45u) { w = students; c = COUNT(students); } else { w = masters; c = COUNT(masters); } }
        const uint8_t id = w[rnd(c)].id;
        if (woman(id) == women && (!recently(id) || (tries > 120 && id != rd8(SETUP_CHAR)))) return id;
    }
    return women ? 19 : 37;
}
static uint8_t pick_style(uint8_t not_this) {                       /* never the player's: the game shares equal styles */
    const uint8_t mine = rd8(SETUP_STYLE);
    for (;;) { const uint8_t s = (uint8_t)rnd(6); if (s != mine && s != not_this) return s; }
}
static uint16_t health_of(uint32_t n, int boss) {
    const uint32_t v = boss ? 360u + 5u * n : 110u + 9u * n;
    return (uint16_t)(v > 512u ? 512u : v);
}
static uint16_t level_of(uint32_t n, int boss) {                    /* 0-100: how often the computer takes its chances */
    const uint32_t v = (boss ? 70u : 45u) + 2u * n;
    return (uint16_t)(v > 100u ? 100u : v);
}
static int most_standing(uint32_t kos, uint32_t frames) { return kos < 1u && frames < 900u ? 1 : kos < 5u ? 2 : 3; }   /* alone for half a minute at most */
static int most_attacking(uint32_t kos) { return kos < 8u ? 1 : 2; }

/* ---- The disc's files --------------------------------------------------------------------------- */
static uint8_t *main_fld, *over_fld; static uint32_t main_n, over_n;
static uint8_t *disc_file(const char *path, uint32_t *n) {
    uint32_t size = 0;
    if (!psx_mod_read_disc_file(path, NULL, 0, &size) || !size) return NULL;
    uint8_t *b = malloc(size + 2048u);
    if (b && psx_mod_read_disc_file(path, b, size, n)) return b;
    free(b); return NULL;
}
static int files(void) {
    if (!main_fld) main_fld = disc_file("MAIN/MAIN.FLD", &main_n);
    if (!over_fld) over_fld = disc_file("BIN/OVER.FLD", &over_n);
    return main_fld && over_fld;
}
/* A .FLD starts with its entries: u16 first sector, u16 sectors, u32 bytes. */
static const uint8_t *entry(const uint8_t *fld, uint32_t n, uint32_t i, uint32_t *bytes) {
    uint16_t sector; uint32_t len;
    memcpy(&sector, fld + 8u * i, 2); memcpy(&len, fld + 8u * i + 4u, 4);
    if (!len || (uint64_t)sector * 2048u + len > n) return NULL;
    *bytes = len; return fld + (uint32_t)sector * 2048u;
}
/* A character's file: u32 pieces, then each piece's start in words (pieces + 1 of them). */
static const uint8_t *piece(const uint8_t *f, uint32_t bytes, uint32_t i, uint32_t *n) {
    uint32_t count, a, b; memcpy(&count, f, 4);
    if (i >= count || 8u + 4u * i + 4u > bytes) return NULL;
    memcpy(&a, f + 4u + 4u * i, 4); a *= 4u;
    memcpy(&b, f + 8u + 4u * i, 4); b *= 4u;
    if (a >= b || b > bytes) return NULL;
    *n = b - a; return f + a;
}

/* Texture and palette of slot k, as the game's 0x8003B084 places them. */
static int load_texture(int k, const uint8_t *tim, uint32_t n) {
    if (n > 0x0016D000u - (STAGING & 0x1FFFFFu) || n < 20u) return 0;
    uint32_t flags; memcpy(&flags, tim + 4, 4);
    if (!(flags & 8u)) return 0;
    uint32_t clut_len; memcpy(&clut_len, tim + 8, 4);
    uint16_t cw, ch, w, h; memcpy(&cw, tim + 16, 2); memcpy(&ch, tim + 18, 2);
    if (8u + clut_len + 12u > n) return 0;
    const uint32_t img = 8u + clut_len;
    memcpy(&w, tim + img + 8u, 2); memcpy(&h, tim + img + 10u, 2);
    if (w > 64u || h > 256u || img + 12u + 2u * w * h > n || (uint32_t)cw * ch > 320u) return 0;
    psx_mod_dma_write_ram(STAGING, tim, n & ~3u, -1);
    return psx_mod_psyq_load_image(rd32(0x0005D688u + 8u * (uint32_t)k), rd32(0x0005D68Cu + 8u * (uint32_t)k), w, h, STAGING + img + 12u)
        && psx_mod_psyq_load_image(rd32(0x0005D648u + 8u * (uint32_t)k), rd32(0x0005D64Cu + 8u * (uint32_t)k), (uint32_t)cw * ch, 1, STAGING + 20u);
}

/* Put character `id` in slot k. Runs in the fight's main thread; no guest time passes. */
static int load_character(CPUState *cpu, int k, uint8_t id) {
    uint32_t bytes, n0, n1, n2, n3;
    const uint8_t *f = entry(main_fld, main_n, 15u + id, &bytes);
    if (!f) return 0;
    const uint8_t *p0 = piece(f, bytes, 0, &n0), *p1 = piece(f, bytes, 1, &n1), *p2 = piece(f, bytes, 2, &n2), *p3 = piece(f, bytes, 3u + (uint32_t)k, &n3);
    if (!p0 || !p1 || !p2 || !p3 || n0 > 1500u || n3 > 0x16C8u || n1 > 0x0016D000u - (STAGING & 0x1FFFFFu)) return 0;
    if (!load_texture(k, p2, n2)) return 0;
    psx_mod_dma_write_ram(SKELETON(k), p0, n0 & ~3u, -1);
    psx_mod_dma_write_ram(CODE(k), p3, n3 & ~3u, -1);
    psx_mod_dma_write_ram(STAGING, p1, n1 & ~3u, -1);
    wr16(F(k) + F_CHAR, id); wr8(SETUP_CHAR + (uint32_t)k, id);

    const Held held = hold(cpu);
    const uint32_t ra = cpu->gpr[31], sp = cpu->gpr[29] - 64u, to = HEAP + SLOT_BYTES * (uint32_t)k;
    psx_mod_call_guest_uncharged(cpu, 0x8001EDA4u, ra, 0x80000000u | F(k), 0, 0, 0, 0, NULL);
    cpu->gpr[29] = sp;
    wr32(sp + 16u, to); wr32(sp + 20u, 1u);
    const uint32_t end = psx_mod_call_guest_uncharged(cpu, 0x80024380u, ra, 0x80000000u | F(k), STAGING, (uint32_t)k, SKELETON(k) + 2u, 0, NULL);
    release(cpu, &held);
    if (end < to || end > to + SLOT_BYTES) { fprintf(stdout, "shaolin: gauntlet: model %u is too large (%u bytes)\n", id, end - to); fflush(stdout); }
    return 1;
}

/* The opponents' style. Only while nobody but the player is standing. */
static int load_style(uint8_t style) {
    uint32_t nd, nc;
    if (!files()) return 0;
    const uint8_t *d = entry(main_fld, main_n, 6u + style, &nd);
    const uint8_t *c = entry(over_fld, over_n, rd8(STYLE_CODES + 2u * style + 1u), &nc);
    const uint32_t at = rd32(STYLE_B_AT);
    if (!d || !c || (at & 0x1FFFFFu) + nd > (STAGING & 0x1FFFFFu) || rd16(SECOND_STYLE) == 0xFFFFu) return 0;
    psx_mod_dma_write_ram(at, d, nd & ~3u, -1);
    psx_mod_dma_write_ram(STYLE_CODE_B, c, (nc + 3u) & ~3u, -1);
    wr16(SECOND_STYLE, style);
    ST->style = style;
    /* All three, in the ring or not: REPLAY starts every fighter afresh, and one that still had the
     * old style's number would look its moves up in the new style's data. */
    for (uint32_t k = 1; k < 4; k++) {
        wr16(F(k) + F_STYLE, style); wr8(SETUP_STYLE + k, style);
        wr32(STYLE_FILE + 4u * k, 1u); wr32(F(k) + F_SDATA, at);
    }
    return 1;
}

/* ---- The four slots ------------------------------------------------------------------------------ */
static uint32_t flags_of(int k) { return rd32(F(k) + F_FLAGS); }
static void set_state(int k, uint8_t s) { ST->s[k].state = s; ST->s[k].t = 0; }
/* Out of the fight and out of sight: knocked out, not drawn, left alone by its thread. */
static void park(int k) {
    wr32(F(k) + F_FLAGS, (flags_of(k) & ~(uint32_t)FL_CPU) | FL_KO | FL_STILL);
    wr32(F(k) + F_STATE, 8u);
    wr32(F(k) + F_DRAWN, 0u);
    wr16(F(k) + F_HP, 0);
    set_state(k, S_EMPTY);
}
static int standing(void) { int n = 0; for (int k = 1; k < 4; k++) if (ST->s[k].state == S_ENTERING || ST->s[k].state == S_FIGHTING) n++; return n; }

static void enter(CPUState *cpu) {
    State *g = ST;
    if (!files()) { g->wait = 300; return; }      /* a save state from another run: the files aren't in yet */
    const uint32_t n = g->entered;
    const int boss = boss_turn(n);
    int k; uint8_t id;
    if (boss) { id = pick_boss(n); k = woman(id) ? WOMEN_SLOT : 1; }
    else {                                      /* an empty slot, any */
        do k = 1 + (int)rnd(3); while (g->s[k].state != S_EMPTY);
        id = pick_fighter(n, k == WOMEN_SLOT);
    }
    if (!load_character(cpu, k, id)) {
        if (boss) { g->entered++; g->boss_wave = 0; }   /* without this boss, then */
        g->wait = 30; return;
    }
    const uint32_t f = F(k);
    wr16(f + F_STYLE, g->style); wr8(SETUP_STYLE + (uint32_t)k, g->style);
    wr32(STYLE_FILE + 4u * (uint32_t)k, 1u); wr32(f + F_SDATA, rd32(STYLE_B_AT));
    /* the game's own way back in (state 0x19, 0x801B233C), from its last frame */
    wr32(f + F_FLAGS, FL_CPU | FL_KO);
    wr32(f + F_D98, rd32(f + F_D98) & ~0x200u);
    wr16(f + F_DOWN, 1u);
    wr32(f + F_STATE, 0x19u);
    set_state(k, S_ENTERING);
    g->s[k].chr = id; g->s[k].boss = (uint8_t)boss; g->s[k].turn = 0; g->s[k].order = 0; g->s[k].until = 0;
    memmove(g->recent + 1, g->recent, sizeof g->recent - 1u); g->recent[0] = id;
    g->entered++;
    g->news = id; g->news_t = boss ? 110u : 75u;
    fprintf(stdout, "shaolin: gauntlet: %u %s enters slot %d\n", n + 1u, name_of(id), k); fflush(stdout);
}

/* The first frame before the bell: one opponent, two empty slots. */
static void begin(void) {
    State *g = ST;
    const uint32_t rng = g->rng ? g->rng : 0x9E3779B9u;
    const uint8_t style = g->style, laid = g->laid;
    memset(g, 0, sizeof *g);
    g->magic = MAGIC; g->chosen = 1; g->phase = 1; g->style = style; g->laid = laid;
    g->rng = rng ^ (rd32(VBLANKS) * 2654435761u) ^ 1u; if (!g->rng) g->rng = 1u;
    g->best = (uint16_t)load_best();
    g->entered = 1; g->wait = 240;
    g->s[1].state = S_FIGHTING; g->s[1].chr = (uint8_t)rd16(F(1) + F_CHAR); g->recent[0] = g->s[1].chr;
    wr16(F(1) + F_HP, health_of(0, 0)); wr16(F(1) + F_HPMAX, health_of(0, 0));
    wr16(F(1) + F_LEVEL, level_of(0, 0)); wr16(F(1) + F_AITYPE, 0);
    park(2); park(3);
    wr32(FIGHT + 0x10u, 100000u);               /* 0x801B233C brings a fighter back while there are more to come */
}

static void knocked_out(int k) {
    State *g = ST;
    const int boss = g->s[k].boss;
    g->kos++;
    const int hp = (int16_t)rd16(F(0) + F_HP), top = (int16_t)rd16(F(0) + F_HPMAX);
    if (hp > 0) { int v = hp + (boss ? 160 : 32); wr16(F(0) + F_HP, (uint16_t)(v > top ? top : v)); }
    wr32(F(k) + F_FLAGS, flags_of(k) & ~(uint32_t)FL_CPU);
    set_state(k, S_FALLING);
    const int left = standing();
    const uint16_t soon = left == 0 ? 25u : 70u;
    if (g->wait > soon) g->wait = soon;
    if (g->kos > g->best) { g->best = g->kos; g->record = 1; }
    fprintf(stdout, "shaolin: gauntlet: %u down\n", g->kos); fflush(stdout);
}

static void slots(CPUState *cpu) {
    State *g = ST;
    for (int k = 1; k < 4; k++) {
        Slot *s = &g->s[k];
        const uint32_t fl = flags_of(k);
        if (s->t < 0xFFFFu) s->t++;
        if (s->state == S_FIGHTING && (fl & FL_OUT)) knocked_out(k);
        else if (s->state == S_FALLING) {       /* the body lies, flickers and goes */
            if ((s->t > 20u && !rd32(F(k) + F_DRAWN) && (rd32(F(k) + F_D98) & 1u)) || s->t > 200u) park(k);
        } else if (s->state == S_ENTERING && !(fl & FL_OUT)) {
            const uint32_t n = g->entered - 1u;
            wr16(F(k) + F_HP, health_of(n, s->boss)); wr16(F(k) + F_HPMAX, health_of(n, s->boss));
            wr16(F(k) + F_LEVEL, level_of(n, s->boss)); wr16(F(k) + F_AITYPE, 0);
            set_state(k, S_FIGHTING);
        } else if (s->state == S_ENTERING && s->t > 60u) { park(k); }
    }
    if (g->wait) g->wait--;
    if (g->wait || (flags_of(0) & FL_OUT)) return;
    const int up = standing();
    const int boss_next = boss_turn(g->entered), boss_here = g->boss_wave && up > 0;
    if (boss_here || up >= (boss_next ? 1 : most_standing(g->kos, g->frame))) return;
    /* a boss, and the first after one: another style, once every body has gone */
    const int swap = boss_next ? g->style != 6u : g->style == 6u;
    if (boss_next || swap) for (int k = 1; k < 4; k++) if (g->s[k].state != S_EMPTY) return;
    if (swap) load_style(boss_next && rd8(SETUP_STYLE) != 6u ? 6u : pick_style(g->style));   /* if it fails: the old one */
    g->boss_wave = (uint8_t)boss_next;
    int empty = 0;
    for (int k = 1; k < 4; k++) empty |= g->s[k].state == S_EMPTY;
    if (!empty) return;
    enter(cpu);
    /* The next one: ten seconds, down to four as it goes on; soon if this one came to an empty ring. */
    const uint32_t gap = 300u > 6u * g->kos + 120u ? 300u - 6u * g->kos : 120u;
    g->wait = (uint16_t)(up == 0 && gap > 105u ? 105u : gap);
}

/* ---- Turns ---------------------------------------------------------------------------------------- */
static double dist0(int k) {
    const double dx = ((int32_t)rd32(F(k) + F_POSX) - (int32_t)rd32(F(0) + F_POSX)) / 4096.0, dz = ((int32_t)rd32(F(k) + F_POSZ) - (int32_t)rd32(F(0) + F_POSZ)) / 4096.0;
    return __builtin_sqrt(dx * dx + dz * dz);
}
#define HALF_TURN 1980                          /* the brain's angles: 3960 to a circle */
static void hold_back(int k, int side, uint32_t now) {
    Slot *s = &ST->s[k];
    const uint32_t b = F(k) + F_BRAIN;
    if ((int16_t)rd16(F(k) + F_EVENTN) >= 0 && rd16(b + 20u) == 2u) wr16(F(k) + F_EVENTN, 0xFFFFu);   /* a plan to attack: no */
    const uint32_t order = rd32(b), st = rd32(F(k) + F_STATE);
    if (order == 2u) { wr32(b, 0); wr32(b + 4u, 0); return; }
    if (st >= 5u && st <= 9u) { s->until = 0; return; }              /* in a move, hit or down */
    const double off = dist0(k) - 2500.0;
    if ((order == 0u || order == 4u) && (off > 600.0 || off < -600.0 || (int32_t)(now - s->until) > 0)) {
        wr32(b + 8u, (uint32_t)(HALF_TURN + side * 900 + (int)rnd(500) - 250));
        wr32(b + 12u, (uint32_t)(2250 + (int)rnd(500)));
        wr32(b + 4u, 2u); wr32(b, 1u);
        s->until = now + 120u + rnd(180);
    } else if (order == 0u) { wr32(b + 8u, 120u); wr32(b + 4u, 2u); wr32(b, 4u); }
}
static void turns(void) {
    State *g = ST;
    const uint32_t now = rd32(VBLANKS), st0 = rd32(F(0) + F_STATE);
    const int mercy = st0 == 8u || st0 == 9u;                         /* the player is down or getting up */
    int up = 0, active = 0;
    for (int k = 1; k < 4; k++) if (g->s[k].state == S_FIGHTING) { up++; if (g->s[k].turn) active++; }
    const int most = most_attacking(g->kos);
    for (int k = 1; k < 4; k++) {
        Slot *s = &g->s[k];
        if (s->state != S_FIGHTING) { s->turn = 0; continue; }
        if (s->turn && up > most && --s->turn == 0u) active--;         /* its turn is over: the next one's */
    }
    /* The one the player goes for fights back: it takes the turn over. */
    const int foe = rd16(F(0) + F_TARGET);
    if (st0 == 5u && foe >= 1 && foe < 4 && g->s[foe].state == S_FIGHTING && !g->s[foe].turn && dist0(foe) < 1600.0) {
        int from = 0;
        for (int k = 1; k < 4; k++) if (g->s[k].turn && (!from || g->s[k].turn < g->s[from].turn)) from = k;
        if (from && active >= most) { g->s[from].turn = 0; active--; }
        g->s[foe].turn = 90u; g->s[foe].order = 0; active++;
        wr32(F(foe) + F_BRAIN, 0); wr32(F(foe) + F_BRAIN + 4u, 0);
    }
    while (active < most && active < up) {                            /* the one who has waited longest */
        int next = 0; uint32_t age = 0;
        for (int k = 1; k < 4; k++) if (g->s[k].state == S_FIGHTING && !g->s[k].turn) {
            const uint32_t a = (uint32_t)g->s[k].order + 1u; if (a > age) { age = a; next = k; } }
        if (!next) break;
        g->s[next].turn = (uint16_t)(130u + rnd(100)); g->s[next].order = 0; active++;
        for (int k = 1; k < 4; k++) if (k != next && g->s[k].order < 255u) g->s[k].order++;
        if (rd32(F(next) + F_BRAIN) == 1u || rd32(F(next) + F_BRAIN) == 4u) { wr32(F(next) + F_BRAIN, 0); wr32(F(next) + F_BRAIN + 4u, 0); }
    }
    int side = -1;
    for (int k = 1; k < 4; k++) {
        if (g->s[k].state != S_FIGHTING) continue;
        if (rd16(F(k) + F_TARGET) != 0u) wr16(F(k) + F_TARGET, 0);     /* all of them after the player */
        if (g->s[k].turn && !mercy) continue;
        hold_back(k, side, now); side = -side;
    }
}

/* ---- The end -------------------------------------------------------------------------------------- */
#define LEAVE_AT   18u                          /* the others flicker from here, as the game's bodies do... */
#define GONE_AT    46u                          /* ...and are gone */
#define GIVE_UP_AT 170u
static void over_start(void) {
    State *g = ST;
    g->phase = 3; g->over_t = g->banner_t = 0; g->up = g->row = g->fresh = 0;
    wr32(FIGHT + 0x10u, 0u);
    for (int k = 1; k < 4; k++) if (g->s[k].state == S_FIGHTING && (flags_of(k) & FL_OUT)) knocked_out(k);   /* both at once: it counts */
    keep_score();
    fprintf(stdout, "shaolin: gauntlet over: %u defeated, best %u\n", g->kos, g->best); fflush(stdout);
}
/* One frame of the fade. Returns 0 while it is to be held. */
static int over_step(CPUState *cpu) {
    State *g = ST;
    const uint32_t t = ++g->over_t;
    for (int k = 1; k < 4; k++) {
        if (g->s[k].state == S_EMPTY) continue;
        if (t >= GONE_AT) park(k);
        else if (t >= LEAVE_AT) wr32(F(k) + F_DRAWN, t & 1u);
    }
    if (!g->up) {
        const uint32_t st = rd32(F(0) + F_STATE);
        const int late = t > GIVE_UP_AT;
        if (st == 8u || late) {                 /* down: not out after all. 0x801B19BC gets up when F_DOWN runs out */
            if (late) {                         /* never landed: stand it up */
                const Held held = hold(cpu);
                psx_mod_call_guest(cpu, 0x801ABD64u, cpu->gpr[31], 0x80000000u | F(0), 0, 1, 0);
                release(cpu, &held);
            }
            wr32(F(0) + F_FLAGS, flags_of(0) & ~(uint32_t)(FL_OUT | FL_STILL));
            wr32(F(0) + F_DRAWN, 1u);
            wr16(F(0) + F_HP, 1u);
            wr16(F(0) + F_DOWN, 24u);
            g->up = 1;
        }
    }
    const uint32_t st = rd32(F(0) + F_STATE);
    return g->up && t >= GONE_AT && (st == 9u || st == 0u || t > GIVE_UP_AT + 60u);
}
/* REPLAY was taken: another first opponent and another style, while nobody is moving. */
static void new_round(CPUState *cpu) {
    State *g = ST;
    if (g->fresh || !files()) return;
    g->fresh = 1;
    load_style(pick_style(g->style));
    const uint8_t id = pick_fighter(0, 0);
    if (load_character(cpu, 1, id)) {
        wr32(F(1) + F_FLAGS, FL_CPU | FL_STILL);
    }
}

/* ---- Words --------------------------------------------------------------------------------------- */
static void say(CPUState *cpu, int line, int x, int y, uint32_t colour, const char *t) {
    const uint32_t at = TEXT_AT + 32u * (uint32_t)line;
    char b[32] = {0}; snprintf(b, sizeof b, "%s", t); memcpy(g_psx_ram + at, b, 32);
    const Held held = hold(cpu);
    psx_mod_call_guest(cpu, FONT_FN, cpu->gpr[31], (uint32_t)x, (uint32_t)y, 0x80000000u | at, colour);
    release(cpu, &held);
}
static void say_mid(CPUState *cpu, int line, int y, uint32_t colour, const char *t) {
    const int w = (int)strlen(t) * ((colour & 0x80000000u) ? 16 : 8);
    say(cpu, line, rd16(SCREEN_W) / 2 - w / 2, y, colour, t);
}
/* The big letters of WINNER, drawn as 0x801C5528 draws them: 40 x 32 quads with a black copy 8, 4
 * behind. That set has A-Z and 1-8: 0 is its O, and 9 is the ring of its 8 on the leg of its 7. */
static int big_n;
static void big_quad(int x, int y, int u, int v, int h, uint8_t light) {
    const uint32_t buf = rd32(DRAW_BUFFER) & 1u, env = rd32(DRAW_ENV);
    if (big_n >= 26 || (env >> 24) != 0x80u) return;
    const uint32_t ot = rd32(env + 0x70u);
    for (int shadow = 0; shadow < 2; shadow++) {
        const uint32_t q = (shadow ? BIG_SHADOWS : BIG_QUADS) + 80u * (uint32_t)big_n + 40u * buf;
        const int x0 = x + (shadow ? 8 : 0), y0 = y + (shadow ? 4 : 0);
        const uint32_t c = shadow ? 0u : light;
        wr32(q + 4u, 0x2C000000u | c << 16 | c << 8 | c);
        for (uint32_t i = 0; i < 4u; i++) {
            const uint32_t at = q + 8u + 8u * i;
            wr16(at, (uint16_t)(x0 + (i & 1u ? 40 : 0))); wr16(at + 2u, (uint16_t)(y0 + (i & 2u ? h : 0)));
            wr8(at + 4u, (uint8_t)(u + (i & 1u ? 40 : 0))); wr8(at + 5u, (uint8_t)(v + (i & 2u ? h : 0)));
        }
        wr16(q + 14u, BIG_CLUT); wr16(q + 22u, BIG_TPAGE);
        const uint32_t slot = ot + (shadow ? 8u : 4u), old = rd32(slot);   /* AddPrim */
        wr32(q, 0x09000000u | (old & 0xFFFFFFu));
        wr32(slot, (old & 0xFF000000u) | (q & 0xFFFFFFu));
    }
    big_n++;
}
static int big_width(const char *t) { int w = 0; for (; *t; t++) w += *t == ' ' ? 20 : 40; return w; }
static void big_text(int x, int y, const char *t, uint8_t light) {
    for (; *t; t++) {
        if (*t == ' ') { x += 20; continue; }
        if (*t == '9') { big_quad(x, y, 160, 160, 16, light); big_quad(x + 4, y + 16, 120, 176, 16, light); }
        else {
            const int i = *t == '0' ? 'O' - 'A' : *t >= '1' && *t <= '8' ? *t - '1' + 27 : *t - 'A';
            big_quad(x, y, i % 6 * 40, i / 6 * 32, 32, light);
        }
        x += 40;
    }
}
#define BANNER_IN   16                          /* it slides in, lights up, settles, stays */
#define BANNER_ALL  84
static void banner(CPUState *cpu) {
    State *g = ST;
    char t[32]; snprintf(t, sizeof t, "%u DEFEATED", g->kos);
    const int n = g->banner_t, left = n < BANNER_IN ? BANNER_IN - n : 0;
    int light = n < BANNER_IN ? 128 : 255 - 16 * (n - BANNER_IN);
    if (light < 128) light = 128;
    big_n = 0;
    big_text(rd16(SCREEN_W) / 2 - (big_width(t) + 8) / 2 + left * 32, 96, t, (uint8_t)light);
    if (n >= BANNER_IN + 8) {
        if (g->record && g->kos) snprintf(t, sizeof t, "NEW BEST"); else snprintf(t, sizeof t, "BEST %u", g->best);
        say_mid(cpu, 1, 144, 0x80007FF7u, t);
    }
    if (g->banner_t < 0xFFFFu) g->banner_t++;
}
static void words(CPUState *cpu) {
    State *g = ST;
    char t[32];
    if (g->phase == 2 || (g->phase == 3 && !g->banner_t)) {
        snprintf(t, sizeof t, "%u", g->kos); say_mid(cpu, 0, 13, 0x80007FF7u, t);   /* between the top lifebars */
        say_mid(cpu, 2, 31, SMALL_DIM, "K.O.");
        if (g->phase == 2 && g->news_t) {
            g->news_t--;
            const char *n = name_of(g->news);
            const uint32_t big = strlen(n) <= 13u ? 0x80007FF7u : SMALL_LIT;
            say_mid(cpu, 1, 52, big, n);
        }
    }
}

/* ---- Hooks --------------------------------------------------------------------------------------- */
/* 0x80020AB0, the text routine (from pc_menu.c). Mode Select draws its title first, before it reads
 * the pad: there the entry is stepped onto. Returns 1 to leave a text out. */
static int box_font(CPUState *cpu) {            /* the box after a Gauntlet: REPLAY and QUIT */
    const uint32_t ra = cpu->gpr[31];
    if (ra == RA_BOX_EXIT) return 1;
    if (ra != RA_BOX_CONTINUE && ra != RA_BOX_MENU) return 0;
    const int quit = ra == RA_BOX_MENU;
    if (!quit) wr32(F(0) + F_FLAGS, flags_of(0) & ~(uint32_t)FL_CPU);   /* sh_gauntlet_pose_over */
    const uint32_t at = TEXT_AT + 96u;
    memcpy(g_psx_ram + at, quit ? "QUIT\0\0\0" : "REPLAY\0", 8);
    cpu->gpr[4] = rd16(SCREEN_W) / 2u - (quit ? 32u : 48u);
    cpu->gpr[5] = rd16(SCREEN_W + 2u) / 2u + (quit ? 10u : (uint32_t)-6);   /* where the game puts two rows */
    cpu->gpr[6] = 0x80000000u | at;
    cpu->gpr[7] = (cpu->gpr[19] & 0xFFFFu) == (uint32_t)quit ? 0x80007FEFu : 0x80007FF4u;
    return 0;
}
int sh_gauntlet_font(CPUState *cpu) {
    if (g_psx_ram && rd32(MODULE) == 4u) return gauntlet_fight() && ST->phase == 3u ? box_font(cpu) : sh_practice_font(cpu);
    if (!g_psx_ram || rd32(MODULE) != 0x12u || sh_online_session()) return 0;   /* online: not a byte of this */
    const uint32_t text = cpu->gpr[6], ra = cpu->gpr[31];
    if (ra == 0x801A21D8u && text == TEXT_MODE_SELECT) {
        State *g = ST;
        if (g->magic != MAGIC) { memset(g, 0, sizeof *g); g->magic = MAGIC; }
        if (g->phase) { if (g->phase == 2u) keep_score(); g->phase = 0; }
        if (!sh_versus_menu()) { g->chosen = 0; return 0; }
        const uint32_t cur = cpu->gpr[21] + 4u;     /* s5: the screen's struct, +4 its cursor */
        const int c = (int16_t)rd16(cur);
        const uint16_t pad = rd16(PAD0_PRESSED);
        const int right = (pad & 0x2000u) != 0, left = (pad & 0x8000u) != 0;
        if (c != 0) g->chosen = 0;
        if (right == left) return 0;
        /* COMPUTER, GAUNTLET, PRACTICE, TWO PLAYERS: the first three are all the game's row 0 */
        if (right && c == 0 && g->chosen < SH_MODE_PRACTICE) { g->chosen++; wr16(cur, 0xFFFFu); wr16(0x001BE2CAu, 0xFFFFu); }
        else if (left && c == 1) { g->chosen = SH_MODE_PRACTICE; }
        else if (left && c == 0 && g->chosen) { g->chosen--; wr16(cur, 1u); wr16(0x001BE2CAu, 0xFFFFu); }
        else if (c == 0) g->chosen = 0;
        return 0;
    }
    if (!sh_fight_mode()) return 0;
    if (ra == 0x801A27F4u && text == TEXT_VS) return 1;
    if (ra == 0x801A2820u && text == TEXT_COMPUTER) {
        const uint32_t at = TEXT_AT + 96u;
        memcpy(g_psx_ram + at, sh_fight_mode() == SH_MODE_PRACTICE ? "PRACTICE\0\0\0\0" : "GAUNTLET\0\0\0\0", 12);
        cpu->gpr[4] = 96u; cpu->gpr[6] = 0x80000000u | at;
    }
    return 0;
}

/* Before the fight's data is loaded (0x80014E18, from sh_bossstyle.c): who starts, and in which style. */
void sh_gauntlet_load(void) {
    if (ready() && !sh_online_session()) ST->laid = 0;
    if (!laid_fight()) return;
    if (!files()) { fprintf(stdout, "shaolin: gauntlet: the disc's files can't be read\n"); fflush(stdout); ST->chosen = 0; return; }
    State *g = ST;
    if (g->chosen == SH_MODE_PRACTICE) { g->phase = 0; sh_practice_load(); return; }
    if (!g->rng) g->rng = rd32(VBLANKS) | 1u;
    g->rng ^= rd32(VBLANKS) * 2654435761u; if (!g->rng) g->rng = 1u;
    g->phase = 0;
    for (int i = 0; i < 7; i++) g->recent[i] = 0xFF;
    for (int k = 1; k < 4; k++) g->s[k].state = S_EMPTY;
    g->style = pick_style(0xFF);
    for (uint32_t k = 1; k < 4; k++) { wr8(SETUP_CHAR + k, pick_fighter(k == 2 ? 9u : 0u, k == WOMEN_SLOT)); g->recent[k] = rd8(SETUP_CHAR + k); wr8(SETUP_STYLE + k, g->style); }
}

/* 0x8003F084, a thread's end of frame. In the loader, between two fighters, $s7 is the heap. */
void __real_func_8003F084(CPUState *cpu);
void __wrap_func_8003F084(CPUState *cpu) {
    if ((cpu->pc == 0u || cpu->pc == 0x8003F084u) && g_psx_ram) sh_practice_yield(cpu);
    if (cpu->gpr[31] == RA_LOADER_YIELD && (cpu->pc == 0u || cpu->pc == 0x8003F084u) && g_psx_ram && laid_fight()) {
        const uint32_t k = cpu->gpr[20], at = HEAP + SLOT_BYTES * k;
        if (k >= 1u && k < 4u && at >= cpu->gpr[23]) { cpu->gpr[23] = at; ST->laid |= (uint8_t)(1u << k); }
    }
    if ((cpu->gpr[31] == RA_BOX_YIELD || cpu->gpr[31] == RA_BOX_TAKEN) && (cpu->pc == 0u || cpu->pc == 0x8003F084u) &&
        g_psx_ram && rd32(MODULE) == 4u && gauntlet_fight() && ST->phase == 3u) {
        State *g = ST;
        if (cpu->gpr[31] == RA_BOX_YIELD) {     /* two rows: past either end is the other one */
            if ((cpu->gpr[19] & 0xFFFFu) > 1u) cpu->gpr[19] = !g->row;
            g->row = (uint8_t)cpu->gpr[19];
        } else if ((cpu->gpr[19] & 0xFFFFu) == 0u) new_round(cpu);
    }
    __real_func_8003F084(cpu);
}
void __real_func_800141C4(CPUState *cpu);
void __wrap_func_800141C4(CPUState *cpu) {      /* where the styles' data goes: after the fourth slot */
    if (cpu->gpr[31] == RA_LOADER_END && (cpu->pc == 0u || cpu->pc == 0x800141C4u) && g_psx_ram && laid_fight()) {
        const uint32_t at = HEAP + SLOT_BYTES * 4u;
        if (at >= cpu->gpr[5]) { cpu->gpr[5] = at; ST->laid |= 0x10u; }
    }
    __real_func_800141C4(cpu);
}

/* 0x8001D944, the camera's lens, once a frame at the top of the fight's loops. */
void __real_func_8001D944(CPUState *cpu);
void __wrap_func_8001D944(CPUState *cpu) {
    const uint32_t ra = cpu->gpr[31];
    if ((ra & 0xFFFFF000u) == 0x801A4000u && (cpu->pc == 0u || cpu->pc == 0x8001D944u) && g_psx_ram &&
        rd32(MODULE) == 4u && gauntlet_fight()) {
        State *g = ST;
        if (ra == RA_INTRO && g->phase != 1u) {
            if (g->laid != ALL_LAID) {          /* not a fight that was loaded for this: an ordinary one, then */
                fprintf(stdout, "shaolin: gauntlet: this fight was not set out for it (%02X)\n", g->laid); fflush(stdout);
                g->chosen = g->phase = 0;
                __real_func_8001D944(cpu);
                return;
            }
            begin();
        }
        if (ra == RA_FIGHT) {
            if (g->phase == 1u) g->phase = 2u;
            if (g->phase == 2u && !rd8(0x0005D8A4u)) {               /* not paused */
                g->frame++;
                slots(cpu); turns();
            }
        } else if (ra == RA_FADE) {
            if (g->phase == 2u) over_start();
            wr16(cpu->gpr[30] + BOX_ONCE, 0);
            if (g->phase == 3u && !over_step(cpu)) cpu->gpr[16] = 128u;   /* hold the fade */
        }
        if (ra == RA_BANNER && g->phase == 3u) banner(cpu);
        words(cpu);
    } else if ((ra == RA_INTRO || ra == RA_FIGHT) && (cpu->pc == 0u || cpu->pc == 0x8001D944u) && g_psx_ram &&
               rd32(MODULE) == 4u && laid_fight()) {
        if (ra == RA_INTRO && ST->laid != ALL_LAID) ST->chosen = 0;   /* not a fight that was loaded for this */
        else sh_practice_frame(cpu, ra == RA_INTRO ? 1 : 2);
    }
    __real_func_8001D944(cpu);
}

/* 0x8003AD8C, from sh_achievements.c. When a player has won VS. COMPUTER, the game goes on to the
 * next fight without the box. It asks whether the winner is a computer (0x1000) right after this
 * call; for that moment the player is. box_font takes it back, before any other thread runs. */
void sh_gauntlet_pose_over(CPUState *cpu) {
    if (cpu->gpr[31] == RA_POSE_OVER && g_psx_ram && rd32(MODULE) == 4u && gauntlet_fight() && ST->phase == 3u)
        wr32(F(0) + F_FLAGS, flags_of(0) | FL_CPU);
}
/* 0x8002F2A0 starts a thread, 0x8002F414 asks after one. The banner's: neither, it is drawn here. */
void __real_func_8002F2A0(CPUState *cpu);
void __wrap_func_8002F2A0(CPUState *cpu) {
    if (cpu->gpr[31] == RA_BANNER_START && (cpu->pc == 0u || cpu->pc == 0x8002F2A0u) && g_psx_ram &&
        rd32(MODULE) == 4u && gauntlet_fight() && ST->phase == 3u) {
        const uint32_t ra = cpu->gpr[31];
        const Held held = hold(cpu);
        psx_mod_call_guest(cpu, 0x8003A3ACu, ra, 6u, 6u, 0, 0);          /* WINNER's sound */
        release(cpu, &held);
        ST->banner_t = 1;
        for (int k = 1; k < 4; k++) wr32(F(k) + F_POSX + 4u, 0x7000u << 12);   /* the target's arrow: out of sight */
        cpu->gpr[2] = 1u; cpu->pc = ra;
        return;
    }
    __real_func_8002F2A0(cpu);
}
void __real_func_8002F414(CPUState *cpu);
void __wrap_func_8002F414(CPUState *cpu) {
    if (cpu->gpr[31] == RA_BANNER_CHECK && (cpu->pc == 0u || cpu->pc == 0x8002F414u) && g_psx_ram &&
        rd32(MODULE) == 4u && gauntlet_fight() && ST->phase == 3u) {
        cpu->gpr[2] = ST->banner_t < BANNER_ALL;                         /* 1: still running */
        cpu->pc = cpu->gpr[31];
        return;
    }
    __real_func_8002F414(cpu);
}

/* ---- For PRACTICE (sh_fight.h) -------------------------------------------------------------------- */
int sh_fight_load_character(CPUState *cpu, int slot, uint8_t id) { return files() && load_character(cpu, slot, id); }
int sh_fight_load_style(uint8_t style) { return load_style(style); }
void sh_fight_set_style(uint8_t style) { ST->style = style; }
void sh_fight_park(int slot) { park(slot); }
void sh_fight_move(CPUState *cpu, int slot, uint32_t n) {
    const Held held = hold(cpu);
    psx_mod_call_guest(cpu, 0x8002203Cu, cpu->gpr[31], 0x80000000u | F(slot), 0x800680F8u, n, 0u);
    release(cpu, &held);
}
void sh_fight_say(CPUState *cpu, int x, int y, uint32_t colour, const char *t) {
    const uint32_t at = 0x0000E600u;            /* after the two modes' state; the routine has read it when it returns */
    char b[40] = {0}; snprintf(b, sizeof b, "%s", t); memcpy(g_psx_ram + at, b, sizeof b);
    if (!b[0]) return;
    const Held held = hold(cpu);
    psx_mod_call_guest(cpu, FONT_FN, cpu->gpr[31], (uint32_t)x, (uint32_t)y, 0x80000000u | at, colour);
    release(cpu, &held);
}
const uint8_t *sh_fight_over_entry(uint32_t i, uint32_t *bytes) { return files() ? entry(over_fld, over_n, i, bytes) : NULL; }
const char *sh_fight_name(uint8_t id) { return name_of(id); }
int sh_fight_woman(uint8_t id) { return woman(id); }
int sh_fight_roster_n(void) { return (int)(COUNT(students) + COUNT(masters) + COUNT(bosses) + COUNT(town)); }
uint8_t sh_fight_roster(int place, const char **name) {
    const struct { const Who *w; uint32_t n; } g[] = {{students, COUNT(students)}, {masters, COUNT(masters)}, {bosses, COUNT(bosses)}, {town, COUNT(town)}};
    uint32_t p = place < 0 || place >= sh_fight_roster_n() ? 0u : (uint32_t)place;
    int i = 0;
    while (p >= g[i].n) p -= g[i++].n;
    if (name) *name = g[i].w[p].name;
    return g[i].w[p].id;
}
int sh_fight_place(uint8_t id) { for (int i = 0; i < sh_fight_roster_n(); i++) if (sh_fight_roster(i, NULL) == id) return i; return 0; }

/* Every VBlank: back at the title, or in the story, nothing is left over. */
void sh_gauntlet_vblank(void) {
    if (!ready() || !ST->chosen) return;
    const uint32_t mod = rd32(MODULE);
    if (!sh_online_session() && (mod == 0x10u || mod == 9u)) { if (ST->phase == 2u) keep_score(); ST->chosen = 0; ST->phase = 0; }
}
