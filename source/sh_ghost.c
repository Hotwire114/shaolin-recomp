/* Shaolin Recomp: see-through walls for the third-person field camera. LGPL-2.1-or-later.
 * Original author code.
 *
 * The PlayStation draws a frame by walking the ordering table (OT) from far to near; each empty
 * node is a depth slot and the polygons linked after it are drawn at that depth. The walk calls
 * gpu_set_gp0_linked_list_node for every node, so the plugin knows the depth rank of each packet
 * as the GPU receives it. A 3D polygon that is nearer the camera than the player and covers the
 * player on screen is in the way: g_sh_ghost_now marks it, the renderer carries the mark with the
 * primitive (render-thread flag bit 0x8000) and draws it with a fine checker cut-out, so the
 * player shows through it. Only while the third-person camera is on in a story field. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint8_t *g_psx_ram;
extern int g_sh_camera_third;          /* sh_camera.c */
extern int g_sh_player_slot;
extern double g_sh_player_scale;

int g_sh_ghost_now;                    /* read by the renderer for the primitive being drawn */
static uint32_t rank;                  /* empty nodes passed in this walk (far to near) */
static uint32_t total = 1099;          /* empty nodes in the last whole walk (the OT length) */
static uint32_t last_hdr;   /* the current depth slot's node (for the dump) */
static int dumping;

#define DUMP_FLAG 0x0000E120u          /* development: write 'DUMP' here to log one walk */

static uint32_t word(uint32_t a) { uint32_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFCu), 4); return v; }

/* Screen bounding box of the polygons in a node's packet; 0 when the node holds none. */
static int node_box(uint32_t addr, uint32_t wc, int *x0, int *y0, int *x1, int *y1, uint32_t *first_cmd) {
    uint32_t i = 0; int any = 0;
    *x0 = *y0 = 32767; *x1 = *y1 = -32768; *first_cmd = 0;
    while (i < wc) {
        const uint32_t w0 = word(addr + 4u + i * 4u), cmd = w0 >> 24;
        if (cmd < 0x20u || cmd > 0x3Fu) { i++; continue; }    /* tpage, rects, ... */
        const int quad = (cmd & 0x08u) != 0, tex = (cmd & 0x04u) != 0, gour = (cmd & 0x10u) != 0;
        const int nv = quad ? 4 : 3;
        uint32_t j = i + 1;
        if (!any) *first_cmd = cmd;
        for (int v = 0; v < nv && j < wc; v++) {
            if (v > 0 && gour) j++;
            const uint32_t xy = word(addr + 4u + j * 4u); j++;
            const int x = (int16_t)(xy & 0xFFFFu), y = (int16_t)(xy >> 16);
            if (x < *x0) *x0 = x; if (x > *x1) *x1 = x; if (y < *y0) *y0 = y; if (y > *y1) *y1 = y;
            if (tex) j++;
        }
        any = 1; i = j;
    }
    return any;
}

/* Motion-blur layer over the fights' win pose (and the Continue box after it). Each frame the
 * game draws the previous frame back over the new one, two 256x256 semi-transparent sprites
 * (GP0 0x66) textured 15-bit direct from the display buffer (texture page x 0/256, y 0/256;
 * every VRAM column below 512 is display buffer in this game). At the PlayStation's own
 * resolution that is a soft trail; at a raised render resolution the runtime samples that layer
 * from the 1x VRAM, so a blocky, offset copy of the scene sat over the sharp picture. Such
 * sprites are turned into GP0 NOPs while the GPU reads them and put back when the walk ends, so
 * the game's memory is unchanged. */
static uint32_t s_tpage;               /* texture page last set (E1 or a textured polygon) */
#define FB_SAVE_MAX 32
static struct { uint32_t a, v; } s_fb_saved[FB_SAVE_MAX];
static int s_fb_nsaved;
static void put_word(uint32_t a, uint32_t v) { memcpy(g_psx_ram + (a & 0x1FFFFCu), &v, 4); }
static int fb_texture(uint32_t tp) { return ((tp >> 7) & 3u) == 2u && (tp & 0xFu) * 64u < 512u; }
/* 2D screens in gameplay modules (runtime-CMakeLists.txt, ws_game_mode patch). The field's save
 * screen keeps the game's 3D code running behind it (the GTE is busy) but draws no world: a
 * walk of the big ordering table with no polygons below its last few depth slots is a flat 2D
 * screen. sh_ws_no_world() is true once that has held for more than 6 VBlanks. */
#define POLY_RANKS 4096u
static uint16_t s_polys[POLY_RANKS];
static uint32_t s_world_vbl;
static uint32_t vblanks(void) { return word(0x8006197Cu); }
int sh_ws_no_world(void) { return g_psx_ram && vblanks() - s_world_vbl > 6u; }

