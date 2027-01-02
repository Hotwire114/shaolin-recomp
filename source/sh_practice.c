/* Shaolin Recomp: PRACTICE, a fight to learn in.
 * LGPL-2.1-or-later. Original author code. No game data is included: fighters, styles and the
 * move lists come from the player's own disc while the game runs.
 *
 * An entry in Versus' Mode Select, after GAUNTLET. The player picks a character, a style and a
 * place as for VS. COMPUTER, then fights one opponent who stands still, blocks or fights back.
 * Nobody is knocked out: health stops just short of nothing (every hit takes it through 0x8001F80C)
 * and comes back on its own after a moment without a hit; who is thrown off the edge of a ring
 * (state 14) lands on it instead and gets up. START opens a menu in place of the game's
 * QUIT GAME box: what the opponent does, who it is, its style, the buttons on screen, the moves
 * of the player's style, and the way out.
 *
 * How it stands on the game's own fight (sh_gauntlet.c has the map of it):
 *   - It is laid out like a Gauntlet, so any fighter and style can be read in while it runs; two
 *     of the three computer slots stay empty. Voices belong to a slot: women come in slot 3.
 *   - An opponent who stands or blocks isn't the computer's: its computer flag (0x1000) is off,
 *     0x200000 tells the fight to leave its buttons alone (0x801B2E3C), and they are set here:
 *     none, or the one that blocks (fighter + 0xDF0, as the game assigned it).
 *   - The menu uses the game's pause (the thread 0x801C7088): its words are left out, its box is
 *     made larger, and the pad goes to the menu. START is passed on to close it, and the flag at
 *     0x801C8224 is the game's own YES to QUIT GAME.
 *   - The move lists are the ones the story shows when a skill is learned (OVER.FLD entry 6, seven
 *     texts a style, pointers from 0x1B704).
 *
 * Offline only, like GAUNTLET. State lives in guest RAM (unused kernel area), so save states carry it. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cpu_state.h"
#include "sh_fight.h"

extern uint8_t *g_psx_ram;
int sh_online_session(void);   /* shaolin_pc.c */

#define MODULE       0x001A13D8u
#define SETUP_CHAR   0x00174D58u
#define SETUP_STYLE  0x00174D5Cu
#define FIGHT        0x00174D88u
#define N_FIGHTERS   0x000680F0u
#define PAD0_HELD    0x001880F0u
#define PAD0_PRESSED 0x001880F2u
#define PAUSED       0x0005D8A4u
#define SCREEN_W     0x0005D9B4u
#define QUIT_FLAG    0x001C8224u
#define BOX_FILL     0x001D8AA8u                /* two fills (+0x30) in two buffers (+0x10) */
#define BOX_FRAME    0x001D8B08u                /* two open frames (+0x1C) in two buffers (+0x38) */
#define BOX_SIDE     0x001D8B78u                /* two left sides (+0x20) in two buffers (+0x10) */
#define PAUSE_FIRST  0x801C7088u
#define PAUSE_LAST   0x801C7774u

#define F(k)         (0x0016D138u + 0xF84u * (uint32_t)(k))
#define F_STYLE  0x004u
#define F_TARGET 0x006u
#define F_STATE  0x034u
#define F_FLAGS  0x058u
#define F_SDATA  0xC50u
#define F_D98    0xD98u
#define F_X      0x0A0u                         /* then height, z; +0x20: what is added to them every frame */
#define F_FLOOR  0x06Cu
#define F_HP     0xDCCu
#define F_HPMAX  0xDCEu
#define F_DOWN   0xDD6u
#define F_BUTTON 0xDE8u                         /* 12 masks: forward, back, two sidesteps, then the buttons */
#define F_HELD   0xEC8u
#define F_PRESS  0xECAu
#define F_AGAIN  0xECCu
#define F_BRAIN  0xF1Cu
#define F_LEVEL  0xF64u
#define F_AITYPE 0xF66u
#define FL_CPU   0x00001000u
#define FL_OUT   0x00000600u
#define FL_KO    0x00000200u
#define FL_HANDS 0x00200000u                    /* the fight leaves this fighter's buttons alone */
#define STYLE_FILE   0x00176A28u
#define STYLE_B_AT   0x0017697Cu

