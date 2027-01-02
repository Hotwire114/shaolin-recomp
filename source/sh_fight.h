/* Shaolin Recomp: what sh_gauntlet.c (GAUNTLET) and sh_practice.c (PRACTICE) share.
 * LGPL-2.1-or-later. Original author code. */
#ifndef SH_FIGHT_H
#define SH_FIGHT_H
#include <stdint.h>
#include "cpu_state.h"

/* Mode Select's two extra entries; 0 = one of the game's own. */
enum { SH_MODE_NONE, SH_MODE_GAUNTLET, SH_MODE_PRACTICE };
int sh_fight_mode(void);

/* sh_gauntlet.c: fighters and styles from the disc, into a fight that is set out for them */
int sh_fight_load_character(CPUState *cpu, int slot, uint8_t id);
int sh_fight_load_style(uint8_t style);
void sh_fight_set_style(uint8_t style);                 /* the style the fight is loaded with */
void sh_fight_park(int slot);                           /* out of the fight and out of sight */
void sh_fight_move(CPUState *cpu, int slot, uint32_t n);   /* one of the moves every style has (0x800680F8) */
void sh_fight_say(CPUState *cpu, int x, int y, uint32_t colour, const char *text);   /* 39 letters at most */
const uint8_t *sh_fight_over_entry(uint32_t i, uint32_t *bytes);                     /* of BIN\OVER.FLD */
const char *sh_fight_name(uint8_t id);
int sh_fight_woman(uint8_t id);
int sh_fight_roster_n(void);
uint8_t sh_fight_roster(int place, const char **name);
int sh_fight_place(uint8_t id);

/* sh_practice.c */
void sh_practice_load(void);
void sh_practice_frame(CPUState *cpu, int where);
void sh_practice_yield(CPUState *cpu);
int sh_practice_font(CPUState *cpu);
uint16_t sh_practice_pad(int slot, uint16_t buttons);   /* from pc_menu.c */
int sh_ws_panel(int32_t *x, int32_t *y, int32_t *w, int32_t *h);   /* from the widescreen HUD: the menu's box, if it is up */
#endif
