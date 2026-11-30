/* Shaolin Recomp: high-resolution painted art (portraits, title and menu backdrops).
 * LGPL-2.1-or-later. Original author code.
 *
 * The runtime replaces texture uploads by hash from a DuckStation-format pack folder
 * (gpu_hd_textures.h). The pack is made on the player's own PC from their own disc
 * (tools/make_hd_art.py: extract the game's images, remove the PlayStation's dithering,
 * upscale 4x), so no game art ships with the port.
 *
 * SHAOLIN_HD_ART=<folder> (set by the launcher) loads it once, at the first guest VBlank.
 * SHAOLIN_HD_ART_DUMP=1 (development) also writes every image the game uploads to
 * <folder>/dumps, which is how the hashes were matched to the disc's images. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gpu_hd_textures.h"

void sh_hdart_vblank(void) {
    static int done;
    if (done) return;
    done = 1;
    const char *root = getenv("SHAOLIN_HD_ART");
    if (!root || !*root) return;
    const char *d = getenv("SHAOLIN_HD_ART_DUMP");
    const int dump = d && !strcmp(d, "1");
    char err[512] = "";
    if (gpu_hd_textures_configure(root, 1, dump, err, sizeof err))
        fprintf(stdout, "shaolin: HD art from %s%s\n", root, dump ? " (dumping uploads)" : "");
    else
        fprintf(stdout, "shaolin: HD art off (%s)\n", err);
    fflush(stdout);
}