#define LIT      0x80007FEFu                    /* the game's large letters, chosen and not */
#define DIM      0x80007FF4u
#define GOLD     0x80007FF7u
#define SMALL_LIT 0x00007FEFu
#define SMALL_DIM 0x00007FF4u

static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFCu), 4); return v; }
static uint16_t rd16(uint32_t a) { uint16_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFEu), 2); return v; }
static uint8_t rd8(uint32_t a) { return g_psx_ram[a & 0x1FFFFFu]; }
static void wr32(uint32_t a, uint32_t v) { memcpy(g_psx_ram + (a & 0x1FFFFCu), &v, 4); }
static void wr16(uint32_t a, uint16_t v) { memcpy(g_psx_ram + (a & 0x1FFFFEu), &v, 2); }
static void wr8(uint32_t a, uint8_t v) { g_psx_ram[a & 0x1FFFFFu] = v; }

/* ---- State (guest RAM 0x8000E580, after the Gauntlet's) ------------------------------------------ */
enum { DOES_STAND, DOES_BLOCK, DOES_FIGHT, DOES_N };
enum { M_DOES, M_WHO, M_STYLE, M_KEYS, M_MOVES, M_BACK, M_QUIT, M_N };
enum { PH_NONE, PH_BELL, PH_ON };
#define KEYS_N 9
typedef struct { uint16_t way, button; } Key;   /* what was held of the pad's cross; what was pressed with it */
typedef struct {
    uint32_t magic;
    uint8_t does, who, style, hide_keys;        /* the menu's choices: who is a place in the roster */
    uint8_t phase, slot, coming, have_who;      /* the opponent's slot; it is walking in; who it is now */
    uint8_t have_style, row, page, leave;
    uint8_t since[2];                           /* frames since the last hit: the player, the opponent */
    uint16_t hits, damage, combo_t, key_t;
    uint16_t walk_t, way;
    Key key[KEYS_N];
} State;
#define ST ((State *)(void *)(g_psx_ram + 0xE580u))
#define MAGIC 0x31415250u                       /* "PRA1" */
_Static_assert(sizeof(State) <= 0x80, "state fits below the Gauntlet's reach");

static int ready(void) { return g_psx_ram && ST->magic == MAGIC; }
static int practice_fight(void) { return ready() && sh_fight_mode() == SH_MODE_PRACTICE && rd8(FIGHT) == 4u && rd8(FIGHT + 2u) == 3u && rd32(N_FIGHTERS) == 4u; }
static int menu_open(void) { return practice_fight() && rd32(MODULE) == 4u && ST->phase == PH_ON && rd8(PAUSED); }

static const char *const does_name[DOES_N] = {"STANDS", "BLOCKS", "FIGHTS"};
static const char *const style_name[7] = {"SHAOLIN", "JEET KUNE DO", "TAI CHI", "EIGHT EXTREMITIES", "HUNG GAR", "DRUNKEN", "BOSS"};

static uint8_t other_style(uint8_t s, int dir) {   /* never the player's own: the game shares equal styles */
    do s = (uint8_t)((s + 7 + dir) % 7); while (s == rd8(SETUP_STYLE));
    return s;
}

/* ---- The opponent --------------------------------------------------------------------------------- */
static uint32_t flags_of(int k) { return rd32(F(k) + F_FLAGS); }
static int slot_for(uint8_t id) { return sh_fight_woman(id) ? 3 : 1; }
static void full_health(int k) { wr16(F(k) + F_HP, 512u); wr16(F(k) + F_HPMAX, 512u); }
static void reset_counts(void) { State *p = ST; p->hits = p->damage = p->combo_t = 0; p->since[0] = p->since[1] = 0; }