static uint32_t drop_feedback(uint32_t addr, uint32_t wc) {
    uint32_t i = 0, polys = 0;
    while (i < wc) {
        const uint32_t w0 = word(addr + 4u + i * 4u), cmd = w0 >> 24;
        uint32_t len = 1;
        if (cmd == 0xE1u) s_tpage = w0 & 0x1FFu;
        else if (cmd >= 0x20u && cmd <= 0x3Fu) {
            const uint32_t nv = (cmd & 0x08u) ? 4u : 3u, tex = (cmd & 0x04u) != 0, gour = (cmd & 0x10u) != 0;
            len = 1u + nv + (gour ? nv - 1u : 0u) + (tex ? nv : 0u);
            polys++;
            if (tex && i + (gour ? 5u : 4u) < wc) s_tpage = (word(addr + 4u + (i + (gour ? 5u : 4u)) * 4u) >> 16) & 0x1FFu;
        } else if (cmd >= 0x40u && cmd <= 0x5Fu) {
            if (cmd & 0x08u) {                                   /* polyline: up to the terminator */
                len = 1u; while (i + len < wc && (word(addr + 4u + (i + len) * 4u) & 0xF000F000u) != 0x50005000u) len++;
                len++;
            } else len = (cmd & 0x10u) ? 4u : 3u;
        } else if (cmd >= 0x60u && cmd <= 0x7Fu) {
            const uint32_t tex = (cmd & 0x04u) != 0, var = (cmd & 0x18u) == 0;
            len = 2u + (tex ? 1u : 0u) + (var ? 1u : 0u);
            if (tex && (cmd & 0x02u) && fb_texture(s_tpage) && i + len <= wc && s_fb_nsaved + (int)len <= FB_SAVE_MAX)
                for (uint32_t k = 0; k < len; k++) {
                    const uint32_t a = addr + 4u + (i + k) * 4u;
                    s_fb_saved[s_fb_nsaved].a = a; s_fb_saved[s_fb_nsaved].v = word(a); s_fb_nsaved++;
                    put_word(a, 0u);
                }
        } else if (cmd == 0x02u) len = 3u;
        else if (cmd >= 0x80u && cmd <= 0x9Fu) len = 4u;
        else if (cmd >= 0xA0u && cmd <= 0xDFu) break;           /* uploads carry raw data */
        i += len;
    }
    return polys;
}

void sh_mm_node(uint32_t addr, uint32_t wc);   /* sh_mainmenu.c: QUIT row, camera question */
void sh_mm_draw(void);
void sh_mm_restore(void);
void sh_boss_node(uint32_t addr, uint32_t wc);   /* sh_bossstyle.c: the seventh style icon */
void sh_boss_restore(void);
void sh_boss_end(void);
void sh_lifebar_node(uint32_t addr, uint32_t wc);   /* sh_lifebar.c: the lifebar colour */
void sh_lifebar_restore(void);

void __real_gpu_ws_end_linked_list(void);
void __wrap_gpu_ws_end_linked_list(void) {
    sh_mm_draw();
    sh_boss_end();
    __real_gpu_ws_end_linked_list();
    sh_mm_restore();
    sh_boss_restore();
    sh_lifebar_restore();
    if (g_psx_ram && rank > 64u) {                               /* the big ordering table */
        const uint32_t end = rank < POLY_RANKS ? rank : POLY_RANKS;
        uint32_t world = 0;
        for (uint32_t r = 0; r + 8u <= end; r++) world += s_polys[r];
        if (world >= 8u) s_world_vbl = vblanks();
    }
    memset(s_polys, 0, sizeof s_polys);
    while (s_fb_nsaved > 0) { s_fb_nsaved--; put_word(s_fb_saved[s_fb_nsaved].a, s_fb_saved[s_fb_nsaved].v); }
    if (rank > 64u) total = rank;
    rank = 0; last_hdr = 0; g_sh_ghost_now = 0;
    if (dumping) { dumping = 0; fflush(stdout); }
}

void __real_gpu_set_gp0_linked_list_node(uint32_t addr, uint32_t word_count);
void __wrap_gpu_set_gp0_linked_list_node(uint32_t addr, uint32_t word_count) {
    __real_gpu_set_gp0_linked_list_node(addr, word_count);
    g_sh_ghost_now = 0;
    if (!g_psx_ram) return;
    if (word_count == 0) {
        if (rank == 0 && word(DUMP_FLAG) == 0x504D5544u) { memset(g_psx_ram + DUMP_FLAG, 0, 4); dumping = 1; }
        rank++; last_hdr = addr;
        return;
    }
    sh_mm_node(addr, word_count);
    sh_boss_node(addr, word_count);
    sh_lifebar_node(addr, word_count);
    { const uint32_t p = drop_feedback(addr, word_count);
      if (rank < POLY_RANKS) s_polys[rank] = (uint16_t)(s_polys[rank] + p > 0xFFFFu ? 0xFFFFu : s_polys[rank] + p); }
    const int player = g_sh_camera_third ? g_sh_player_slot : 0;   /* always with the third-person camera */
    if (!player && !dumping) return;
    int x0, y0, x1, y1; uint32_t cmd;
    if (!node_box(addr, word_count, &x0, &y0, &x1, &y1, &cmd)) return;
    if (dumping) fprintf(stdout, "ot rank=%u hdr=%08X node=%08X wc=%u cmd=%02X box=%d,%d..%d,%d\n",
                         rank, last_hdr, addr, word_count, cmd, x0, y0, x1, y1);
    if (!player) return;
    /* Slot from the near end: 0 is the HUD. In the way: world geometry (the field draws walls,
     * roofs and ground as flat-shaded textured polygons; people are smooth-shaded, so the player
     * and passers-by are never thinned), nearer than the player and covering the player's body on
     * screen (the follow camera aims at the player, so the body sits around the centre, 256,128). */
    const int slot = (int)total - (int)rank;
    const double s = g_sh_player_scale;
    if (slot < 1 || slot >= player - (int)(8.0 * s) || (cmd & 0x14u) != 0x04u) return;   /* flat textured: walls, roofs */
    const int bx0 = 256 - (int)(60.0 * s), bx1 = 256 + (int)(60.0 * s);
    const int by0 = 128 - (int)(60.0 * s), by1 = 128 + (int)(80.0 * s);
    g_sh_ghost_now = x1 >= bx0 && x0 <= bx1 && y1 >= by0 && y0 <= by1;
    if (dumping && g_sh_ghost_now) fprintf(stdout, "ghost slot=%d player=%d total=%u box=%d,%d..%d,%d\n", slot, player, total, x0, y0, x1, y1);
}
