/* Shaolin Recomp: the online rooms screen's palette. LGPL-2.1-or-later. Original author code.
 *
 * The rooms screen is recomp-ui (pinned in recipe/online.json), which offers only its built-in
 * console themes. tools/install_game.py inserts this function into the build's copy of
 * recomp-ui/src/common/launcher_theme.h, just before launcher_theme_by_name(), and makes the
 * PlayStation theme name return it. So it is written against recomp-ui's LauncherTheme and the
 * helpers above that point in the header (launcher_theme_default, lng_rgba).
 *
 * The look follows the launcher (launcher.c): temple-red ground with a lifted centre, black
 * lacquer panels, gold rules and accents, ivory text, and the launcher's blue selection glow
 * for keyboard and controller focus. */
static inline LauncherTheme launcher_theme_shaolin(void) {
    LauncherTheme t = launcher_theme_default();   /* spacing, type sizes, good/warn */
    t.background      = lng_rgba(0.188f, 0.024f, 0.020f, 1.0f); /* #300605 deep temple red */
    t.background2     = lng_rgba(0.431f, 0.078f, 0.063f, 1.0f); /* #6E1410 lifted centre */
    t.panel           = lng_rgba(0.098f, 0.020f, 0.016f, 1.0f); /* #190504 black lacquer */
    t.panel_hovered   = lng_rgba(0.169f, 0.043f, 0.031f, 1.0f); /* #2B0B08 */
    t.control         = lng_rgba(0.247f, 0.063f, 0.047f, 1.0f); /* #3F100C red lacquer button */
    t.control_hovered = lng_rgba(0.341f, 0.094f, 0.063f, 1.0f); /* #571810 */
    t.border          = lng_rgba(0.565f, 0.420f, 0.184f, 1.0f); /* #906B2F bronze-gold rule */
    t.accent          = lng_rgba(0.871f, 0.698f, 0.329f, 1.0f); /* #DEB254 gold */
    t.accent_dim      = lng_rgba(0.659f, 0.494f, 0.196f, 1.0f); /* #A87E32 pressed gold */
    t.accent_text     = lng_rgba(0.165f, 0.024f, 0.020f, 1.0f); /* dark red ink on gold */
    t.accent2         = lng_rgba(0.910f, 0.769f, 0.431f, 1.0f); /* #E8C46E headings */
    t.text            = lng_rgba(0.957f, 0.886f, 0.706f, 1.0f); /* #F4E2B4 ivory */
    t.text_muted      = lng_rgba(0.722f, 0.604f, 0.416f, 1.0f); /* #B89A6A */
    t.focus_ring      = lng_rgba(0.549f, 0.745f, 1.000f, 1.0f); /* #8CBEFF the launcher's blue brackets */
    t.scanlines       = 0;                                       /* flat, like the launcher */
    return t;
}