/* Before the fight's data is loaded, from sh_gauntlet_load: who starts. */
void sh_practice_load(void) {
    State *p = ST;
    if (p->magic != MAGIC) {
        memset(p, 0, sizeof *p);
        p->magic = MAGIC; p->who = (uint8_t)sh_fight_place(37);      /* a student of the temple */
        p->style = 3u;
    }
    p->phase = PH_NONE; p->coming = 0; p->leave = 0; p->row = p->page = 0;
    if (p->style > 6u || p->style == rd8(SETUP_STYLE)) p->style = other_style(p->style > 6u ? 0 : p->style, 1);
    const uint8_t id = sh_fight_roster(p->who, NULL);
    p->slot = (uint8_t)slot_for(id);
    for (uint32_t k = 1; k < 4; k++) { wr8(SETUP_CHAR + k, k == p->slot ? id : k == 3u ? 19u : 37u); wr8(SETUP_STYLE + k, p->style); }
    p->have_who = p->who; p->have_style = p->style;
    sh_fight_set_style(p->style);
}
static void begin(void) {
    State *p = ST;
    p->phase = PH_BELL; p->coming = 0; p->leave = 0; p->key_t = 0; p->way = 0;
    memset(p->key, 0, sizeof p->key);
    reset_counts();
    for (int k = 1; k < 4; k++) if (k != p->slot) sh_fight_park(k);
    full_health(0); full_health(p->slot);
    wr16(F(0) + F_TARGET, p->slot);
    wr32(FIGHT + 0x10u, 100000u);               /* a fighter may come back (0x801B233C) while there are more to come */
}
/* Another fighter or style was chosen: this one goes, the new one walks in from the ring's edge. */
static void change(CPUState *cpu) {
    State *p = ST;
    const uint8_t id = sh_fight_roster(p->who, NULL);
    for (int k = 1; k < 4; k++) sh_fight_park(k);
    if (p->have_style != p->style && !sh_fight_load_style(p->style)) p->style = p->have_style;
    p->have_style = p->style;
    const int k = slot_for(id);
    if (!sh_fight_load_character(cpu, k, id)) { p->who = p->have_who; return; }   /* tried again with the old one */
    p->have_who = p->who; p->slot = (uint8_t)k;
    const uint32_t f = F(k);
    wr16(f + F_STYLE, p->style); wr8(SETUP_STYLE + (uint32_t)k, p->style);
    wr32(STYLE_FILE + 4u * (uint32_t)k, 1u); wr32(f + F_SDATA, rd32(STYLE_B_AT));
    wr32(f + F_FLAGS, FL_CPU | FL_KO);
    wr32(f + F_D98, rd32(f + F_D98) & ~0x200u);
    wr16(f + F_DOWN, 1u);
    wr32(f + F_STATE, 0x19u);
    p->coming = 1; p->walk_t = 0;
    reset_counts();
    fprintf(stdout, "shaolin: practice: %s, %s, slot %d\n", sh_fight_name(id), style_name[p->style], k); fflush(stdout);
}
static int at_ease(int k) { const uint32_t s = rd32(F(k) + F_STATE); return s == 0u || s == 6u; }   /* standing, walking */

#define S_LIES  8u
#define S_HANGS 13u
#define S_FALLS 14u
/* Off the edge: back onto it, lying down, about to get up. */
static void back_in(CPUState *cpu, int k) {
    const uint32_t f = F(k);
    for (uint32_t i = 0; i < 3u; i++) {
        const int32_t at = (int32_t)rd32(f + F_X + 4u * i);
        wr32(f + F_X + 4u * i, i == 1u ? 0u : (uint32_t)(at - at / 6));
        wr32(f + F_X + 0x20u + 4u * i, 0u);
    }
    wr32(f + F_FLOOR, 0u);
    wr32(f + F_FLAGS, flags_of(k) & ~(uint32_t)(FL_OUT | 0x800u));
    wr32(f + F_STATE, S_LIES); wr16(f + F_DOWN, 24u);
    sh_fight_move(cpu, k, 0x1Au);
}
/* Before any part of the fight hands over to the next, so before the fight asks who is out. */
void sh_practice_yield(CPUState *cpu) {
    const State *p = ST;
    if (!practice_fight() || rd32(MODULE) != 4u || p->phase != PH_ON) return;
    if (rd32(F(0) + F_STATE) == S_FALLS || (flags_of(0) & FL_OUT)) back_in(cpu, 0);
    if (!p->coming && (rd32(F(p->slot) + F_STATE) == S_FALLS || (flags_of(p->slot) & FL_OUT))) back_in(cpu, p->slot);
}

