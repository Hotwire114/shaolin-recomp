/* Shaolin Recomp achievements: the list, shared by the game (sh_achievements.c) and the launcher.
 * LGPL-2.1-or-later. Original author code.
 *
 * Kept in achievements.ini next to launcher.ini, in the game folder:
 *   [achievements] <id>=<unlock time, Unix seconds>   (absent or 0 = locked)
 *   [progress]     inn_nights=<n>, schools=<bit set, bit = record +0x0C>
 * and mirrored to achievements.json there (id, name, description, points, unlocked) for other
 * launchers.
 *
 * Points follow the effort each one asks for: 5 for something every player meets in the first
 * hour, 10 for a small goal, 25 for a real milestone (a finished story, an eight-fighter win),
 * 100 for finishing every school. 460 in all.
 *
 * Names are drawn on the pop-up card in the game's small font (8 pixels a letter on a 320-pixel
 * screen), one line: keep them under about 30 letters. Descriptions: one line for the launcher. */
#ifndef SH_ACHIEVEMENTS_H
#define SH_ACHIEVEMENTS_H

typedef struct { const char *id, *name, *desc; int points; int progress_goal; } ShAchievement;

enum {
    SH_A_STORY_START, SH_A_FIRST_MEAL, SH_A_INN_10, SH_A_LEVEL_15, SH_A_LEVEL_30,
    SH_A_COPPER_1000, SH_A_COPPER_9999,
    SH_A_COMING_OF_AGE, SH_A_CURSE_YOU, SH_A_BLACK_LOTUS, SH_A_FALL_OF_HERO, SH_A_STORY_END,
    SH_A_SCHOOL_0, SH_A_SCHOOL_1, SH_A_SCHOOL_2, SH_A_SCHOOL_3, SH_A_SCHOOL_4, SH_A_SCHOOL_5,
    SH_A_ALL_SCHOOLS, SH_A_VS_WIN, SH_A_VS_EIGHT, SH_A_ONLINE,
    SH_A_COUNT
};

/* Schools in the order of STYLE SELECT, which is the value at story record +0x0C. */
static const char *const sh_school_names[6] = {
    "Shaolin", "Jeet Kune Do", "T'ai Chi Chuan", "Eight Extremities Fist", "Hung Gar", "Drunken Boxing"};

static const ShAchievement sh_achievements[SH_A_COUNT] = {
    {"story_start",  "A NEW PATH",        "Begin a story at any temple.", 5, 0},
    {"first_meal",   "FIRST MEAL",        "Buy a meal at a restaurant in the story.", 5, 0},
    {"inn_10",       "WELL RESTED",       "Sleep at an inn 10 times.", 10, 10},
    {"level_15",     "RISING STUDENT",    "Reach level 15 in a story.", 10, 0},
    {"level_30",     "SEASONED FIGHTER",  "Reach level 30 in a story.", 25, 0},
    {"copper_1000",  "HEAVY PURSE",       "Carry 1,000 copper in a story.", 10, 0},
    {"copper_9999",  "FULL PURSE",        "Carry 9,999 copper, the most a purse holds.", 25, 0},
    {"coming_of_age", "COMING OF AGE",    "Grow up: become an adult in a story.", 10, 0},
    {"curse_you",    "CURSE YOU!",        "Defeat Bao Shan Mei, Han Lao Tai's follower, in the Jeet Kune Do story.", 10, 0},
    {"black_lotus",  "ENTER THE BLACK LOTUS", "Reach the Black Lotus Temple, Han Lao Tai's stronghold, in any story.", 10, 0},
    {"fall_of_hero", "THE FALL OF A HERO", "Join Han Lao Tai at the end of the T'ai Chi Chuan story.", 25, 0},
    {"story_end",    "THE STORY ENDS",    "Finish the story in any school.", 25, 0},
    {"school_shaolin",  "SHAOLIN",        "Finish the story as a Shaolin student.", 25, 0},
    {"school_jkd",      "JEET KUNE DO",   "Finish the story as a Jeet Kune Do student.", 25, 0},
    {"school_taichi",   "T'AI CHI CHUAN", "Finish the story as a T'ai Chi Chuan student.", 25, 0},
    {"school_bajiquan", "EIGHT EXTREMITIES", "Finish the story as an Eight Extremities Fist student.", 25, 0},
    {"school_hunggar",  "HUNG GAR",       "Finish the story as a Hung Gar student.", 25, 0},
    {"school_drunken",  "DRUNKEN BOXING", "Finish the story as a Drunken Boxing student.", 25, 0},
    {"all_schools",  "WAY OF THE FIST",   "Finish the story in all six schools.", 100, 6},
    {"vs_win",       "FIRST VICTORY",     "Win a Versus fight.", 5, 0},
    {"vs_eight",     "LAST ONE STANDING", "Win an eight-fighter Versus fight.", 25, 0},
    {"online",       "ONLINE FIGHTER",    "Finish an online fight.", 10, 0},
};

#endif
