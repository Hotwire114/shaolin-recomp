/* Shaolin Recomp: live window mode for the PC menu (Window / Borderless / Fullscreen).
 * LGPL-2.1-or-later. Original author code. Uses the runtime's own switch
 * (window_fullscreen.h, the one Alt+Enter and start-up use), with this file's own record of
 * the windowed geometry to come back to. */
#include "window_fullscreen.h"
#include "psx_keybinds.h"
#include <windows.h>
#include <cstdio>

static PsxWindowFullscreen s_state;
static bool s_ready;

static SDL_Window *game_window() {
    int n = 0; SDL_Window **list = SDL_GetWindows(&n);
    SDL_Window *w = (list && n > 0) ? list[0] : nullptr;
    SDL_free(list);
    return w;
}

/* The mode the game started in (the launcher's choice, applied by the runtime at start-up). */
static void ready(SDL_Window *w) {
    if (s_ready) return;
    s_ready = true;
    char exe[MAX_PATH], ini[MAX_PATH]; GetModuleFileNameA(nullptr, exe, MAX_PATH);
    char *s = strrchr(exe, '\\'); if (s) *s = 0; s = strrchr(exe, '\\'); if (s) *s = 0;
    std::snprintf(ini, sizeof ini, "%s\\launcher.ini", exe);
    s_state.mode = (int)GetPrivateProfileIntA("options", "window", 0, ini) % 3;
    if (s_state.mode) {   /* where a window goes when the player leaves fullscreen */
        SDL_Rect desk{}; SDL_GetDisplayBounds(SDL_GetDisplayForWindow(w), &desk);
        s_state.width = 1280; s_state.height = 960;
        s_state.x = desk.x + (desk.w - s_state.width) / 2; s_state.y = desk.y + (desk.h - s_state.height) / 2;
        s_state.bordered = s_state.resizable = true; s_state.maximized = false; s_state.cursor_visible = true;
    }
}

extern "C" int sh_window_set_mode(int mode) {
    SDL_Window *w = game_window(); if (!w) return 0;
    ready(w);
    const int ok = psx_window_fullscreen_set(w, &s_state, mode) == 0;
    std::fprintf(stdout, "shaolin: display %s%s\n", mode == 0 ? "window" : mode == 1 ? "borderless" : "fullscreen", ok ? "" : " (failed)");
    std::fflush(stdout);
    return ok;
}
extern "C" int sh_window_mode(void) { SDL_Window *w = game_window(); if (w) ready(w); return s_state.mode; }
/* ---- Mouse for the menus (pc_menu.c) ----------------------------------------------------
 * An SDL event watch (runs where SDL pumps events) gathers the pointer, clicks and wheel; the
 * pad hook reads them once a frame. The pointer is shown when the mouse moves and hidden again
 * on a key or controller press, so it never sits over the game while playing with a pad. */
#include <atomic>
static std::atomic<int> m_x{-1}, m_y{-1}, m_moved{0}, m_left{0}, m_right{0}, m_wheel{0}, m_watch{0};
static bool mouse_watch(void *, SDL_Event *e) {
    switch (e->type) {
    case SDL_EVENT_MOUSE_MOTION:
        m_x = (int)e->motion.x; m_y = (int)e->motion.y; m_moved = 1;
        if (!SDL_CursorVisible()) SDL_ShowCursor();
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        m_x = (int)e->button.x; m_y = (int)e->button.y;
        if (e->button.button == SDL_BUTTON_LEFT) m_left++;
        else if (e->button.button == SDL_BUTTON_RIGHT) m_right++;
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        m_wheel += e->wheel.y > 0 ? 1 : e->wheel.y < 0 ? -1 : 0;
        break;
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (s_state.mode && SDL_CursorVisible()) SDL_HideCursor();   /* fullscreen: out of the way */
        break;
    default: break;
    }
    return true;
}
/* Pointer in the window's 4:3 picture as 0..1 fractions (menus are drawn 4:3, centred), the
 * clicks and wheel steps since the last call. Returns 0 when the pointer is outside it. */
extern "C" int sh_mouse_poll(double *fx, double *fy, int *moved, int *left, int *right, int *wheel) {
    if (!m_watch.exchange(1)) SDL_AddEventWatch(mouse_watch, nullptr);
    *moved = m_moved.exchange(0); *left = m_left.exchange(0); *right = m_right.exchange(0); *wheel = m_wheel.exchange(0);
    SDL_Window *w = game_window(); int ww = 0, wh = 0;
    if (!w || m_x < 0) return 0;
    SDL_GetWindowSize(w, &ww, &wh);
    if (ww <= 0 || wh <= 0) return 0;
    const double pw = ww * 3 > wh * 4 ? wh * 4.0 / 3.0 : ww, ph = ww * 3 > wh * 4 ? wh : ww * 3.0 / 4.0;
    *fx = (m_x - (ww - pw) / 2) / pw; *fy = (m_y - (wh - ph) / 2) / ph;
    return *fx >= 0 && *fx < 1 && *fy >= 0 && *fy < 1;
}

/* The keyboard as player 1's pad (keybinds.ini [player1]), active-low, while the game window
 * has focus. pc_menu.c folds it into port 1 so keyboard and controller work together. */
extern "C" uint16_t sh_keyboard_word(void) {
    SDL_Window *w = game_window();
    if (!w || !(SDL_GetWindowFlags(w) & SDL_WINDOW_INPUT_FOCUS)) return 0xFFFFu;
    return psx_keybinds_pad_word(SDL_GetKeyboardState(nullptr), 1);
}

/* Widescreen reshapes the window only while it is a window. */
extern "C" void sh_window_fit_aspect(int n, int d) {
    SDL_Window *w = game_window(); if (!w) return;
    ready(w);
    if (s_state.mode == 0) SDL_SetWindowSize(w, 1280, n * 3 == d * 4 ? 960 : 1280 * d / n);
    else { s_state.width = 1280; s_state.height = n * 3 == d * 4 ? 960 : 1280 * d / n; }
}

/* The main menu's QUIT row (sh_mainmenu.c): the same way out as the window's close button. */
extern "C" void sh_window_quit(void) {
    SDL_Event e{}; e.type = SDL_QUIT;
    SDL_PushEvent(&e);
}