/* What the opponent does, every frame. */
static void act(void) {
    const State *p = ST;
    const uint32_t f = F(p->slot);
    uint32_t fl = rd32(f + F_FLAGS);
    if (p->does == DOES_FIGHT) {
        if (!(fl & FL_CPU)) { wr32(f + F_BRAIN, 0); wr32(f + F_BRAIN + 4u, 0); }
        wr32(f + F_FLAGS, (fl | FL_CPU) & ~(uint32_t)FL_HANDS);
        wr16(f + F_LEVEL, 60u); wr16(f + F_AITYPE, 0);
        return;
    }
    wr32(f + F_FLAGS, (fl & ~(uint32_t)FL_CPU) | FL_HANDS);
    uint16_t hands = p->does == DOES_BLOCK ? rd16(f + F_BUTTON + 8u) : 0u; const uint16_t before = rd16(f + F_HELD);
    if (rd32(f + F_STATE) == S_HANGS) hands = rd16(f + F_BUTTON);      /* slipped off the edge: climbs back */
    wr16(f + F_HELD, hands); wr16(f + F_PRESS, (uint16_t)(hands & ~before)); wr16(f + F_AGAIN, 0);
}

/* ---- Health, hits ---------------------------------------------------------------------------------- */
#define REST_T   45u                            /* frames without a hit before health comes back */
#define SHOW_T   75u                            /* frames the count stays up after the last hit */
static void health(int who, int k) {            /* who: 0 the player, 1 the opponent */
    State *p = ST;
    const int hp = (int16_t)rd16(F(k) + F_HP);
    if (p->since[who] < 255u) p->since[who]++;
    if (p->since[who] > REST_T && hp < 512) wr16(F(k) + F_HP, (uint16_t)(hp + 24 > 512 ? 512 : hp + 24));
}
/* A hit (0x8001F80C, a0 the health, a1 how much): counted, and never the last of it. */
void __real_func_8001F80C(CPUState *cpu);
void __wrap_func_8001F80C(CPUState *cpu) {
    if ((cpu->pc == 0u || cpu->pc == 0x8001F80Cu) && practice_fight() && rd32(MODULE) == 4u && ST->phase == PH_ON) {
        State *p = ST;
        const uint32_t at = cpu->gpr[4] & 0x1FFFFFu;
        const int who = at == F(0) + F_HP ? 0 : at == F(p->slot) + F_HP ? 1 : -1, much = (int16_t)cpu->gpr[5];
        if (who == 1 && p->coming) cpu->gpr[5] = 0;     /* still walking in */
        else if (who >= 0 && much > 0) {
            const int left = (int16_t)rd16(at);
            p->since[who] = 0;
            if (who) { p->hits++; p->damage = (uint16_t)(p->damage + much); p->combo_t = 0; }
            if (much >= left) cpu->gpr[5] = (uint32_t)(left > 1 ? left - 1 : 0);
        }
    }
    __real_func_8001F80C(cpu);
}
static void counting(void) {
    State *p = ST;
    if (!p->hits) return;
    if (p->combo_t < 0xFFFFu) p->combo_t++;
    if (p->combo_t > SHOW_T) { p->hits = p->damage = p->combo_t = 0; }
}

