/* Shaolin Recomp: third-person camera for the story fields (SHAOLIN_CAMERA=third, launcher Options
 * and the PC menu). LGPL-2.1-or-later. Original author code.
 *
 * The adventure field (module ID 9 at 0x801A13D8) already runs a follow camera: each camera mode
 * calls the field's setter 0x801ABBD0(vp, vr) with a view point 2,400 units behind the player at
 * a fixed height (about 67 degrees down), the setter eases the stored camera (0x801BDAD0, x/y/z of
 * view point and reference point interleaved) toward it, and once a frame 0x801AC5C4 passes the
 * eased camera to the main executable's view builder 0x8001DADC(vpx, vpy, vpz, vrx, vry, vrz, rz).
 * Wrapping that builder keeps everything the game decides (direction behind the player, easing,
 * event cameras) and only changes the shape: the same direction, but low and close behind the
 * player, looking just over the player's head. Only steep cameras are changed (the follow camera);
 * event and close-up cameras the game sets lower are left as they are. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cpu_state.h"

extern uint8_t *g_psx_ram;

#define VIEW_FN       0x8001DADCu
#define MODULE_SLOT   0x001A13D8u
#define MODULE_FIELD  9u
#define TUNE          0x0000E100u   /* development: 'CAM3' then distance, eye, aim above the feet (free RAM) */
#define PLAYER        0x8016D138u   /* the player object (+2 character ID) */
#define CHAR_TABLE    0x8005D780u   /* 3 bytes per character: kind, body class, ... */

int g_sh_camera_third = 0;
int g_sh_player_slot;       /* sh_ghost.c: 0 when the follow camera is not shaped this frame */
double g_sh_player_scale = 1.0;
__attribute__((constructor)) static void sh_camera_default(void) {
    const char *e = getenv("SHAOLIN_CAMERA");
    g_sh_camera_third = e && !strcmp(e, "third");
}
int sh_camera_third_on(void) { return g_sh_camera_third; }
void sh_set_camera_third(int on) {
    g_sh_camera_third = on ? 1 : 0;
    fprintf(stdout, "shaolin: field camera %s (PC menu)\n", on ? "third person" : "original"); fflush(stdout);
}

/* Guest words in main RAM or the scratchpad (the field runs with its stack in the scratchpad). */
uint8_t *memory_get_scratchpad_ptr(void);
static uint8_t *guest(uint32_t a) {
    const uint32_t phys = a & 0x1FFFFFFCu;
    if (phys >= 0x1F800000u && phys < 0x1F800400u) return memory_get_scratchpad_ptr() + (phys - 0x1F800000u);
    return g_psx_ram + (phys & 0x1FFFFCu);
}
static int32_t rd32(uint32_t a) { int32_t v; memcpy(&v, guest(a), 4); return v; }
static void wr32(uint32_t a, int32_t v) { memcpy(guest(a), &v, 4); }
static int16_t rd16(uint32_t a) { int16_t v; memcpy(&v, g_psx_ram + (a & 0x1FFFFEu), 2); return v; }

void __real_func_8001DADC(CPUState *cpu);
void __wrap_func_8001DADC(CPUState *cpu) {
    if ((cpu->pc == 0u || cpu->pc == VIEW_FN) && g_sh_camera_third && g_psx_ram &&
        (uint32_t)rd32(MODULE_SLOT) == MODULE_FIELD) {
        const uint32_t sp = cpu->gpr[29];
        const int32_t vpx = (int32_t)cpu->gpr[4], vpy = (int32_t)cpu->gpr[5], vpz = (int32_t)cpu->gpr[6];
        const int32_t vrx = (int32_t)cpu->gpr[7], vry = rd32(sp + 16u), vrz = rd32(sp + 20u);
        const double dx = vpx - vrx, dz = vpz - vrz, dy = vpy - vry, h = sqrt(dx * dx + dz * dz);
        if (h > 1.0 && dy > 1.5 * h) {                 /* the follow camera: steeper than ~56 degrees */
            /* The game aims at the player's feet + 480. Framing is set for the child and scaled by
             * the player's body class (character table 0x8005D780, byte 1 of the player's entry:
             * 0 child ... 3 adult, 4 large), so the view grows with the hero. */
            const uint32_t id = (uint16_t)rd16(PLAYER + 2u);
            const int cls = id < 128u ? g_psx_ram[(CHAR_TABLE & 0x1FFFFFu) + id * 3u + 1u] : 0;
            static const double grow[5] = {1.0, 1.2, 1.4, 1.6, 1.75};
            const double k = grow[cls < 5 ? cls : 4];
            double dist = 2800.0 * (0.75 + 0.25 * k), eye = 775.0 * k, aim = 180.0 * k;   /* above the feet */
            if ((uint32_t)rd32(TUNE) == 0x334D4143u) { dist = rd32(TUNE + 4u); eye = rd32(TUNE + 8u); aim = rd32(TUNE + 12u); }
            const int32_t feet = vry - 480;
            const double ry = feet + aim;
            /* The overview (L2): the game eases its camera up to about 26,000 above the player,
             * nearly straight down, to show the whole town. Above the follow camera's own height
             * (about 5,700) the third-person view hands over to the game's camera, fully by
             * 13,000, so L2 still rises smoothly from behind the hero to the overview and back. */
            double t = (dy - 7000.0) / 6000.0;
            t = t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t;
            const double s = t * t * (3.0 - 2.0 * t);
            const double tx = vrx + dx / h * dist, ty = feet + eye, tz = vrz + dz / h * dist;
            cpu->gpr[4] = (uint32_t)(int32_t)lrint(tx + (vpx - tx) * s);
            cpu->gpr[5] = (uint32_t)(int32_t)lrint(ty + (vpy - ty) * s);
            cpu->gpr[6] = (uint32_t)(int32_t)lrint(tz + (vpz - tz) * s);
            wr32(sp + 16u, (int32_t)lrint(ry + (vry - ry) * s));
            /* For sh_ghost.c: the player's ordering-table slot from the near end (the field's
             * depth is about half the distance in GTE units and a slot is 16 of those) and size.
             * No see-through walls once the view leaves third person. */
            g_sh_player_slot = s > 0.0 ? 0 : (int)(sqrt(dist * dist + (eye - aim) * (eye - aim)) / 32.0);
            g_sh_player_scale = k * 2860.0 / sqrt(dist * dist + (eye - aim) * (eye - aim));
            __real_func_8001DADC(cpu); return;
        }
    }
    if (cpu->pc == 0u || cpu->pc == VIEW_FN) g_sh_player_slot = 0;   /* not the follow camera */
    __real_func_8001DADC(cpu);
}