/* ---- The buttons ------------------------------------------------------------------------------------ */
#define KEYS_T 150u                             /* frames without a button before the list goes */
#define WAYS 0xF000u                            /* up 1000, right 2000, down 4000, left 8000 */
static void keys(void) {
    State *p = ST;
    const uint16_t held = rd16(PAD0_HELD);
    uint16_t pressed = (uint16_t)(rd16(PAD0_PRESSED) & 0x00FFu);       /* not START, SELECT */
    const uint16_t way = (uint16_t)(held & WAYS);
    if (p->key_t < 0xFFFFu) p->key_t++;
    if (!pressed && (way == p->way || !way)) {
        p->way = way;
        if (p->key_t > KEYS_T && !held) memset(p->key, 0, sizeof p->key);
        return;
    }
    if (pressed & ~0xFu) pressed |= (uint16_t)(held & 0x3u);           /* L2 and R2 are held for a move: R2+K */
    Key *k = p->key;
    if (pressed && k[0].button && p->key_t <= 2u && k[0].way == way) k[0].button |= pressed;             /* P+G, not quite at once */
    else if (pressed && !k[0].button && k[0].way == way && way && p->key_t <= 6u) k[0].button = pressed;     /* a direction, then its button */
    else { memmove(k + 1, k, sizeof(Key) * (KEYS_N - 1u)); k[0].way = way; k[0].button = pressed; }
    p->key_t = 0; p->way = way;
}
static void key_text(char *out, size_t n, const Key *k) {
    size_t at = 0;
    char ways[5]; int w = 0;
    /* the fight's small letters have arrows: $ up, % down, ^ left, _ right */
    if (k->way & 0x1000u) ways[w++] = '$';
    if (k->way & 0x4000u) ways[w++] = '%';
    if (k->way & 0x8000u) ways[w++] = '^';
    if (k->way & 0x2000u) ways[w++] = '_';
    ways[w] = 0; out[0] = 0;
    /* in the order of the move lists: R2+K, P+G, direction+P, but triangle+direction */
    static const struct { uint8_t i; const char *name; } order[8] = {{4, "L1"}, {5, "L2"}, {6, "R1"}, {7, "R2"}, {1, "P"}, {2, "K"}, {0, "G"}, {3, "&"}};
    const int after = k->button == rd16(F(0) + F_BUTTON + 8u + 2u * 3u);
    if (w && !after) at = (size_t)snprintf(out, n, "%s", ways);
    for (int i = 0; i < 8 && at < n; i++)
        if (k->button & rd16(F(0) + F_BUTTON + 8u + 2u * (uint32_t)order[i].i)) at += (size_t)snprintf(out + at, n - at, "%s%s", at ? "+" : "", order[i].name);
    if (w && after && at < n) snprintf(out + at, n - at, "+%s", ways);
}

/* ---- The move lists ---------------------------------------------------------------------------------- */
#define FIELD_BASE 0x801A13D8u
#define MOVES_AT   0x0001B704u
#define PAGES      7
static const char *move_text(uint8_t style, int page) {     /* NULL: none (the bosses' style, another disc) */
    uint32_t n; const uint8_t *m = sh_fight_over_entry(6, &n);
    if (!m || style > 5u || MOVES_AT + 4u * 42u > n) return NULL;
    uint32_t a; memcpy(&a, m + MOVES_AT + 4u * ((uint32_t)style * PAGES + (uint32_t)page), 4);
    if (a < FIELD_BASE || a - FIELD_BASE + 600u > n) return NULL;
    const char *t = (const char *)m + (a - FIELD_BASE);
    for (int i = 0; i < 600; i++) if (!t[i]) return strchr(t, '<') ? t : NULL;
    return NULL;
}
/* One line, the symbols of the story's large letters turned into the fight's small ones: # right,
 * | left, $ up, % down, ! the dot between two presses, & the triangle. Returns the next line, or NULL. */
static const char *move_line(const char *t, char *out, size_t n) {
    size_t at = 0;
    for (; *t && *t != '\n'; t++) {
        char c = *t;
        if (c == '#') c = '_'; else if (c == '|') c = '^'; else if (c == '!') c = 0x7F;
        if (at + 1u < n) out[at++] = c;
    }
    while (at && out[at - 1u] == ' ') at--;
    out[at] = 0;
    return *t ? t + 1 : NULL;
}

/* ---- Words ---------------------------------------------------------------------------------------------- */
static int width(uint32_t colour, const char *t) {
    if (!(colour & 0x80000000u)) return (int)strlen(t) * 8;
    int w = 0;                                  /* the large letters aren't all as wide (0x80020AB0) */
    for (; *t; t++) w += 16 - (*t == 'I' ? 8 : 0) - (*t >= 'a' && *t <= 'z' ? 3 : 0) - (*t == 't' ? 2 : 0) - (*t == 'l' || *t == 'i' ? 4 : 0);
    return w;
}
static void say_mid(CPUState *cpu, int y, uint32_t colour, const char *t) { sh_fight_say(cpu, rd16(SCREEN_W) / 2 - width(colour, t) / 2, y, colour, t); }
static void say_end(CPUState *cpu, int x, int y, uint32_t colour, const char *t) { sh_fight_say(cpu, x - width(colour, t), y, colour, t); }
/* Only buttons and directions: what to press, not the end of a name. */
static int all_keys(const char *t) { return *t && t[strspn(t, "PKGRL2+(),$%^_&\x7F")] == 0; }
/* What to press: small letters, and the triangle (&), which only the large ones have. */
#define TRI_W 14
static int keys_width(const char *t) { int w = 0; for (; *t; t++) w += *t == '&' ? TRI_W : 8; return w; }
static void say_keys(CPUState *cpu, int x, int y, uint32_t colour, const char *t) {
    while (*t) {
        char part[40]; size_t n = 0;
        if (*t == '&') { sh_fight_say(cpu, x - 1, y - 4, colour | 0x80000000u, "&"); x += TRI_W; t++; continue; }
        while (*t && *t != '&' && n + 1u < sizeof part) part[n++] = *t++;
        part[n] = 0;
        sh_fight_say(cpu, x, y, colour, part); x += 8 * (int)n;
    }
}

static void fight_words(CPUState *cpu) {
    const State *p = ST;
    char t[40];
    say_mid(cpu, 18, SMALL_LIT, "PRACTICE");      /* between the two life bars */
    if (!p->hide_keys)
        for (int i = 0; i < KEYS_N; i++) {
            if (!p->key[i].way && !p->key[i].button) break;
            key_text(t, sizeof t, &p->key[i]);
            say_keys(cpu, 24, 62 + 12 * i, i ? SMALL_DIM : SMALL_LIT, t);
        }
    if (p->hits) {
        snprintf(t, sizeof t, p->hits == 1u ? "%u HIT" : "%u HITS", p->hits);
        say_end(cpu, rd16(SCREEN_W) - 24, 62, LIT, t);
        snprintf(t, sizeof t, "DAMAGE %u", p->damage);
        say_end(cpu, rd16(SCREEN_W) - 24, 80, SMALL_LIT, t);
    }
}

/* ---- The menu -------------------------------------------------------------------------------------------- */
#define MENU_W 400
#define MENU_H 168
#define MENU_Y 36
static void box(int x, int y, int w, int h) {
    for (uint32_t buf = 0; buf < 2u; buf++)
        for (uint32_t i = 0; i < 2u; i++) {
            const uint32_t fill = BOX_FILL + 0x10u * buf + 0x30u * i, frame = BOX_FRAME + 0x38u * buf + 0x1Cu * i, side = BOX_SIDE + 0x20u * i + 0x10u * buf;
            const int j = (int)i;
            wr16(fill + 8u, (uint16_t)x); wr16(fill + 10u, (uint16_t)y); wr16(fill + 12u, (uint16_t)w); wr16(fill + 14u, (uint16_t)h);
            wr16(frame + 8u, (uint16_t)x); wr16(frame + 10u, (uint16_t)(y + j));
            wr16(frame + 12u, (uint16_t)(x + w - j)); wr16(frame + 14u, (uint16_t)(y + j));
            wr16(frame + 16u, (uint16_t)(x + w - j)); wr16(frame + 18u, (uint16_t)(y + h - j));
            wr16(frame + 20u, (uint16_t)x); wr16(frame + 22u, (uint16_t)(y + h - j));
            wr16(side + 8u, (uint16_t)(x + j)); wr16(side + 10u, (uint16_t)y);
            wr16(side + 12u, (uint16_t)(x + j)); wr16(side + 14u, (uint16_t)(y + h - j));
        }
}
/* Widescreen (runtime-CMakeLists.txt, gpu.c copy): the HUD's pieces are held to the left, the middle or the
 * right of the wide picture, each for itself. While this frame has the menu, all that is inside its box
 * belongs to one panel in the middle. Only the picture: nothing of the game's reads it. */
static int panel;
int sh_ws_panel(int32_t *x, int32_t *y, int32_t *w, int32_t *h) {
    if (!panel || !practice_fight() || rd32(MODULE) != 4u) return 0;
    if (x) { *x = rd16(SCREEN_W) / 2 - MENU_W / 2; *y = MENU_Y; *w = MENU_W + 1; *h = MENU_H + 1; }   /* its lines are 1 wide */
    return 1;
}
static void menu_words(CPUState *cpu) {
    const State *p = ST;
    panel = 1;
    const int left = rd16(SCREEN_W) / 2 - MENU_W / 2, right = left + MENU_W;
    box(left, MENU_Y, MENU_W, MENU_H);
    if (p->page) {                              /* the moves of the player's style */
        char t[40]; int y = MENU_Y + 12;
        const uint8_t style = rd8(SETUP_STYLE);
        const char *at = move_text(style, p->page - 1);
        int lines = 0, blank = 1;                 /* those with something on them, the heading too */
        for (const char *c = at; c && *c; c++) { if (*c == '\n') blank = 1; else if (*c != ' ' && blank) { blank = 0; lines++; } }
        const int step = lines > 9 ? 10 : 15;
        for (int i = 0; at && i < 14; i++) {
            at = move_line(at, t, sizeof t);
            char *s = t; while (*s == ' ') s++;
            if (!*s) continue;
            char *end = s + strlen(s);
            if (*s == '<') {                    /* the heading */
                if (end[-1] == '>') end[-1] = 0;
                s++;
                if (!strncmp(s, "Gained ", 7)) { s += 7; if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 32); }   /* said when a skill is learned */
                say_mid(cpu, y, SMALL_LIT, s); y += 16;
                continue;
            }
            char *keys = s > t ? s : NULL;      /* a line of its own, or after two spaces: what to press */
            for (char *c = end; !keys && c > s + 2; c--) if (c[-1] == ' ' && c[-2] == ' ') keys = c;
            if (!keys || (keys == s && *s != '(')) {       /* one space only: a name, or the end of one, then what to press */
                char *gap = strrchr(s, ' ');
                if (gap && all_keys(gap + 1)) { keys = gap + 1; *gap = 0; }
            }
            if (keys) { say_keys(cpu, right - 40 - keys_width(keys), y, SMALL_LIT, keys); if (keys > s) keys[-1] = 0; }
            if (keys != s) sh_fight_say(cpu, left + 40, y, SMALL_DIM, s);
            y += step;
        }
        snprintf(t, sizeof t, "^ %u/%u _", p->page, PAGES);
        say_mid(cpu, MENU_Y + MENU_H - 14, SMALL_LIT, t);
        return;
    }
    static const char *const label[M_N] = {"OPPONENT", "FIGHTER", "STYLE", "BUTTONS", "MOVES", "BACK TO FIGHT", "QUIT"};
    for (int r = 0; r < M_N; r++) {
        const int y = MENU_Y + 14 + 21 * r;
        const uint32_t c = r == p->row ? LIT : DIM;
        const char *name = NULL;
        if (r >= M_BACK) { say_mid(cpu, y, c, label[r]); continue; }
        sh_fight_say(cpu, left + 16, y, c, label[r]);
        if (r == M_DOES) name = does_name[p->does % DOES_N];
        else if (r == M_WHO) sh_fight_roster(p->who, &name);
        else if (r == M_STYLE) name = style_name[p->style % 7u];
        else if (r == M_KEYS) name = p->hide_keys ? "HIDDEN" : "SHOWN";
        else name = move_text(rd8(SETUP_STYLE), 0) ? style_name[rd8(SETUP_STYLE) % 7u] : "NONE";   /* the bosses' style has no list */
        if (width(LIT, name) <= MENU_W - 32 - width(LIT, label[r]) - 8) say_end(cpu, right - 16, y, c, name);
        else say_end(cpu, right - 16, y + 4, c & 0xFFFFu, name);          /* a long name: the small letters */
    }
}

/* The pad while the menu is up (from pc_menu.c, every VBlank; a pad's bits, 0 = pressed). */
#define B_START 0x0008u
#define B_UP    0x0010u
#define B_RIGHT 0x0020u
#define B_DOWN  0x0040u
#define B_LEFT  0x0080u
#define B_TRI   0x1000u
#define B_CIRC  0x2000u
#define B_CROSS 0x4000u
static void menu_key(uint16_t k) {
    State *p = ST;
    const int dir = k & B_LEFT ? -1 : k & (B_RIGHT | B_CROSS | B_CIRC) ? 1 : 0;
    if (p->page) {
        if (k & (B_TRI | B_CROSS | B_CIRC)) p->page = 0;
        else if (k & (B_LEFT | B_UP)) p->page = (uint8_t)(p->page > 1u ? p->page - 1u : PAGES);
        else if (k & (B_RIGHT | B_DOWN)) p->page = (uint8_t)(p->page < PAGES ? p->page + 1u : 1u);
        return;
    }
    if (k & B_UP) { p->row = (uint8_t)((p->row + M_N - 1) % M_N); return; }
    if (k & B_DOWN) { p->row = (uint8_t)((p->row + 1) % M_N); return; }
    if (k & B_TRI) { p->leave = 1; return; }
    if (!dir) return;
    const int yes = (k & (B_CROSS | B_CIRC)) != 0;
    switch (p->row) {
    case M_DOES: p->does = (uint8_t)((p->does + DOES_N + dir) % DOES_N); break;
    case M_WHO: { const int n = sh_fight_roster_n(); p->who = (uint8_t)((p->who + n + dir) % n); break; }
    case M_STYLE: p->style = other_style(p->style, dir); break;
    case M_KEYS: p->hide_keys = !p->hide_keys; break;
    case M_MOVES: if (yes && move_text(rd8(SETUP_STYLE), 0)) p->page = 1; break;
    case M_BACK: if (yes) p->leave = 1; break;
    case M_QUIT: if (yes) { wr8(QUIT_FLAG, 1); p->leave = 1; } break;
    }
}
uint16_t sh_practice_pad(int slot, uint16_t buttons) {
    static uint16_t last = 0xFFFFu, keep; static int rep, was;
    if (sh_online_session() || !g_psx_ram) return buttons;
    const int open = menu_open();
    if (slot != 0) return practice_fight() ? 0xFFFFu : buttons;       /* one player's mode */
    const uint16_t held = (uint16_t)~buttons;
    keep &= held;                                                     /* what closed the menu isn't a move */
    if (!open) { if (was) { keep = held; was = 0; } last = buttons; return (uint16_t)(buttons | keep); }
    uint16_t pressed = (uint16_t)(held & last);
    last = buttons;
    if (!was) { was = 1; rep = 0; pressed = 0; ST->leave = 0; ST->row = 0; ST->page = 0; }
    const uint16_t ways = held & (B_UP | B_DOWN | B_LEFT | B_RIGHT);  /* held: again and again */
    if (!ways || pressed) rep = 0; else if (++rep > 24 && rep % 6 == 0) pressed |= ways;
    if (!ST->leave) {
        if (pressed & B_START) ST->leave = 1;
        else if (pressed) menu_key(pressed);
    }
    if (!ST->leave) return 0xFFFFu;
    if (ST->leave < 250u) ST->leave++;
    return ST->leave % 60u < 6u ? (uint16_t)~B_START : 0xFFFFu;       /* START, once: a second one would open it again */
}

/* ---- Hooks (called by sh_gauntlet.c's) ------------------------------------------------------------------- */
/* The top of each frame of the fight's loops. where: 1 before the bell, 2 the fight. */
void sh_practice_frame(CPUState *cpu, int where) {
    panel = 0;
    if (!practice_fight()) return;
    State *p = ST;
    if (where == 1) { if (p->phase != PH_BELL) begin(); return; }
    if (p->phase == PH_NONE) return;                                   /* this fight wasn't loaded for it */
    p->phase = PH_ON;
    if (rd8(PAUSED)) return;                                           /* the menu: sh_practice_font */
    if (p->coming) {
        if (!(flags_of(p->slot) & FL_OUT)) { p->coming = 0; full_health(p->slot); reset_counts(); wr16(F(0) + F_TARGET, p->slot); }
        else if (++p->walk_t > 90u) { p->coming = 0; change(cpu); }    /* never came: once more */
    } else {
        act();
        health(1, p->slot);
        if ((p->who != p->have_who || p->style != p->have_style) && at_ease(0) && at_ease(p->slot)) change(cpu);
    }
    health(0, 0);
    counting(); keys();
    fight_words(cpu);
}
/* The text routine in a fight: 1 = leave this text out (the pause box's words). The menu's are written
 * in place of the first of them, so they come and go in the same frame as the box. */
int sh_practice_font(CPUState *cpu) {
    static int writing;
    const uint32_t ra = cpu->gpr[31];
    if (writing || ra < PAUSE_FIRST || ra >= PAUSE_LAST || !practice_fight() || ST->phase != PH_ON) return 0;
    if (!panel) { writing = 1; menu_words(cpu); writing = 0; }
    return 1;
}
