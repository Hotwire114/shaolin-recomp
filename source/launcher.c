/* Shaolin Recomp launcher. LGPL-2.1-or-later. Original author code.
 * No original or translated game code is linked into this binary. The look (temple red, gold
 * fret bands, stone plaque) is drawn by code below; the project logo (logo.png, resource 2) is
 * the only picture. The native game is a private build made on the player's PC from their disc.
 *
 * Pages: Find your game / Install folder (until a disc validates) -> setup progress -> Main (Play,
 * Online, Options, Controls, Cheats, Achievements, Game installation, Quit). Keyboard, mouse and XInput controllers all drive it.
 *
 * Switches: --render-preview <page> <out.bmp>  draws one page to a file and exits (tests);
 *           --data-root <dir>                    another game folder (for this run; Install folder keeps one);
 *           --test-move <from> <to> [copy]       the Game folder move without a window (tests);
 *           SH_TEST_PICK=<dir> (environment)     the folder the folder picker would return (tests);
 *           --play                               start the game at once;
 *           --setup                              first-time setup for a folder holding the disc (tests). */
#define COBJMACROS
#define _WIN32_WINNT 0x0A00
#define WINVER 0x0A00
#include "disc_reader.h"
#include <time.h>
#include <wctype.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <process.h>
#include <math.h>
#include <dwmapi.h>
#include <winhttp.h>
#include "zip_extract.h"
#include "report_zip.h"
#include <wincodec.h>

#define SH_VERSION "1.1.1"
#define APP_TITLE L"Way of the Fist — Shaolin native recomp"
#define EXE_HASH "00f84ef128796f4e6d518112ebb43ab60fefdeaadccf6dfc8d1167c4d77f249b"

/* ---- State --------------------------------------------------------------- */
static wchar_t appdir[32768], store[32768], ini[32768];
static HWND mainwindow;
enum { P_IMPORT, P_SETUP, P_MAIN, P_OPTIONS, P_INSTALL, P_CHEATS, P_CONTROLS, P_ACH, P_COUNT };
static int page, sel, installed, disc_present;
static volatile LONG busy;          /* 1 copying the disc, 2 setup/build running */
static HANDLE worker, game_process;
static int build_percent = -1;
static wchar_t status_text[512] = L"";
static DWORD status_tick;
static unsigned notice_serial;   /* key/click clear the message line only when their action showed none */

/* Options (launcher.ini [options]) */
static int opt_fps = 0;          /* 0: 60 Hz, 1: original (PAL 50 Hz) */
static int opt_res = 2;          /* native, 720p, 1080p, 1440p, 4K */
static int opt_window = 0;       /* windowed, borderless fullscreen, exclusive fullscreen */
static int opt_filter = 0;       /* sharp, smooth, xBR */
static int opt_aa = 1;           /* off, FXAA, FXAA HQ */
static int opt_vsync = 1;
static int opt_aspect = 0;       /* 4:3, 16:9, 21:9 */
static int opt_fast_loading = 1;
static int opt_hud = 1;         /* HD HUD and text */
static int opt_camera = 0;      /* story fields: 0 top-down, 1 third person; the game asks on NEW GAME / CONTINUE and saves it here */
static int opt_shadow = 1;      /* smooth shadow edges (story and fights) */
static int opt_lifebar = 0;     /* lifebar colour (SHAOLIN_LIFEBAR, sh_lifebar.c); 0 = the game's green */
static int opt_mouse = 1;       /* mouse in the game's menus */
static int opt_ach_popups = 1;  /* the game's achievement card (SHAOLIN_ACH_POPUPS) */
static int opt_keys = 0;        /* keyboard: 0 PC layout, 1 classic (runtime default), 2 custom (keybinds.ini left alone) */
static const wchar_t *keys_names[] = {L"PC (WASD)", L"Classic (arrows)", L"Custom"};
/* Cheats (launcher.ini [cheats]); the game reads SHAOLIN_CHEATS (shaolin_pc.c). */
enum { CH_VITALITY, CH_ENDURANCE, CH_MONEY, CH_STATS, CH_ROSTER, CH_COUNT };
static int cheat[CH_COUNT];
static int play_online;   /* write_game_config: online play has one timing for everybody */
static const wchar_t *cheat_keys[CH_COUNT] = {L"unlimited_vitality", L"unlimited_endurance", L"max_money", L"max_stats", L"all_characters"};
static const wchar_t *cheat_names[CH_COUNT] = {L"Unlimited vitality", L"Unlimited endurance", L"Max money", L"Max level and stats", L"All characters in Versus"};
static const char *cheat_tokens[CH_COUNT] = {"vitality", "endurance", "money", "stats", "roster"};
static int game_crashed;
static const wchar_t *fps_names[] = {L"60 Hz", L"Original (50 Hz)"};
static const wchar_t *res_names[] = {L"Native", L"720p", L"1080p", L"1440p", L"4K"};
static const char *res_values[] = {"native", "720p", "1080p", "1440p", "4k"};
static const wchar_t *window_names[] = {L"Window", L"Borderless", L"Fullscreen"};
static const wchar_t *filter_names[] = {L"Sharp", L"Smooth", L"xBR"};
static const char *filter_values[] = {"nearest", "bilinear", "xbr"};
static const wchar_t *aspect_names[] = {L"4:3", L"16:9 widescreen", L"21:9 ultrawide"};
static const char *aspect_values[] = {"4:3", "16:9", "21:9"};
static const wchar_t *aa_names[] = {L"Off", L"FXAA", L"FXAA HQ"};
static const char *aa_values[] = {"off", "fxaa", "fxaa_hq"};
#define LIFEBAR_N 9
static const wchar_t *lifebar_names[LIFEBAR_N] = {L"Green", L"Red", L"Blue", L"Pink", L"Yellow", L"Orange", L"Purple", L"Cyan", L"White"};
static const wchar_t *lifebar_values[LIFEBAR_N] = {L"green", L"red", L"blue", L"pink", L"yellow", L"orange", L"purple", L"cyan", L"white"};

static void join(wchar_t *d, const wchar_t *a, const wchar_t *b) { swprintf(d, 32768, L"%ls\\%ls", a, b); }
static int exists(const wchar_t *p) { DWORD a = GetFileAttributesW(p); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static void ensure(const wchar_t *p) { SHCreateDirectoryExW(NULL, p, NULL); }
static void notice(const wchar_t *t) { wcsncpy(status_text, t, 511); status_text[511] = 0; status_tick = GetTickCount() | 1; notice_serial++; if (mainwindow) InvalidateRect(mainwindow, NULL, FALSE); }

static void load_settings(void) {
    opt_fps = GetPrivateProfileIntW(L"options", L"frame_rate", 0, ini) == 1; /* an old 2 ("60 Hz") is now 0 */
    opt_res = GetPrivateProfileIntW(L"options", L"resolution", 2, ini) % 5;
    opt_window = GetPrivateProfileIntW(L"options", L"window", 0, ini) % 3;
    opt_filter = GetPrivateProfileIntW(L"options", L"filter", 0, ini) % 3;
    opt_aa = GetPrivateProfileIntW(L"options", L"antialiasing", 1, ini) % 3;
    opt_vsync = GetPrivateProfileIntW(L"options", L"vsync", 1, ini) ? 1 : 0;
    opt_aspect = GetPrivateProfileIntW(L"options", L"aspect", 0, ini) % 3;
    opt_fast_loading = GetPrivateProfileIntW(L"options", L"fast_loading", 1, ini) ? 1 : 0;
    opt_hud = GetPrivateProfileIntW(L"options", L"hud_upscale", 1, ini) ? 1 : 0;
    opt_camera = GetPrivateProfileIntW(L"options", L"camera", 0, ini) ? 1 : 0;
    opt_shadow = GetPrivateProfileIntW(L"options", L"smooth_shadows", 1, ini) ? 1 : 0;
    opt_lifebar = (int)(GetPrivateProfileIntW(L"options", L"lifebar_colour", 0, ini) % LIFEBAR_N);
    opt_mouse = GetPrivateProfileIntW(L"options", L"mouse", 1, ini) ? 1 : 0;
    opt_ach_popups = GetPrivateProfileIntW(L"options", L"achievement_popups", 1, ini) ? 1 : 0;
    opt_keys = GetPrivateProfileIntW(L"options", L"keyboard", 0, ini) % 3;
    for (int i = 0; i < CH_COUNT; i++) cheat[i] = GetPrivateProfileIntW(L"cheats", cheat_keys[i], 0, ini) ? 1 : 0;
}
static void save_settings(void) {
    wchar_t v[16];
#define W_(k, x) swprintf(v, 16, L"%d", x); WritePrivateProfileStringW(L"options", k, v, ini);
    W_(L"frame_rate", opt_fps) W_(L"resolution", opt_res) W_(L"window", opt_window)
    W_(L"filter", opt_filter) W_(L"antialiasing", opt_aa) W_(L"vsync", opt_vsync) W_(L"aspect", opt_aspect) W_(L"fast_loading", opt_fast_loading)
    W_(L"hud_upscale", opt_hud) W_(L"smooth_shadows", opt_shadow) W_(L"lifebar_colour", opt_lifebar)
    W_(L"mouse", opt_mouse) W_(L"keyboard", opt_keys) W_(L"achievement_popups", opt_ach_popups)
#undef W_
    for (int i = 0; i < CH_COUNT; i++) WritePrivateProfileStringW(L"cheats", cheat_keys[i], cheat[i] ? L"1" : L"0", ini);
}
static void refresh_install_state(void) {
    wchar_t p[32768], q[32768];
    join(p, store, L"game-disc.bin"); disc_present = exists(p);
    join(p, store, L"local-build.json"); join(q, store, L"runtime\\ShaolinNative.exe");
    installed = disc_present && exists(p) && exists(q);
}

/* ---- Disc check (before any game file is used) ---------------------------- */
static void describe_not_a_disc(const wchar_t *path) {
    FILE *f = _wfopen(path, L"rb"); unsigned char m[8] = {0}; size_t n = 0;
    if (!f) { fail("The file could not be opened. If you picked a .cue, keep its .bin in the same folder."); return; }
    n = fread(m, 1, 8, f); fclose(f);
    if (n >= 4 && !memcmp(m, "PK\3\4", 4)) fail("This is a zip file. Extract it first, then pick the .bin or .cue inside.");
    else if (n >= 6 && !memcmp(m, "7z\xBC\xAF\x27\x1C", 6)) fail("This is a 7z archive. Extract it first, then pick the .bin or .cue inside.");
    else if (n >= 4 && !memcmp(m, "Rar!", 4)) fail("This is a RAR archive. Extract it first, then pick the .bin or .cue inside.");
    else if (n >= 8 && !memcmp(m, "MComprHD", 8)) fail("CHD images aren't supported. Pick a .bin/.cue rip of your disc instead.");
    else fail("This file isn't a PlayStation disc image. Pick the .bin (or .cue) of your Shaolin disc.");
}
/* A .cue names its .bin; only the single data track layout of this game is accepted. */
static int resolve_cue(const wchar_t *path, wchar_t *bin) {
    wcscpy(bin, path);
    if (_wcsicmp(PathFindExtensionW(path), L".cue")) return 1;
    FILE *f = _wfopen(path, L"rb"); if (!f) return fail("The .cue file could not be opened.");
    char text[8192] = {0}; size_t n = fread(text, 1, sizeof text - 1, f); fclose(f);
    if (n == sizeof text - 1 || strstr(text, "TRACK 02")) return fail("This .cue describes more than one track. Pick the game's .bin file directly.");
    char *q = strstr(text, "FILE \""); if (!q) return fail("This .cue names no .bin file.");
    q += 6; char *e = strchr(q, '"'); if (!e || e - q > 255) return fail("This .cue names no .bin file.");
    *e = 0; if (strstr(q, "..") || strchr(q, ':')) return fail("The .cue points outside its own folder.");
    wchar_t name[260]; MultiByteToWideChar(CP_UTF8, 0, q, -1, name, 260);
    wcscpy(bin, path); PathRemoveFileSpecW(bin); PathAppendW(bin, name);
    return exists(bin) ? 1 : fail("The .bin named by the .cue isn't next to it.");
}
static int validate_disc(const wchar_t *path) {
    Disc d = {0}; Entry root, entry; unsigned char *bytes = NULL; char hash[65]; int ok = 0;
    if (!open_disc(path, &d, &root)) describe_not_a_disc(path);
    else if (!find_file(&d, root, "/SLES_016.58", &entry)) {
        Entry cnf; char id[16] = {0}, msg[220]; unsigned char *t = NULL;
        if (find_file(&d, root, "/SYSTEM.CNF", &cnf) && cnf.size < 4096 && (t = read_entry(&d, cnf))) {
            char text[4097]; memcpy(text, t, cnf.size); text[cnf.size] = 0; char *b = strstr(text, "cdrom:");
            if (b) { b += 6; while (*b == '\\' || *b == '/') b++; for (int i = 0; i < 15 && b[i] && b[i] != ';' && b[i] > ' '; i++) id[i] = b[i]; }
        }
        free(t);
        if (id[0]) snprintf(msg, sizeof msg, "This is a different game or region (%s). Only the European Shaolin disc, SLES-01658, is supported.", id);
        else snprintf(msg, sizeof msg, "This disc image has no PlayStation game on it. Pick the .bin of your Shaolin disc.");
        fail(msg);
    } else {
        bytes = read_entry(&d, entry);
        if (bytes && entry.size >= 2048 && !memcmp(bytes, "PS-X EXE", 8) && sha256(bytes, entry.size, hash) && !strcmp(hash, EXE_HASH)) ok = 1;
        else fail("This is Shaolin, but its game file doesn't match the original disc: the copy is modified or damaged. Rip it again from your disc.");
    }
    free(bytes); if (d.fp) fclose(d.fp); return ok;
}

/* ---- Setup: toolkit download (WinHTTP, BCrypt, zip_extract.h), then setup_game.py ---- */
static void toolkit_dir(wchar_t *out) {
    char id[64] = "sh-toolkit-1"; wchar_t path[32768]; join(path, appdir, L"recipe\\toolkit.json");
    FILE *f = _wfopen(path, L"rb");
    if (f) { char text[8192] = {0}; fread(text, 1, sizeof text - 1, f); fclose(f); char *p = strstr(text, "\"id\"");
        if (p && (p = strchr(p + 4, '"'))) { char *e = strchr(p + 1, '"'); if (e && e - p - 1 < 63) { memcpy(id, p + 1, (size_t)(e - p - 1)); id[e - p - 1] = 0; } } }
    wchar_t wid[64]; MultiByteToWideChar(CP_UTF8, 0, id, -1, wid, 64); swprintf(out, 32768, L"%ls\\toolkits\\%ls", store, wid);
}
static void toolkit_python(wchar_t *out) { wchar_t ws[32768]; toolkit_dir(ws); swprintf(out, 32768, L"%ls\\work\\tooling\\toolchain\\python\\python.exe", ws); }
static int run_hidden(wchar_t *cmd, HANDLE *process) {
    STARTUPINFOW si = {0}; PROCESS_INFORMATION pi = {0}; si.cb = sizeof si;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, appdir, &si, &pi)) return 0;
    CloseHandle(pi.hThread); *process = pi.hProcess; return 1;
}
static int pin_field(const char *json, const char *pin, const char *key, char *out, size_t cap) {
    char want[64]; snprintf(want, sizeof want, "\"%s\"", pin); const char *p = strstr(json, want); if (!p || !(p = strchr(p, '{'))) return 0;
    const char *end = strchr(p, '}'); if (!end) return 0;
    snprintf(want, sizeof want, "\"%s\"", key); const char *k = strstr(p, want); if (!k || k > end || !(k = strchr(k + strlen(want), ':'))) return 0; k++;
    while (*k == ' ') k++;
    size_t n = 0; if (*k == '"') { k++; while (k[n] && k[n] != '"') n++; } else while (k[n] >= '0' && k[n] <= '9') n++;
    if (!n || n >= cap) return 0; memcpy(out, k, n); out[n] = 0; return 1;
}
static void setup_status(const char *m) {
    wchar_t p[32768]; join(p, store, L"build-status.txt"); FILE *f = _wfopen(p, L"wb"); if (f) { fputs(m, f); fclose(f); }
    join(p, store, L"setup.log"); f = _wfopen(p, L"ab"); if (f) { fprintf(f, "%s\n", m); fclose(f); }
}
static void unpack_progress(unsigned done, unsigned total) {
    char t[128]; snprintf(t, sizeof t, "Installing the verified compiler and Python (%u%%)\nprogress=%u\n", total ? done * 100 / total : 100, total ? done * 4 / total : 4);
    wchar_t p[32768]; join(p, store, L"build-status.txt"); FILE *f = _wfopen(p, L"wb"); if (f) { fputs(t, f); fclose(f); }
}
static int file_sha256(const wchar_t *path, char *hex, unsigned long long *bytes) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL); if (f == INVALID_HANDLE_VALUE) return 0;
    BCRYPT_ALG_HANDLE alg = NULL; BCRYPT_HASH_HANDLE h = NULL; unsigned char digest[32], *buf = malloc(1 << 20); int ok = 0; *bytes = 0;
    if (buf && BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) >= 0 && BCryptCreateHash(alg, &h, NULL, 0, NULL, 0, 0) >= 0) {
        DWORD got; ok = 1;
        while (ReadFile(f, buf, 1 << 20, &got, NULL) && got) { if (BCryptHashData(h, buf, got, 0) < 0) { ok = 0; break; } *bytes += got; }
        if (ok && BCryptFinishHash(h, digest, 32, 0) < 0) ok = 0;
    }
    if (h) BCryptDestroyHash(h); if (alg) BCryptCloseAlgorithmProvider(alg, 0); free(buf); CloseHandle(f);
    if (ok) for (int i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", digest[i]);
    return ok;
}
static int archive_ok(const wchar_t *p, const char *size, const char *sha) { char hex[65]; unsigned long long n; return file_sha256(p, hex, &n) && n == _strtoui64(size, NULL, 10) && !strcmp(hex, sha); }
static int http_download(const char *url, const wchar_t *out) {
    wchar_t wurl[2048], host[256], pathq[2048]; MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 2048);
    URL_COMPONENTS u; memset(&u, 0, sizeof u); u.dwStructSize = sizeof u; u.lpszHostName = host; u.dwHostNameLength = 256; u.lpszUrlPath = pathq; u.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl, 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) return 0;
    int ok = 0; HINTERNET s = WinHttpOpen(L"ShaolinRecomp-setup", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), c = NULL, r = NULL;
    if (!s) s = WinHttpOpen(L"ShaolinRecomp-setup", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (s) { WinHttpSetTimeouts(s, 30000, 30000, 60000, 600000); c = WinHttpConnect(s, host, u.nPort, 0); }
    if (c) r = WinHttpOpenRequest(c, L"GET", pathq, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, NULL)) {
        DWORD code = 0, len = sizeof code; WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
        HANDLE f = code == 200 ? CreateFileW(out, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
        if (f != INVALID_HANDLE_VALUE) { static char buf[1 << 16]; DWORD got, wrote; ok = 1;
            while (WinHttpReadData(r, buf, sizeof buf, &got)) { if (!got) break; if (!WriteFile(f, buf, got, &wrote, NULL) || wrote != got) { ok = 0; break; } }
            CloseHandle(f); }
    }
    if (r) WinHttpCloseHandle(r); if (c) WinHttpCloseHandle(c); if (s) WinHttpCloseHandle(s); return ok;
}
static void remove_tree(const wchar_t *in) {
    wchar_t dir[32768]; if (wcsncmp(in, L"\\\\?\\", 4)) swprintf(dir, 32768, L"\\\\?\\%ls", in); else wcscpy(dir, in);
    WIN32_FIND_DATAW d; wchar_t pat[32768], p[32768]; swprintf(pat, 32768, L"%ls\\*", dir); HANDLE h = FindFirstFileW(pat, &d);
    if (h != INVALID_HANDLE_VALUE) { do { if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue; join(p, dir, d.cFileName);
        if (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) { if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveDirectoryW(p); else DeleteFileW(p); }   /* a link: never follow it */
        else if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(p); else { SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL); DeleteFileW(p); } } while (FindNextFileW(h, &d)); FindClose(h); }
    RemoveDirectoryW(dir);
}
static unsigned __stdcall setup_worker(void *arg) {
    int force = arg != NULL; wchar_t python[32768], path[32768]; toolkit_python(python);
    join(path, store, L"setup.log"); FILE *lf = _wfopen(path, L"wb"); if (lf) fclose(lf);
    if (!exists(python)) {
        char json[8192] = {0}, file[128], url[1024], size[32], sha[80]; join(path, appdir, L"recipe\\toolkit.json");
        FILE *f = _wfopen(path, L"rb"); if (f) { fread(json, 1, sizeof json - 1, f); fclose(f); }
        if (!pin_field(json, "toolchain", "file", file, sizeof file) || !pin_field(json, "toolchain", "url", url, sizeof url) ||
            !pin_field(json, "toolchain", "size", size, sizeof size) || !pin_field(json, "toolchain", "sha256", sha, sizeof sha)) {
            setup_status("SETUP FAILED: recipe/toolkit.json is damaged. Re-download this release."); return 1; }
        wchar_t ws[32768]; toolkit_dir(ws);
        wchar_t receipt[32768]; join(receipt, ws, L"toolkit-ready.json");
        if (exists(receipt)) { setup_status("SETUP FAILED: an installed build tool is damaged. Remove only the toolkits folder to prepare it again."); return 1; }
        if (GetFileAttributesW(ws) != INVALID_FILE_ATTRIBUTES) remove_tree(ws);
        wchar_t cache[32768], zip[32768], partial[32768], wfile[128]; join(cache, store, L"downloads"); ensure(cache);
        MultiByteToWideChar(CP_UTF8, 0, file, -1, wfile, 128); join(zip, cache, wfile); swprintf(partial, 32768, L"%ls.partial", zip);
        if (archive_ok(zip, size, sha)) setup_status("Verified cached download of the build tools");
        else {
            setup_status("Downloading build tools (about 210 MB, first installation only)\nprogress=1\n"); int got = 0;
            for (int attempt = 1; attempt <= 3 && !got; attempt++) { got = http_download(url, partial) && archive_ok(partial, size, sha); if (!got && attempt < 3) { setup_status("Retrying the download"); Sleep(3000); } }
            if (!got || !MoveFileExW(partial, zip, MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(partial); setup_status("SETUP FAILED: the build tools could not be downloaded (or failed their SHA-256 check). Check your internet connection and try again."); return 1; }
        }
        wchar_t stage[32768], dest[32768]; swprintf(stage, 32768, L"%ls\\toolkits\\new-%llu", store, (unsigned long long)GetTickCount64() % 1000000);
        join(dest, stage, L"work\\tooling\\toolchain"); ensure(dest);
        char why[300]; if (!zip_extract(zip, dest, unpack_progress, why, sizeof why)) { remove_tree(stage); char t[400]; snprintf(t, sizeof t, "SETUP FAILED: the build tools could not be unpacked: %s", why); setup_status(t); return 1; }
        wchar_t parent[32768]; wcscpy(parent, ws); PathRemoveFileSpecW(parent); ensure(parent);
        if (!MoveFileW(stage, ws)) { remove_tree(stage); setup_status("SETUP FAILED: the build tools could not be put in place."); return 1; }
        if (!exists(python)) { setup_status("SETUP FAILED: the build tools have no portable Python."); return 1; }
    }
    wchar_t script[32768], cmd[65536]; join(script, appdir, L"tools\\setup_game.py");
    swprintf(cmd, 65536, L"\"%ls\" \"%ls\" --data-root \"%ls\"%ls", python, script, store, force ? L" --force-compile" : L"");
    HANDLE p; if (!run_hidden(cmd, &p)) { setup_status("SETUP FAILED: the build tools' Python could not start."); return 1; }
    WaitForSingleObject(p, INFINITE); DWORD code = 1; GetExitCodeProcess(p, &code); CloseHandle(p); return code;
}
static void start_setup(int force) {
    wchar_t st[32768]; join(st, store, L"build-status.txt"); DeleteFileW(st);
    uintptr_t t = _beginthreadex(NULL, 0, setup_worker, force ? (void *)1 : NULL, 0, NULL);
    if (!t) { notice(L"The setup could not start."); return; }
    worker = (HANDLE)t; busy = 2; build_percent = 0; page = P_SETUP; sel = 0;
    notice(L"Preparing your native game. This takes a while the first time.");
}

/* Copy the chosen disc into the game folder, then set up. */
static wchar_t chosen_bin[32768];
static DWORD CALLBACK copy_progress(LARGE_INTEGER total, LARGE_INTEGER done, LARGE_INTEGER a, LARGE_INTEGER b, DWORD c, DWORD d, HANDLE e, HANDLE f, LPVOID g) {
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g;
    if (total.QuadPart) build_percent = (int)(done.QuadPart * 100 / total.QuadPart);
    return PROGRESS_CONTINUE;
}
static unsigned __stdcall copy_worker(void *arg) {
    (void)arg; wchar_t dest[32768], tmp[32768]; ensure(store); join(dest, store, L"game-disc.bin"); swprintf(tmp, 32768, L"%ls.partial", dest);
    BOOL cancel = FALSE;
    if (!CopyFileExW(chosen_bin, tmp, copy_progress, NULL, &cancel, 0) || !MoveFileExW(tmp, dest, MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(tmp); return 1; }
    return 0;
}
static void find_game(void) {
    wchar_t path[32768] = {0}; OPENFILENAMEW o = {0}; o.lStructSize = sizeof o; o.hwndOwner = mainwindow;
    o.lpstrFilter = L"PlayStation disc image (*.bin;*.cue;*.iso)\0*.bin;*.cue;*.iso\0All files\0*.*\0"; o.lpstrFile = path; o.nMaxFile = 32768;
    o.lpstrTitle = L"Find your Shaolin disc image"; o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    wchar_t bin[32768];
    if (!resolve_cue(path, bin) || !validate_disc(bin)) { wchar_t w[300]; MultiByteToWideChar(CP_UTF8, 0, error_text, -1, w, 300); notice(w); return; }
    wcscpy(chosen_bin, bin);
    uintptr_t t = _beginthreadex(NULL, 0, copy_worker, NULL, 0, NULL);
    if (!t) { notice(L"The disc image could not be copied."); return; }
    worker = (HANDLE)t; busy = 1; build_percent = 0; page = P_SETUP; notice(L"Disc verified: Shaolin (Europe). Copying it into your game folder...");
}

/* ---- Game folder: where the game is installed (about 6 GB) ------------------------------------
 * %LOCALAPPDATA%\ShaolinRecomp unless the player picks another folder or drive: Install folder on
 * the first page, Game folder under Game installation. The choice is kept in the registry
 * (HKCU\Software\ShaolinRecomp, GameFolder), not in a file, so nothing has to stay in AppData.
 * A folder that already holds an installation is simply used. An installed game is copied to the
 * new folder (saves, settings and build tools included), the copy is pointed at, and only then is
 * the old folder removed, so stopping half way leaves the game where it was. */
#define REG_KEY L"Software\\ShaolinRecomp"
static wchar_t default_store[32768], move_from[32768], move_to[32768];
static int store_missing, move_created, move_test;   /* move_test: --test-move leaves the registry alone */   /* the chosen folder's drive isn't there (an unplugged USB drive) */
static int read_folder_choice(wchar_t *out) {
    DWORD n = 32768 * sizeof(wchar_t);
    return RegGetValueW(HKEY_CURRENT_USER, REG_KEY, L"GameFolder", RRF_RT_REG_SZ, NULL, out, &n) == ERROR_SUCCESS && out[0];
}
static void save_folder_choice(const wchar_t *p) {
    HKEY k; if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    if (!_wcsicmp(p, default_store)) RegDeleteValueW(k, L"GameFolder");
    else RegSetValueExW(k, L"GameFolder", 0, REG_SZ, (const BYTE *)p, (DWORD)((wcslen(p) + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
}
static int is_dir(const wchar_t *p) { DWORD a = GetFileAttributesW(p); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
/* \\?\ form, so the build tools' deep folders (past 260 characters) copy and delete too. */
static void long_form(wchar_t *out, const wchar_t *p) {
    if (!wcsncmp(p, L"\\\\?\\", 4)) wcscpy(out, p);
    else if (!wcsncmp(p, L"\\\\", 2)) swprintf(out, 32768, L"\\\\?\\UNC\\%ls", p + 2);
    else swprintf(out, 32768, L"\\\\?\\%ls", p);
}
static int inside(const wchar_t *child, const wchar_t *parent) {
    size_t n = wcslen(parent); return !_wcsnicmp(child, parent, n) && (child[n] == L'\\' || (n && parent[n - 1] == L'\\'));
}
static int holds_install(const wchar_t *d) {
    wchar_t p[32768]; join(p, d, L"game-disc.bin"); if (exists(p)) return 1;
    join(p, d, L"local-build.json"); if (exists(p)) return 1;
    join(p, d, L"toolkits"); if (is_dir(p)) return 1;
    join(p, d, L"downloads"); return is_dir(p);
}
static void store_changed(void) {
    join(ini, store, L"launcher.ini"); load_settings(); refresh_install_state(); store_missing = 0;
    page = installed ? P_MAIN : disc_present ? P_INSTALL : P_IMPORT; sel = 0;
}
static int pick_folder(wchar_t *out) {
    IFileOpenDialog *d = NULL; int ok = 0;
    const wchar_t *test = _wgetenv(L"SH_TEST_PICK");   /* tests: the folder the dialog would return */
    if (test && *test) { wcsncpy(out, test, 32767); out[32767] = 0; return 1; }
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) return 0;
    DWORD o = 0; IFileOpenDialog_GetOptions(d, &o); IFileOpenDialog_SetOptions(d, o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    IFileOpenDialog_SetTitle(d, L"Choose where to install Shaolin Recomp (about 6 GB)");
    IFileOpenDialog_SetOkButtonLabel(d, L"Install here");
    wchar_t start[32768]; wcscpy(start, store); PathRemoveFileSpecW(start); IShellItem *si = NULL;
    if (is_dir(start) && SUCCEEDED(SHCreateItemFromParsingName(start, NULL, &IID_IShellItem, (void **)&si))) { IFileOpenDialog_SetFolder(d, si); IShellItem_Release(si); }
    if (SUCCEEDED(IFileOpenDialog_Show(d, mainwindow))) {
        IShellItem *it = NULL; PWSTR p = NULL;
        if (SUCCEEDED(IFileOpenDialog_GetResult(d, &it)) && SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &p))) { wcsncpy(out, p, 32767); out[32767] = 0; ok = 1; }
        if (p) CoTaskMemFree(p); if (it) IShellItem_Release(it);
    }
    IFileOpenDialog_Release(d); return ok;
}
static ULONGLONG tree_size(const wchar_t *dir) {
    wchar_t p[32768]; join(p, dir, L"*"); WIN32_FIND_DATAW d; HANDLE h = FindFirstFileW(p, &d); ULONGLONG n = 0;
    if (h == INVALID_HANDLE_VALUE) return 0;
    do { if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..") || (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        join(p, dir, d.cFileName);
        n += (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? tree_size(p) : ((ULONGLONG)d.nFileSizeHigh << 32 | d.nFileSizeLow);
    } while (FindNextFileW(h, &d));
    FindClose(h); return n;
}
static ULONGLONG move_total, move_done;
static DWORD CALLBACK move_progress(LARGE_INTEGER total, LARGE_INTEGER done, LARGE_INTEGER a, LARGE_INTEGER b, DWORD c, DWORD d, HANDLE e, HANDLE f, LPVOID g) {
    (void)total; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g;
    if (move_total) build_percent = (int)((move_done + (ULONGLONG)done.QuadPart) * 99 / move_total);
    return PROGRESS_CONTINUE;
}
static int copy_tree(const wchar_t *src, const wchar_t *dst) {
    wchar_t p[32768], q[32768]; join(p, src, L"*"); WIN32_FIND_DATAW d;
    if (!CreateDirectoryW(dst, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return 0;
    HANDLE h = FindFirstFileW(p, &d); if (h == INVALID_HANDLE_VALUE) return 0;   /* even an empty folder lists "." */
    int ok = 1;
    do { if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..") || (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        join(p, src, d.cFileName); join(q, dst, d.cFileName);
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ok = copy_tree(p, q);
        else { ok = CopyFileExW(p, q, move_progress, NULL, NULL, 0); move_done += (ULONGLONG)d.nFileSizeHigh << 32 | d.nFileSizeLow; }
    } while (ok && FindNextFileW(h, &d));
    FindClose(h); return ok;
}
/* runtime\overlay_toolchain\compiler.txt names the build tools' clang by its full path. */
static void repoint_compiler(const wchar_t *from, const wchar_t *to) {
    wchar_t p[32768]; join(p, to, L"runtime\\overlay_toolchain\\compiler.txt");
    char a[4 * 32768], b[4 * 32768], text[8192] = {0}; FILE *f = _wfopen(p, L"rb"); if (!f) return;
    fread(text, 1, sizeof text - 1, f); fclose(f);
    WideCharToMultiByte(CP_UTF8, 0, from, -1, a, sizeof a, NULL, NULL); WideCharToMultiByte(CP_UTF8, 0, to, -1, b, sizeof b, NULL, NULL);
    size_t n = strlen(a); if (_strnicmp(text, a, n)) return;
    if (!(f = _wfopen(p, L"wb"))) return; fputs(b, f); fputs(text + n, f); fclose(f);
}
static unsigned __stdcall move_worker(void *arg) {
    wchar_t from[32768], to[32768]; long_form(from, move_from); long_form(to, move_to);
    /* Same drive: one rename. Otherwise (or if something holds a file open): copy, then delete.
     * arg non-NULL (the --test-move switch): always copy. */
    int same = !arg && PathGetDriveNumberW(move_from) >= 0 && PathGetDriveNumberW(move_from) == PathGetDriveNumberW(move_to);
    if (same) { RemoveDirectoryW(to); if (MoveFileW(from, to)) { build_percent = 99; repoint_compiler(move_from, move_to); if (!move_test) save_folder_choice(move_to); return 0; } }
    move_total = tree_size(from) + 1; move_done = 0;
    if (!copy_tree(from, to)) { remove_tree(to); if (!move_created) CreateDirectoryW(to, NULL); return 1; }
    repoint_compiler(move_from, move_to); if (!move_test) save_folder_choice(move_to);
    remove_tree(from); return 0;
}
static int ascii_usable(const wchar_t *p) {
    int plain = 1; for (const wchar_t *c = p; *c; c++) if (*c > 127) plain = 0;
    if (plain) return 1;
    wchar_t s[32768]; if (!GetShortPathNameW(p, s, 32768)) return 0;
    for (const wchar_t *c = s; *c; c++) if (*c > 127) return 0;
    return 1;
}
static void choose_folder(void) {
    if (busy) { notice(L"Wait until the current step has finished."); return; }
    if (game_process) { notice(L"Close the game first."); return; }
    wchar_t f[32768], target[32768];
    if (!pick_folder(f)) return;
    PathRemoveBackslashW(f);
    /* An installation already there is used as it is; an empty folder (one made in the dialog)
     * is used directly; any other folder gets a ShaolinRecomp folder of its own. */
    if (holds_install(f) || (PathIsDirectoryEmptyW(f) && _wcsicmp(f, appdir) && !PathIsRootW(f))) wcscpy(target, f);
    else join(target, f, L"ShaolinRecomp");
    if (!_wcsicmp(target, appdir)) join(target, appdir, L"game");
    if (!_wcsicmp(target, store)) { notice(L"Your game is already in that folder."); return; }
    if (inside(target, store)) { notice(L"That folder is inside your current game folder. Pick one outside it."); return; }
    wchar_t root[MAX_PATH]; wcsncpy(root, f, 3); root[3] = 0; UINT type = GetDriveTypeW(f[1] == L':' ? root : NULL);
    if (!wcsncmp(f, L"\\\\", 2) || type == DRIVE_REMOTE) { notice(L"Network folders can't hold the game: the build tools need a drive on this PC."); return; }
    if (type == DRIVE_CDROM) { notice(L"Pick a folder on a drive the game can write to."); return; }
    if (holds_install(target)) {   /* use an existing installation, e.g. after reinstalling Windows */
        wcscpy(store, target); save_folder_choice(store); store_changed();
        wchar_t m[600]; swprintf(m, 600, L"Using the Shaolin Recomp installation in %ls.", store); notice(m); return;
    }
    int created = !is_dir(target); ensure(target);
    wchar_t test[32768]; join(test, target, L"write-test.tmp"); FILE *t = _wfopen(test, L"wb");
    if (!t) { if (created) RemoveDirectoryW(target); notice(L"That folder can't be written to. Pick another one."); return; }
    fclose(t); DeleteFileW(test);
    if (!ascii_usable(target)) {
        if (created) RemoveDirectoryW(target);
        notice(L"The build tools can't use a folder path with non-English letters on this drive. Pick a folder like D:\\Games."); return;
    }
    int moving = holds_install(store) && !store_missing;
    ULONGLONG need = moving ? tree_size(store) + (200ull << 20) : (6ull << 30); ULARGE_INTEGER freeb;
    if (GetDiskFreeSpaceExW(target, &freeb, NULL, NULL) && freeb.QuadPart < need) {
        if (created) RemoveDirectoryW(target);
        wchar_t m[300]; swprintf(m, 300, L"Not enough space on that drive: %.1f GB free, about %.1f GB needed.", freeb.QuadPart / 1073741824.0, need / 1073741824.0); notice(m); return;
    }
    if (!moving) {   /* nothing installed yet: start using the new folder, keeping the launcher's settings */
        wchar_t a[32768], b[32768]; join(a, store, L"launcher.ini"); join(b, target, L"launcher.ini");
        if (exists(a)) CopyFileW(a, b, TRUE);
        if (!store_missing && !inside(appdir, store)) {   /* tidy the old folder if only the launcher's small files are in it */
            static const wchar_t *small[] = {L"launcher.ini", L"update.log", L"setup.log", L"build-status.txt"};
            for (int i = 0; i < 4; i++) { join(a, store, small[i]); DeleteFileW(a); }
            RemoveDirectoryW(store);
        }
        wcscpy(store, target); save_folder_choice(store); store_changed();
        wchar_t m[600]; swprintf(m, 600, L"The game will be installed in %ls.", store); notice(m); return;
    }
    if (inside(appdir, store)) { if (created) RemoveDirectoryW(target); notice(L"The launcher itself is inside the game folder, so it can't be moved from here."); return; }
    wchar_t q[1200]; swprintf(q, 1200, L"Move your game to %ls?\n\nYour saves, settings and build tools go with it (%.1f GB). This can take a few minutes; the old folder is removed once the copy is complete.",
                             target, (need - (200ull << 20)) / 1073741824.0);
    if (MessageBoxW(mainwindow, q, APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) { if (created) RemoveDirectoryW(target); return; }
    wcscpy(move_from, store); wcscpy(move_to, target); move_created = created;
    uintptr_t th = _beginthreadex(NULL, 0, move_worker, NULL, 0, NULL);
    if (!th) { notice(L"The move could not start."); return; }
    worker = (HANDLE)th; busy = 3; build_percent = 0; page = P_SETUP; sel = 0;
    notice(L"Moving your game. Keep this window open.");
}

/* ---- Play ----------------------------------------------------------------- */
static void toml_path(FILE *f, const wchar_t *p) {
    char out[4 * 32768]; WideCharToMultiByte(CP_UTF8, 0, p, -1, out, sizeof out, NULL, NULL);
    fputc('"', f); for (char *c = out; *c; c++) { if (*c == '\\') fputc('/', f); else { if (*c == '"') fputc('\\', f); fputc(*c, f); } } fputc('"', f);
}
static void runtime_dir(wchar_t *out) { join(out, store, L"runtime"); }
/* Keyboard (the runtime's keybinds.ini, SDL key names, up to two keys each). */
static const char *KEYS_PC =
    "# Shaolin Recomp keyboard layout (PC). Written by the launcher; choose Controls > Keyboard\n"
    "# layout > Custom (or Edit keyboard keys) to keep your own changes.\n"
    "[player1]\nup = W, Up\ndown = S, Down\nleft = A, Left\nright = D, Right\n"
    "cross = K, Return\ncircle = L\nsquare = J\ntriangle = I, Backspace\n"
    "l1 = U, Q\nr1 = O, E\nl2 = Y\nr2 = P\nl3 = None\nr3 = None\nstart = Escape, Space\nselect = Tab\n"
    "ls_up = W, Up\nls_down = S, Down\nls_left = A, Left\nls_right = D, Right\n"
    "rs_up = None\nrs_down = None\nrs_left = None\nrs_right = None\n";
static const char *KEYS_CLASSIC =
    "# Shaolin Recomp keyboard layout (classic). Written by the launcher.\n"
    "[player1]\nup = Up\ndown = Down\nleft = Left\nright = Right\n"
    "cross = X\ncircle = S\nsquare = Z\ntriangle = A\n"
    "l1 = Q\nr1 = W\nl2 = E\nr2 = R\nl3 = T\nr3 = Y\nstart = Return\nselect = Right Shift\n"
    "ls_up = Up\nls_down = Down\nls_left = Left\nls_right = Right\n"
    "rs_up = None\nrs_down = None\nrs_left = None\nrs_right = None\n";
static const char *KEYS_P2_OFF =   /* player 2 plays on a controller: the keyboard drives player 1 only */
    "[player2]\nup = None\ndown = None\nleft = None\nright = None\ncross = None\ncircle = None\n"
    "square = None\ntriangle = None\nl1 = None\nr1 = None\nl2 = None\nr2 = None\nl3 = None\nr3 = None\n"
    "start = None\nselect = None\nls_up = None\nls_down = None\nls_left = None\nls_right = None\n";
static void write_keybinds(const wchar_t *runtime, int force) {
    wchar_t p[32768]; join(p, runtime, L"keybinds.ini");
    if (opt_keys == 2 && !force && exists(p)) return;
    FILE *f = _wfopen(p, L"wb"); if (!f) return;
    fputs(opt_keys == 1 ? KEYS_CLASSIC : KEYS_PC, f); fputs(KEYS_P2_OFF, f); fclose(f);
}
static int connected_pads(void);
static int write_game_config(wchar_t *out) {
    wchar_t exe[32768], cue[32768], runtime[32768], saves[32768], settings[32768];
    join(out, store, L"game.toml"); join(exe, store, L"inputs\\SLES_016.58"); join(cue, store, L"installed-disc.cue");
    runtime_dir(runtime); join(saves, store, L"saves"); ensure(saves);
    FILE *f = _wfopen(out, L"wb"); if (!f) return 0;
    fputs("[game]\nname=\"Shaolin\"\nid=\"SLES-01658\"\nplayers=8\nexe=", f); toml_path(f, exe); fputs("\ndisc=", f); toml_path(f, cue);
    fputs("\nload_address=\"0x80010000\"\nentry_pc=\"0x80051648\"\ntext_size=\"0x58800\"\nstack_base=\"0x801FFFF0\"\n", f);
    /* The runtime requires [recompiler]; its background compiler uses the same seeds and output. */
    wchar_t seeds[32768], gen[32768]; join(seeds, store, L"compile\\seeds.txt"); join(gen, store, L"compile\\framework-generated");
    fputs("[recompiler]\nstrict=true\nseeds=", f); toml_path(f, seeds); fputs("\nout_dir=", f); toml_path(f, gen); fputs("\n", f);
    fputs("[runtime]\nwindow_title=\"Shaolin\"\nbios_hle=false\nopenbios=true\nidle_skip=true\nfast_boot=true\noverlay_cache=true\nturbo_audio_sink=true\nmemcard_dir=", f); toml_path(f, saves);
    fprintf(f, "\n[video]\nrenderer=\"opengl\"\nwindow_width=1280\ninternal_resolution=\"%s\"\ndynamic_resolution=false\ntexture_filtering=\"%s\"\nantialiasing_mode=\"%s\"\nvsync=\"%s\"\nrender_thread=true\n",
            res_values[opt_res], filter_values[opt_filter], aa_values[opt_aa], opt_vsync ? "on" : "off");
    /* Textures in true perspective: the game's 3D routines keep each vertex's depth (see
     * runtime-CMakeLists.txt), so walls and floors no longer swim as the camera moves. */
    fputs("perspective_texturing=true\n", f);
    /* The runtime's image-based frame generation is not used: its made-up pictures looked odd. */
    fputs("frame_generation=false\n", f);
    /* 60 Hz: battles get extra CPU time per frame (the plugin opens the gate in battles only). */
    if (opt_fps != 1 || play_online) fputs("[timing]\nguest_cycle_scale=5\nguest_cycle_scale_gated=true\n", f);
    /* Widescreen pieces are inert at 4:3; the culling key must match the build's. Gameplay
     * frames (widened) are those of the battle (module ID 4) and field (9) modules resident
     * at 0x801A13D8; title, menus, loading cards and movies stay 4:3. gte_game_mode: without
     * it the runtime's 2D-scene check (no polygons past the 4:3 edge yet) kept the field at
     * 4:3 pillarboxed; with it, 3D gameplay frames are always presented wide. */
    fputs("[widescreen]\nauto_ui_squash=true\nhud_sprt_squash=true\ngte_game_mode=true\n"
          "gameplay_state_addr=\"0x801A13D8\"\ngameplay_state_values=[\"0x4\",\"0x9\"]\n"
          "[widescreen.cull]\nauto_screen_x=true\n", f);
    /* Controllers: player 1 takes the first one connected (the game adds the keyboard on top,
     * shaolin_pc's pad hook), player 2 the second, and so on. With none, player 1 is the
     * keyboard. Players 3 to 8 use the game's own multiplayer support, two multitaps (SCPH-1070,
     * players 1-4 and 5-8) as on the PlayStation; the game reads slot A of the first tap as
     * player 1, so one or two controllers play exactly as with plain pads. */
    const int pads = connected_pads();
    /* multitap_analog off: pads on a multitap answer as plain digital pads, as real ones do; the
     * runtime's DualShock-on-tap option put the game's pad driver into config mode, where it
     * stopped reading buttons. */
    fputs("[controller]\nmultitap=true\nmultitap_analog=false\n", f);
    if (pads) fprintf(f, "p1_device=\"gamepad\"\n%s", pads > 1 ? "p2_device=\"gamepad\"\n" : "");
    fclose(f);
    /* Window mode lives in the runtime's own settings.toml ([video] fullscreen 0/1/2), and so do
     * players 3 to 5 (the game config above only names players 1 and 2). */
    join(settings, runtime, L"settings.toml");
    f = _wfopen(settings, L"wb");
    if (f) {
        fprintf(f, "[video]\nfullscreen = %d\n", opt_window);
        fputs("[controller]\nmultitap_analog = false\n", f);   /* also what online rooms start with */
        for (int i = 3; i <= pads; i++) fprintf(f, "p%d_device = \"gamepad\"\n", i);
        fclose(f);
    }
    write_keybinds(runtime, 0);
    return 1;
}
/* The build includes online play when setup could fetch its components (install_game.py). */
static int online_built(void) {
    wchar_t p[32768]; join(p, store, L"local-build.json"); FILE *f = _wfopen(p, L"rb"); if (!f) return 0;
    char b[4096]; size_t n = fread(b, 1, sizeof b - 1, f); fclose(f); b[n] = 0; return strstr(b, "\"online\": true") != NULL;
}
static void play(int online) {
    if (online && !online_built()) { notice(L"Online play isn't in your game yet: choose Game installation > Rebuild game (needs the internet once)."); return; }
    play_online = online;
    if (game_process) { DWORD c; if (GetExitCodeProcess(game_process, &c) && c == STILL_ACTIVE) { notice(L"Shaolin is already running."); return; } CloseHandle(game_process); game_process = NULL; }
    wchar_t cfg[32768], exe[32768], runtime[32768], cmd[65536]; runtime_dir(runtime); join(exe, runtime, L"ShaolinNative.exe");
    if (!exists(exe)) { notice(L"Your native game isn't built yet: choose Game installation > Rebuild game."); return; }
    if (!write_game_config(cfg)) { notice(L"The game settings could not be written."); return; }
    SetEnvironmentVariableW(L"SHAOLIN_FPS", opt_fps == 1 ? L"original" : L"60");
    SetEnvironmentVariableW(L"SHAOLIN_FAST_LOADING", opt_fast_loading ? L"1" : L"0");
    SetEnvironmentVariableW(L"SHAOLIN_HUD", opt_hud ? L"1" : L"0");
    opt_camera = GetPrivateProfileIntW(L"options", L"camera", 0, ini) ? 1 : 0;   /* the game's last answer */
    SetEnvironmentVariableW(L"SHAOLIN_CAMERA", opt_camera ? L"third" : L"original");
    SetEnvironmentVariableW(L"SHAOLIN_SHADOWS", opt_shadow ? L"smooth" : L"original");
    SetEnvironmentVariableW(L"SHAOLIN_LIFEBAR", lifebar_values[opt_lifebar]);   /* only the picture: fine online */
    SetEnvironmentVariableW(L"SHAOLIN_MOUSE", opt_mouse ? L"1" : L"0");
    SetEnvironmentVariableW(L"SHAOLIN_ACH_POPUPS", opt_ach_popups ? L"1" : L"0");
    wchar_t asp[16]; MultiByteToWideChar(CP_UTF8, 0, aspect_values[opt_aspect], -1, asp, 16); SetEnvironmentVariableW(L"SHAOLIN_ASPECT", asp);
    char ch[128] = ""; for (int i = 0; i < CH_COUNT; i++) if (cheat[i]) { if (ch[0]) strcat(ch, ","); strcat(ch, cheat_tokens[i]); }
    wchar_t wch[128]; MultiByteToWideChar(CP_UTF8, 0, ch, -1, wch, 128); SetEnvironmentVariableW(L"SHAOLIN_CHEATS", ch[0] ? wch : NULL);
    /* Online: every player's game must run alike, so the settings that change the game itself
     * are fixed (the game enforces the same once the session starts): 60 Hz timing, fast loading,
     * the original camera, no cheats but every character. The runtime's own launcher opens on
     * its online rooms (recomp-ui: host, join, ready, chat); Play boots straight into the game. */
    if (online) {
        SetEnvironmentVariableW(L"SHAOLIN_FPS", L"60"); SetEnvironmentVariableW(L"SHAOLIN_FAST_LOADING", L"1");
        SetEnvironmentVariableW(L"SHAOLIN_CAMERA", L"original"); SetEnvironmentVariableW(L"SHAOLIN_CHEATS", L"roster");
        /* recomp-ui has no start-on-netplay option; its test script opens the view. A script
         * that runs out quits the launcher, so this one ends in a wait of ~1 year of frames. */
        SetEnvironmentVariableW(L"LNG_SCRIPT", L"view:netplay;wait:2000000000");
    } else SetEnvironmentVariableW(L"LNG_SCRIPT", NULL);
    swprintf(cmd, 65536, L"\"%ls\" --game \"%ls\" %ls", exe, cfg, online ? L"--launcher" : L"--no-launcher");
    wchar_t log[32768]; join(log, store, L"runtime.log");
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE lh = CreateFileW(log, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    STARTUPINFOW si = {0}; PROCESS_INFORMATION pi = {0}; si.cb = sizeof si;
    if (lh != INVALID_HANDLE_VALUE) { si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = si.hStdError = lh; }
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, lh != INVALID_HANDLE_VALUE, 0, NULL, runtime, &si, &pi);
    if (lh != INVALID_HANDLE_VALUE) CloseHandle(lh);
    if (!ok) { notice(L"The game could not start. Your antivirus may be holding it: allow the ShaolinRecomp folder and try again."); return; }
    CloseHandle(pi.hThread); game_process = pi.hProcess; ShowWindow(mainwindow, SW_MINIMIZE);
    notice(L"Shaolin is running. Some antivirus programs hold a newly built game for a moment on its first start.");
}

/* ---- Achievements (achievements.ini, written by the game: sh_achievements.c) -------- */
#include "sh_achievements.h"
#define ACH_SHOWN 8   /* achievement rows on screen at once; the list scrolls */
static long long ach_time[SH_A_COUNT]; static int ach_inn, ach_schools, ach_top;
static wchar_t ach_name[SH_A_COUNT][40], ach_pts[SH_A_COUNT][24], ach_help[600];
static void ach_load(void) {
    wchar_t p[32768]; join(p, store, L"achievements.ini");
    for (int i = 0; i < SH_A_COUNT; i++) {
        wchar_t id[64], v[32]; MultiByteToWideChar(CP_UTF8, 0, sh_achievements[i].id, -1, id, 64);
        GetPrivateProfileStringW(L"achievements", id, L"0", v, 32, p); ach_time[i] = _wtoi64(v);
        /* the banner's capitals, in title case for the launcher ("T'AI CHI CHUAN" -> "T'ai Chi Chuan") */
        MultiByteToWideChar(CP_UTF8, 0, sh_achievements[i].name, -1, ach_name[i], 40);
        for (int k = 1; ach_name[i][k]; k++) if (ach_name[i][k - 1] != L' ') ach_name[i][k] = towlower(ach_name[i][k]);
        swprintf(ach_pts[i], 24, ach_time[i] ? L"\u2713  %d pts" : L"%d pts", sh_achievements[i].points);
    }
    ach_inn = GetPrivateProfileIntW(L"progress", L"inn_nights", 0, p);
    ach_schools = GetPrivateProfileIntW(L"progress", L"schools", 0, p) & 63;
}
static void ach_totals(int *earned, int *total, int *count) {
    *earned = *total = *count = 0;
    for (int i = 0; i < SH_A_COUNT; i++) { *total += sh_achievements[i].points; if (ach_time[i]) { *earned += sh_achievements[i].points; ++*count; } }
}
static const wchar_t *ach_help_for(int i) {
    int e, t, c; ach_totals(&e, &t, &c);
    if (i < 0) { swprintf(ach_help, 600, L"%d of %d earned, %d of %d points. Story ones count with story cheats off.", c, SH_A_COUNT, e, t); return ach_help; }
    wchar_t d[300]; MultiByteToWideChar(CP_UTF8, 0, sh_achievements[i].desc, -1, d, 300);
    wchar_t extra[160] = L"";
    if (ach_time[i]) {
        time_t tt = (time_t)ach_time[i]; struct tm *tm = localtime(&tt); wchar_t day[64] = L"";
        if (tm) wcsftime(day, 64, L"%d %B %Y", tm);
        swprintf(extra, 160, L"  Earned %ls.", day);
    } else if (sh_achievements[i].progress_goal) {
        int have = i == SH_A_INN_10 ? ach_inn : __builtin_popcount((unsigned)ach_schools), goal = sh_achievements[i].progress_goal;
        swprintf(extra, 160, L"  %d of %d so far.", have > goal ? goal : have, goal);
    }
    swprintf(ach_help, 600, L"%ls%ls", d, extra); return ach_help;
}

/* ---- Rows ------------------------------------------------------------------ */
typedef struct { const wchar_t *label; const wchar_t *value; } Row;
static int row_dim[16];   /* rows() marks achievements not earned yet */
/* The folder rows show a path and open a folder picker: no ◂ ▸, left/right do nothing. */
static int folder_row(int i) { return (page == P_IMPORT && i == 1) || (page == P_INSTALL && i == 3); }
static int rows(Row *r) {
    int n = 0; memset(row_dim, 0, sizeof row_dim);
    switch (page) {
    case P_IMPORT:
        r[n++] = (Row){L"Find your game (.bin)", NULL}; r[n++] = (Row){L"Install folder", store}; r[n++] = (Row){L"Quit", NULL}; break;
    case P_SETUP: r[n++] = (Row){busy ? L"Please wait" : L"Continue", NULL}; break;
    case P_MAIN: r[n++] = (Row){L"Play", NULL}; r[n++] = (Row){L"Online", NULL}; r[n++] = (Row){L"Options", NULL};
        r[n++] = (Row){L"Controls", NULL}; r[n++] = (Row){L"Cheats", NULL}; r[n++] = (Row){L"Achievements", NULL};
        r[n++] = (Row){L"Game installation", NULL}; r[n++] = (Row){L"Quit", NULL}; break;
    case P_ACH:
        for (int i = ach_top; i < ach_top + ACH_SHOWN && i < SH_A_COUNT; i++) { row_dim[n] = !ach_time[i]; r[n++] = (Row){ach_name[i], ach_pts[i]}; }
        row_dim[n] = 0; r[n++] = (Row){L"Pop-ups", opt_ach_popups ? L"On" : L"Off"};   /* row ACH_SHOWN */
        row_dim[n] = 0; r[n++] = (Row){L"Back", NULL}; break;
    case P_CONTROLS:
        r[n++] = (Row){L"Keyboard layout", keys_names[opt_keys]};
        r[n++] = (Row){L"Edit keyboard keys", NULL};
        r[n++] = (Row){L"Mouse in menus", opt_mouse ? L"On" : L"Off"};
        r[n++] = (Row){L"Back", NULL}; break;
    case P_CHEATS:
        for (int i = 0; i < CH_COUNT; i++) r[n++] = (Row){cheat_names[i], cheat[i] ? L"On" : L"Off"};
        r[n++] = (Row){L"Back", NULL}; break;
    case P_OPTIONS:
        r[n++] = (Row){L"Frame rate", fps_names[opt_fps]}; r[n++] = (Row){L"Render resolution", res_names[opt_res]};
        r[n++] = (Row){L"Aspect ratio", aspect_names[opt_aspect]}; r[n++] = (Row){L"Display", window_names[opt_window]};
        r[n++] = (Row){L"Texture filter", filter_names[opt_filter]};
        r[n++] = (Row){L"Anti-aliasing", aa_names[opt_aa]}; r[n++] = (Row){L"HUD and text", opt_hud ? L"HD" : L"Original"};
        r[n++] = (Row){L"Lifebar colour", lifebar_names[opt_lifebar]};
        r[n++] = (Row){L"Shadows", opt_shadow ? L"Smooth" : L"Original"};
        r[n++] = (Row){L"V-Sync", opt_vsync ? L"On" : L"Off"};
        r[n++] = (Row){L"Fast loading", opt_fast_loading ? L"On" : L"Off"}; r[n++] = (Row){L"Back", NULL}; break;
    case P_INSTALL:
        r[n++] = (Row){L"Rebuild game", NULL}; r[n++] = (Row){L"Change game disc", NULL}; r[n++] = (Row){L"Open game folder", NULL};
        r[n++] = (Row){L"Game folder", store}; r[n++] = (Row){L"Open setup log", NULL}; r[n++] = (Row){L"Report a problem", NULL}; r[n++] = (Row){L"Back", NULL}; break;
    }
    return n;
}
static const wchar_t *help_for(void) {
    if (page == P_OPTIONS) switch (sel) {
        case 0: return opt_fps == 1 ? L"The PAL disc's own timing: 50 Hz, battles at 25 frames a second."
                     : L"60 Hz timing, the speed of the original 60 Hz release: the game draws its own 30 pictures a second, as on the PlayStation.";
        case 1: return L"The resolution the game's 3D is drawn at: up to 4K, scaled to your window.";
        case 2: return opt_aspect ? L"A wider 3D view, not a stretched picture. HUD, movies and menus keep their shape."
                                  : L"The PlayStation's own 4:3 picture.";
        case 3: return opt_window == 1 ? L"Borderless: a window the size of your screen, instant Alt+Tab." : opt_window == 2 ? L"Fullscreen: exclusive fullscreen, the display switches to the game." : L"A normal window. Alt+Enter switches to fullscreen in game.";
        case 4: return L"Sharp keeps the PlayStation's pixels; Smooth and xBR soften them.";
        case 5: return L"Smooths jagged polygon edges. FXAA HQ is sharper and costs a little more.";
        case 6: return opt_hud ? L"Letters, HUD, icons and painted portraits drawn smooth at your resolution. The 3D keeps your filter."
                               : L"The PlayStation's own pixels for letters, the HUD and portraits.";
        case 7: return opt_lifebar ? L"The colour of the lifebars in fights. Online, the others see their own choice."
                                   : L"The colour of the lifebars in fights: the game's own green.";
        case 8: return opt_shadow ? L"Shadows get smooth, rounded edges at your resolution, in the story and in fights."
                                  : L"The PlayStation's own blocky shadow edges.";
        case 9: return L"Matches frames to your display to stop tearing.";
        case 10: return L"Loads finish much sooner. Fights, movies and music still play at normal speed.";
    }
    if (page == P_CONTROLS) switch (sel) {
        case 0: return opt_keys == 0 ? L"WASD move, K/Enter X, L O, J Square, I/Backspace Triangle, U O Y P shoulders, Esc Start."
             : opt_keys == 1 ? L"Arrows move, X X, S O, Z Square, A Triangle, Q W E R shoulders, Enter Start."
             : L"Your own keys from keybinds.ini (Edit keyboard keys). The launcher leaves them alone.";
        case 1: return L"Opens keybinds.ini in Notepad and switches the layout to Custom.";
        case 2: return L"Wheel moves through menus, left click chooses, right click goes back. Off during fights.";
    }
    if (page == P_IMPORT) return sel == 1 ? L"Where the game is installed (about 6 GB). Choose to pick another folder or drive."
                                          : L"Pick the .bin (or .cue) of your own Shaolin disc (Europe, SLES-01658). Nothing is downloaded from the game.";
    if (page == P_INSTALL) switch (sel) {
        case 0: return L"Compiles your native game again from your installed disc.";
        case 1: return L"Choose a different disc image of Shaolin.";
        case 3: return L"Where the game is installed. Choose to move it to another folder or drive: saves and settings go with it.";
        case 5: return L"Saves a ZIP to your Desktop with the launcher's picture, recent logs and your settings (no game data), to attach to a bug report.";
    }
    if (page == P_CHEATS) switch (sel) {
        case 0: return L"Story: your vitality stays full.";
        case 1: return L"Story: your endurance never runs down.";
        case 2: return L"Story: your purse holds the game's maximum, 9,999 copper.";
        case 3: return L"Story: level 99 with maximum might, defense, vitality and endurance.";
        case 4: return L"Versus: every fighter is selectable: Jun, Alex, the masters and everyone from the story. Always on online.";
    }
    if (page == P_ACH && sel == ACH_SHOWN)
        return opt_ach_popups ? L"A small card at the top left of the game as you earn each one. It waits until a fight is over."
                              : L"No card in the game: achievements are still earned, quietly, and listed here.";
    if (page == P_ACH) return ach_help_for(sel < ACH_SHOWN ? ach_top + sel : -1);
    if (page == P_MAIN && sel == 5) { ach_load(); return ach_help_for(-1); }
    if (page == P_MAIN && sel == 1)
        return L"Versus online: host a room (up to 8 players) or join one. Seats nobody takes are played by the computer.";
    return NULL;
}
static void change(int dir) {
    if (page == P_CHEATS) { if (sel < CH_COUNT) { cheat[sel] = !cheat[sel]; save_settings(); } (void)dir; return; }
    if (page == P_CONTROLS) {
        if (sel == 0) { opt_keys = (opt_keys + (dir > 0 ? 1 : 2)) % 3; save_settings(); }
        else if (sel == 2) { opt_mouse = !opt_mouse; save_settings(); }
        return;
    }
    if (page == P_ACH) { if (sel == ACH_SHOWN) { opt_ach_popups = !opt_ach_popups; save_settings(); } (void)dir; return; }
    if (page != P_OPTIONS) return;
    int *v[] = {&opt_fps, &opt_res, &opt_aspect, &opt_window, &opt_filter, &opt_aa, &opt_hud, &opt_lifebar, &opt_shadow, &opt_vsync, &opt_fast_loading};
    int m[] = {2, 5, 3, 3, 3, 3, 2, LIFEBAR_N, 2, 2, 2};
    if (sel < 11) { *v[sel] = (*v[sel] + (dir > 0 ? 1 : m[sel] - 1)) % m[sel]; save_settings(); }
}
static void back(void) {
    if (page == P_OPTIONS || page == P_INSTALL || page == P_CHEATS || page == P_CONTROLS || page == P_ACH) {
        sel = page == P_OPTIONS ? 2 : page == P_CONTROLS ? 3 : page == P_CHEATS ? 4 : page == P_ACH ? 5 : 6; page = P_MAIN;
    }
}
static void edit_keys(void) {
    wchar_t runtime[32768], p[32768]; runtime_dir(runtime); join(p, runtime, L"keybinds.ini");
    if (opt_keys != 2) write_keybinds(runtime, 1);
    opt_keys = 2; save_settings();
    ShellExecuteW(NULL, L"open", L"notepad.exe", p, NULL, SW_SHOWNORMAL);
}
static void report_problem(void);
static void activate(void) {
    Row r[16]; rows(r); (void)r;
    switch (page) {
    case P_IMPORT: if (sel == 0) find_game(); else if (sel == 1) choose_folder(); else PostQuitMessage(0); break;
    case P_SETUP: if (!busy) { refresh_install_state(); page = installed ? P_MAIN : P_IMPORT; sel = 0; } break;
    case P_MAIN:
        if (sel == 0) play(0); else if (sel == 1) play(1); else if (sel == 2) { page = P_OPTIONS; sel = 0; }
        else if (sel == 3) { page = P_CONTROLS; sel = 0; } else if (sel == 4) { page = P_CHEATS; sel = 0; }
        else if (sel == 5) { ach_load(); page = P_ACH; sel = 0; ach_top = 0; }
        else if (sel == 6) { page = P_INSTALL; sel = 0; } else PostQuitMessage(0); break;
    case P_ACH: if (sel == ACH_SHOWN) { opt_ach_popups = !opt_ach_popups; save_settings(); } else if (sel > ACH_SHOWN) back(); break;
    case P_CONTROLS: if (sel == 3) back(); else if (sel == 1) edit_keys(); else change(1); break;
    case P_CHEATS: if (sel == CH_COUNT) back(); else change(1); break;
    case P_OPTIONS: if (sel == 11) back(); else change(1); break;
    case P_INSTALL:
        if (sel == 0) start_setup(1);
        else if (sel == 1) find_game();
        else if (sel == 2) ShellExecuteW(NULL, L"open", store, NULL, NULL, SW_SHOWNORMAL);
        else if (sel == 3) choose_folder();
        else if (sel == 4) { wchar_t p[32768]; join(p, store, L"build.log"); if (!exists(p)) join(p, store, L"setup.log"); ShellExecuteW(NULL, L"open", p, NULL, NULL, SW_SHOWNORMAL); }
        else if (sel == 5) report_problem();
        else back();
        break;
    }
    InvalidateRect(mainwindow, NULL, FALSE);
}

/* ---- Drawing (32-bit DIB, everything procedural) ---------------------------- */
static int W_, H_; static uint32_t *px; static HBITMAP dib; static HDC memdc; static uint32_t *bg; static float S = 1.f;
static int row_y[16], row_h, row_x0, row_x1, nrows;
#define RGBX(r, g, b) (((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
static uint32_t mix(uint32_t a, uint32_t b, int t /*0..256*/) {
    int r = ((a >> 16 & 255) * (256 - t) + (b >> 16 & 255) * t) >> 8, g = ((a >> 8 & 255) * (256 - t) + (b >> 8 & 255) * t) >> 8, bb = ((a & 255) * (256 - t) + (b & 255) * t) >> 8;
    return RGBX(r, g, bb);
}
static void blend_rect(int x, int y, int w, int h, uint32_t c, int a) {
    for (int j = y < 0 ? 0 : y; j < y + h && j < H_; j++) for (int i = x < 0 ? 0 : x; i < x + w && i < W_; i++) px[j * W_ + i] = mix(px[j * W_ + i], c, a);
}
static void hline(int x0, int x1, int y, uint32_t c, int a) { blend_rect(x0, y, x1 - x0, 1, c, a); }
static unsigned hash32(unsigned x) { x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16; return x; }

/* Gold key-fret ("hui wen") band: a square spiral unit, repeated. */
static void fret_band(int y, int h, uint32_t gold) {
    blend_rect(0, y, W_, h, RGBX(24, 4, 3), 200);
    int u = h * 2 / 3; if (u < 6) u = 6; int t = h / 10 > 0 ? h / 10 : 1; int top = y + (h - u) / 2;
    hline(0, W_, y + t, gold, 210); hline(0, W_, y + h - 2 * t, gold, 210);
    for (int x = -u; x < W_ + u; x += u + u / 3) {
        int g = u / 6 > 1 ? u / 6 : 1;
        /* spiral: left post, top bar, right post, bottom-in bar, inner post, inner bar */
        blend_rect(x, top, t, u, gold, 230); blend_rect(x, top, u, t, gold, 230); blend_rect(x + u - t, top, t, u - 2 * g, gold, 230);
        blend_rect(x + 2 * g, top + u - 2 * g - t, u - 2 * g, t, gold, 230); blend_rect(x + 2 * g, top + 2 * g, t, u - 4 * g, gold, 230);
        blend_rect(x + 2 * g, top + 2 * g, u - 5 * g, t, gold, 230);
        blend_rect(x + u, top + u - t, u / 3, t, gold, 230);
    }
}
static void make_background(void) {
    free(bg); bg = malloc((size_t)W_ * H_ * 4); if (!bg) return;
    float cx = W_ * .5f, cy = H_ * .42f, R = sqrtf(cx * cx + cy * cy);
    int tile = (int)(56 * S); if (tile < 24) tile = 24;
    for (int y = 0; y < H_; y++) for (int x = 0; x < W_; x++) {
        float d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) / R; if (d > 1) d = 1;
        uint32_t c = mix(RGBX(150, 28, 22), RGBX(48, 6, 5), (int)(d * d * 256));
        /* brocade lattice: fine diagonal weave and a darker medallion grid */
        int tx = x % tile, ty = y % tile, m = tile / 2;
        int ring = abs((int)sqrtf((float)((tx - m) * (tx - m) + (ty - m) * (ty - m))) - tile / 3);
        if (ring <= (int)(1.2f * S)) c = mix(c, RGBX(60, 8, 6), 70);
        if (((x + y) / (int)(3 * S + 1)) % 2 == 0 && ((x - y + 4096) / (int)(3 * S + 1)) % 2 == 0) c = mix(c, RGBX(70, 10, 8), 26);
        int n = (hash32((unsigned)(x * 7919 + y * 104729)) & 15) - 8; int r = (c >> 16 & 255) + n / 2, g = (c >> 8 & 255) + n / 4, b = (c & 255) + n / 4;
        r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
        bg[y * W_ + x] = RGBX(r, g, b);
    }
    /* faint gold dragon-medallion rings at the sides, as on a temple banner */
    uint32_t *keep = px; px = bg;
    for (int side = 0; side < 2; side++) {
        float mx = side ? W_ * .88f : W_ * .12f, my = H_ * .58f, rad = H_ * .30f;
        for (int y = (int)(my - rad - 4); y < my + rad + 4; y++) for (int x = (int)(mx - rad - 4); x < mx + rad + 4; x++) {
            if (x < 0 || y < 0 || x >= W_ || y >= H_) continue;
            float d = sqrtf((x - mx) * (x - mx) + (y - my) * (y - my));
            for (int k = 0; k < 3; k++) { float rr = rad * (1.f - k * .18f); if (fabsf(d - rr) < 1.3f * S) px[y * W_ + x] = mix(px[y * W_ + x], RGBX(214, 168, 72), 46); }
            float ang = atan2f(y - my, x - mx); float wave = rad * (.55f + .08f * sinf(ang * 9));
            if (fabsf(d - wave) < 1.1f * S) px[y * W_ + x] = mix(px[y * W_ + x], RGBX(214, 168, 72), 34);
        }
    }
    px = keep;
}
static HFONT font(const wchar_t *face, int size, int weight, int italic) {
    return CreateFontW(-size, 0, 0, 0, weight, italic, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}
static void text(const wchar_t *s, RECT r, HFONT f, COLORREF c, UINT fmt) {
    HGDIOBJ o = SelectObject(memdc, f); SetTextColor(memdc, c); SetBkMode(memdc, TRANSPARENT); DrawTextW(memdc, s, -1, &r, fmt | DT_NOPREFIX); SelectObject(memdc, o);
}
static void text_shadowed(const wchar_t *s, RECT r, HFONT f, COLORREF c, UINT fmt) {
    RECT d = r; OffsetRect(&d, (int)(2 * S), (int)(2 * S)); text(s, d, f, RGB(20, 2, 2), fmt); text(s, r, f, c, fmt);
}
static void frame_rect(int x, int y, int w, int h, uint32_t c, int a, int t) { blend_rect(x, y, w, t, c, a); blend_rect(x, y + h - t, w, t, c, a); blend_rect(x, y, t, h, c, a); blend_rect(x + w - t, y, t, h, c, a); }

/* Project logo: PNG resource 2, decoded once by WIC into premultiplied BGRA. */
static uint32_t *logo_px; static int logo_w, logo_h;
static void load_logo(void) {
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(2), (LPCWSTR)RT_RCDATA); if (!r) return;
    HGLOBAL g = LoadResource(NULL, r); DWORD n = SizeofResource(NULL, r); void *data = g ? LockResource(g) : NULL; if (!data) return;
    IWICImagingFactory *f = NULL; IWICStream *st = NULL; IWICBitmapDecoder *dec = NULL; IWICBitmapFrameDecode *fr = NULL; IWICFormatConverter *cv = NULL;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&f)) &&
        SUCCEEDED(IWICImagingFactory_CreateStream(f, &st)) && SUCCEEDED(IWICStream_InitializeFromMemory(st, data, n)) &&
        SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(f, (IStream *)st, NULL, WICDecodeMetadataCacheOnLoad, &dec)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &fr)) && SUCCEEDED(IWICImagingFactory_CreateFormatConverter(f, &cv)) &&
        SUCCEEDED(IWICFormatConverter_Initialize(cv, (IWICBitmapSource *)fr, &GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom))) {
        UINT w, h; IWICFormatConverter_GetSize(cv, &w, &h); uint32_t *buf = malloc((size_t)w * h * 4);
        if (buf && SUCCEEDED(IWICFormatConverter_CopyPixels(cv, NULL, w * 4, w * h * 4, (BYTE *)buf))) { logo_px = buf; logo_w = (int)w; logo_h = (int)h; } else free(buf);
    }
    if (cv) IWICFormatConverter_Release(cv); if (fr) IWICBitmapFrameDecode_Release(fr); if (dec) IWICBitmapDecoder_Release(dec);
    if (st) IWICStream_Release(st); if (f) IWICImagingFactory_Release(f);
}
/* Area-averaged scale of the premultiplied logo onto the frame. */
static void draw_logo(int x, int y, int w, int h) {
    if (!logo_px || w <= 0 || h <= 0) return;
    for (int j = 0; j < h; j++) {
        int Y = y + j; if (Y < 0 || Y >= H_) continue;
        int sy0 = j * logo_h / h, sy1 = (j + 1) * logo_h / h; if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int i = 0; i < w; i++) {
            int X = x + i; if (X < 0 || X >= W_) continue;
            int sx0 = i * logo_w / w, sx1 = (i + 1) * logo_w / w; if (sx1 <= sx0) sx1 = sx0 + 1;
            unsigned a = 0, r = 0, g = 0, b = 0, c = 0;
            for (int v = sy0; v < sy1 && v < logo_h; v++) for (int u = sx0; u < sx1 && u < logo_w; u++) {
                uint32_t p = logo_px[v * logo_w + u]; a += p >> 24; r += p >> 16 & 255; g += p >> 8 & 255; b += p & 255; c++; }
            if (!c) continue; a /= c; r /= c; g /= c; b /= c; if (!a) continue;
            uint32_t d = px[Y * W_ + X]; unsigned ia = 255 - a;
            px[Y * W_ + X] = RGBX(r + ((d >> 16 & 255) * ia) / 255, g + ((d >> 8 & 255) * ia) / 255, b + ((d & 255) * ia) / 255);
        }
    }
}
static int plaque_h(void) { return (int)((page == P_OPTIONS || page == P_INSTALL || page == P_CHEATS || page == P_MAIN || page == P_ACH ? 132 : 170) * S); }   /* long pages: a shorter plaque leaves room for the help line */
static void draw_plaque(int cx, int top) {
    int pw = (int)(620 * S), ph = plaque_h(), x = cx - pw / 2, y = top;
    blend_rect(x + (int)(6 * S), y + (int)(8 * S), pw, ph, RGBX(10, 0, 0), 120);                 /* shadow */
    for (int j = 0; j < ph; j++) for (int i = 0; i < pw; i++) {                                    /* stone */
        int X = x + i, Y = y + j; if (X < 0 || Y < 0 || X >= W_ || Y >= H_) continue;
        int n = (int)(hash32((unsigned)(X * 31 + Y * 1009)) % 18) - 9, v = (int)(hash32((unsigned)((X / 3) * 131 + (Y / 3) * 977)) % 10);
        uint32_t c = mix(RGBX(244, 241, 232), RGBX(208, 200, 184), j * 256 / ph); int r = (c >> 16 & 255) + n - v, g = (c >> 8 & 255) + n - v, b = (c & 255) + n - v;
        px[Y * W_ + X] = RGBX(r < 0 ? 0 : r > 255 ? 255 : r, g < 0 ? 0 : g > 255 ? 255 : g, b < 0 ? 0 : b > 255 ? 255 : b);
    }
    int t = (int)(3 * S) > 1 ? (int)(3 * S) : 2;
    frame_rect(x - t, y - t, pw + 2 * t, ph + 2 * t, RGBX(92, 58, 22), 255, t);                    /* bronze */
    frame_rect(x - 2 * t, y - 2 * t, pw + 4 * t, ph + 4 * t, RGBX(222, 178, 84), 255, t / 2 + 1);  /* gold */
    frame_rect(x + t, y + t, pw - 2 * t, ph - 2 * t, RGBX(150, 140, 120), 140, 1);
    if (logo_px) {
        int lw = pw - (int)(40 * S), lh = lw * logo_h / logo_w;
        if (lh > ph - (int)(20 * S)) { lh = ph - (int)(20 * S); lw = lh * logo_w / logo_h; }
        draw_logo(cx - lw / 2, y + (ph - lh) / 2, lw, lh);
    } else {
        HFONT f = font(L"Georgia", (int)(64 * S), FW_BOLD, 0); RECT r = {x, y, x + pw, y + ph};
        text(L"WAY OF THE FIST", r, f, RGB(40, 38, 36), DT_CENTER | DT_VCENTER | DT_SINGLELINE); DeleteObject(f);
    }
}
/* Layout grid (all in units of S): one centred content column the width of the logo plaque
 * (COL); the menu panel, option rows, progress bar and help text share its edges. Footer
 * text sits MARGIN in from the window sides, on one baseline above the lower fret band. */
#define COL (int)(620 * S)
#define MARGIN (int)(24 * S)
static void centred_spaced(const wchar_t *s_, int y, int h, HFONT f, int extra, COLORREF c) {
    HGDIOBJ o = SelectObject(memdc, f); SetTextCharacterExtra(memdc, extra); SIZE sz; GetTextExtentPoint32W(memdc, s_, (int)wcslen(s_), &sz);
    int x = (W_ - (sz.cx - extra)) / 2, ty = y + (h - sz.cy) / 2; SetBkMode(memdc, TRANSPARENT);
    SetTextColor(memdc, RGB(20, 2, 2)); TextOutW(memdc, x + (int)(2 * S), ty + (int)(2 * S), s_, (int)wcslen(s_));
    SetTextColor(memdc, c); TextOutW(memdc, x, ty, s_, (int)wcslen(s_)); SetTextCharacterExtra(memdc, 0); SelectObject(memdc, o);
}
static void render(void) {
    if (!px) return;
    if (bg) memcpy(px, bg, (size_t)W_ * H_ * 4);
    uint32_t gold = RGBX(222, 178, 84);
    int band = (int)(30 * S), cx = W_ / 2, colx = cx - COL / 2;
    fret_band(0, band, gold); fret_band(H_ - band, band, gold);
    int y = band + (int)(26 * S);
    draw_plaque(cx, y); y += plaque_h() + (int)(12 * S);
    HFONT small = font(L"Palatino Linotype", (int)(18 * S), FW_SEMIBOLD, 0);
    centred_spaced(L"SHAOLIN  NATIVE  RECOMP", y, (int)(24 * S), small, (int)(6 * S), RGB(232, 196, 110));
    y += (int)(24 * S) + (int)(14 * S);

    /* menu panel: black lacquer with a double gold rule, full column width */
    Row r[16]; nrows = rows(r);
    int longp = nrows > 4, tall = nrows > 9;   /* tall: the twelve-row Options page, kept clear of the help line */
    row_h = (int)((nrows > 11 ? 20 : nrows > 10 ? 22 : tall ? 26 : longp ? 30 : 40) * S);
    int pad = (int)(14 * S), ph = nrows * row_h + 2 * pad, py = y;
    blend_rect(colx, py, COL, ph, RGBX(16, 2, 2), 190);
    frame_rect(colx, py, COL, ph, gold, 200, 1);
    frame_rect(colx + (int)(4 * S), py + (int)(4 * S), COL - (int)(8 * S), ph - (int)(8 * S), gold, 90, 1);
    HFONT item = font(L"Palatino Linotype", (int)((tall ? 20 : longp ? 21 : 24) * S), FW_BOLD, 0);
    HFONT itemv = font(L"Palatino Linotype", (int)((tall ? 18 : longp ? 19 : 21) * S), FW_SEMIBOLD, 0);
    row_x0 = colx; row_x1 = colx + COL;
    int in0 = colx + (int)(12 * S), in1 = colx + COL - (int)(12 * S);          /* selection bar */
    int lab = colx + (int)(56 * S);                                             /* label column */
    int vw = (int)(240 * S), vx1 = colx + COL - (int)(56 * S), vx0 = vx1 - vw;   /* value column */
    for (int i = 0; i < nrows; i++) {
        int ry = py + pad + i * row_h; row_y[i] = ry; int on = i == sel && page != P_SETUP;
        if (on) {   /* selection: blue glow bar and the title screen's blue brackets */
            for (int j = 0; j < row_h - 4; j++) {
                int a = 120 - abs(j - (row_h - 4) / 2) * 120 / ((row_h - 4) / 2 + 1);
                blend_rect(in0, ry + 2 + j, in1 - in0, 1, RGBX(40, 90, 200), a);
            }
            RECT lb = {in0, ry, in0 + (int)(30 * S), ry + row_h}, rb = {in1 - (int)(30 * S), ry, in1, ry + row_h};
            text(L"[", lb, item, RGB(140, 190, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            text(L"]", rb, item, RGB(140, 190, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        COLORREF c = on ? RGB(255, 255, 255) : RGB(234, 208, 140);
        if (page == P_SETUP && busy) c = RGB(170, 150, 110);
        if (row_dim[i] && !on) c = RGB(176, 140, 96);   /* an achievement not earned yet */
        if (r[i].value) {
            RECT a = {lab, ry, vx0, ry + row_h}, b = {vx0, ry, vx1, ry + row_h};
            UINT vf = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
            if (folder_row(i)) { b.left = lab + (int)(170 * S); vf = DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS; }   /* a path: wider, shortened in the middle */
            text_shadowed(r[i].label, a, item, c, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            text_shadowed(r[i].value, b, itemv, on ? RGB(170, 210, 255) : RGB(240, 226, 190), vf);
            if (on && !folder_row(i) && (page != P_ACH || i == ACH_SHOWN)) {   /* arrows pinned to the value column's edges, so the text never moves */
                RECT al = {vx0, ry, vx0 + (int)(20 * S), ry + row_h}, ar = {vx1 - (int)(20 * S), ry, vx1, ry + row_h};
                text(L"◂", al, itemv, RGB(170, 210, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                text(L"▸", ar, itemv, RGB(170, 210, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        } else {
            RECT a = {colx, ry, colx + COL, ry + row_h};
            text_shadowed(r[i].label, a, item, c, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
    y = py + ph + (int)(12 * S);
    if (page == P_SETUP) {   /* progress bar, column width */
        int bh = (int)(14 * S);
        blend_rect(colx, y, COL, bh, RGBX(20, 2, 2), 220); frame_rect(colx - 2, y - 2, COL + 4, bh + 4, gold, 230, 1);
        int p = build_percent < 0 ? 0 : build_percent > 100 ? 100 : build_percent;
        for (int j = 0; j < bh; j++) blend_rect(colx, y + j, COL * p / 100, 1, mix(RGBX(250, 214, 120), RGBX(170, 110, 30), j * 256 / bh), 255);
        y += bh + (int)(12 * S);
    }
    HFONT note = font(L"Segoe UI", (int)(16 * S), FW_NORMAL, 0);
    int foot = H_ - band - (int)(30 * S), footh = (int)(24 * S);
    const wchar_t *h = status_text[0] ? status_text : help_for();
    if (h && foot - y > (int)(18 * S)) {
        RECT a = {colx, y, colx + COL, foot - (int)(6 * S)};
        text_shadowed(h, a, note, RGB(244, 226, 180), DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
    }
    RECT hint = {MARGIN, foot, W_ - MARGIN, foot + footh};
    text(page == P_IMPORT || page == P_SETUP ? L"Enter / Ⓐ  choose" : page == P_ACH ? L"↑↓ move    ←→ pop-ups    Esc / Ⓑ back" : L"↑↓ move    ←→ change    Enter / Ⓐ choose    Esc / Ⓑ back",
         hint, note, RGB(220, 180, 120), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    RECT ver = {MARGIN, foot, W_ - MARGIN, foot + footh};
    text(L"v" SH_VERSION L"  •  unofficial native port  •  your own disc required", ver, note, RGB(200, 150, 100), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DeleteObject(small); DeleteObject(item); DeleteObject(itemv); DeleteObject(note);
}
static void resize_buffers(int w, int h) {
    if (w < 64 || h < 64) return;
    if (dib) DeleteObject(dib); if (!memdc) memdc = CreateCompatibleDC(NULL);
    BITMAPINFO bi = {0}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    dib = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0); SelectObject(memdc, dib); W_ = w; H_ = h;
    S = h / 640.f; if (w / 1000.f < S) S = w / 1000.f;
    make_background();
}

/* ---- Input ------------------------------------------------------------------ */
static void key(int vk) {
    int n = nrows ? nrows : 1; unsigned before = notice_serial;
    if (page == P_ACH && vk == VK_DOWN && sel == ACH_SHOWN - 1 && ach_top + ACH_SHOWN < SH_A_COUNT) ach_top++;   /* scroll */
    else if (page == P_ACH && vk == VK_UP && sel == 0 && ach_top > 0) ach_top--;
    else if (page == P_ACH && vk == VK_UP && sel == 0) { ach_top = SH_A_COUNT - ACH_SHOWN; sel = n - 1; }   /* wrap to Back */
    else if (page == P_ACH && vk == VK_DOWN && sel == n - 1) { ach_top = 0; sel = 0; }
    else if (vk == VK_UP) sel = (sel + n - 1) % n; else if (vk == VK_DOWN) sel = (sel + 1) % n;
    else if (vk == VK_LEFT) change(-1); else if (vk == VK_RIGHT) change(1);
    else if (vk == VK_RETURN || vk == VK_SPACE) activate(); else if (vk == VK_ESCAPE || vk == VK_BACK) back();
    if (notice_serial == before) status_text[0] = 0;
    InvalidateRect(mainwindow, NULL, FALSE);
}
typedef struct { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } XS;
static DWORD (WINAPI *xinput_get)(DWORD, XS *);
static int connected_pads(void) { if (!xinput_get) return 0; XS s; int n = 0; for (DWORD i = 0; i < 4; i++) if (!xinput_get(i, &s)) n++; return n; }
static void pad_poll(void) {
    static WORD last; static DWORD next; if (!xinput_get) return;
    XS s; WORD b = 0;
    for (DWORD i = 0; i < 4; i++) if (!xinput_get(i, &s)) { b |= s.buttons; if (s.ly > 16000) b |= 1; if (s.ly < -16000) b |= 2; if (s.lx < -16000) b |= 4; if (s.lx > 16000) b |= 8; }
    WORD pressed = b & ~last; DWORD now = GetTickCount();
    if ((b & 15) && (b & 15) == (last & 15) && now >= next) { pressed |= b & 15; next = now + 110; } else if (pressed & 15) next = now + 380;
    last = b; if (GetForegroundWindow() != mainwindow) return;
    if (pressed & 1) key(VK_UP); if (pressed & 2) key(VK_DOWN); if (pressed & 4) key(VK_LEFT); if (pressed & 8) key(VK_RIGHT);
    if (pressed & 0x1000) key(VK_RETURN); if (pressed & 0x2000) key(VK_ESCAPE);
}
static void poll_work(void) {
    if (busy) {
        DWORD code = STILL_ACTIVE; GetExitCodeThread(worker, &code);
        wchar_t p[32768]; join(p, store, L"build-status.txt"); FILE *f = _wfopen(p, L"rb");
        if (f && busy == 2) { char t[600] = {0}; fread(t, 1, sizeof t - 1, f); char *g = strstr(t, "progress="); if (g) build_percent = atoi(g + 9);
            char *nl = strchr(t, '\n'); if (nl) *nl = 0; wchar_t w[600]; MultiByteToWideChar(CP_UTF8, 0, t, -1, w, 600); if (w[0]) notice(w); }
        if (f) fclose(f);
        if (busy == 3 && code == STILL_ACTIVE) { wchar_t m[200]; swprintf(m, 200, L"Moving your game: %d%% - keep this window open", build_percent < 0 ? 0 : build_percent); notice(m); }
        if (code != STILL_ACTIVE) {
            CloseHandle(worker); worker = NULL; LONG was = busy; busy = 0;
            if (was == 3) {
                if (code) { notice(L"The game could not be copied to the new folder (is the drive full, or a file in use?). It stays where it was."); page = P_INSTALL; sel = 3; }
                else { wcscpy(store, move_to); store_changed(); wchar_t m[600]; swprintf(m, 600, L"Your game is now in %ls.", store); notice(m); }
            }
            else if (was == 1) { if (code) { notice(L"The disc image could not be copied into the game folder. Is the drive full?"); page = P_IMPORT; } else start_setup(0); }
            else { refresh_install_state(); build_percent = code ? build_percent : 100;
                if (code || !installed) { if (!status_text[0] || !wcsstr(status_text, L"FAILED")) notice(L"Setup stopped. Choose Game installation > Open setup log to see why, then Rebuild game."); }
                else notice(L"Your native Shaolin is ready. Choose Continue, then Play."); }
        }
        InvalidateRect(mainwindow, NULL, FALSE);
    }
    if (game_process) { DWORD c; if (GetExitCodeProcess(game_process, &c) && c != STILL_ACTIVE) { CloseHandle(game_process); game_process = NULL; ShowWindow(mainwindow, SW_RESTORE); SetForegroundWindow(mainwindow); status_text[0] = 0;
        if (c != 0) { game_crashed = 1; page = P_INSTALL; sel = 5; wchar_t m[200]; swprintf(m, 200, L"Shaolin stopped unexpectedly (code 0x%08lX). Choose Report a problem to save a report for us.", (unsigned long)c); notice(m); }
        else {
            /* ONLINE on the game's main menu (sh_mainmenu.c) leaves this file and closes the game:
             * open the online rooms with the online settings, as the Online row does. */
            wchar_t rt[32768], req[32768]; runtime_dir(rt); join(req, rt, L"online-request");
            if (exists(req)) { DeleteFileW(req); play(1); }
        }
        InvalidateRect(mainwindow, NULL, FALSE); } }
}

/* ---- Automatic updates (GitHub releases) -----------------------------------------------------
 * At start a background thread asks GitHub for the latest release (User-Agent only, no personal
 * data). A newer one is downloaded to <store>\update, checked against the SHA-256 digest GitHub
 * lists for it, unpacked to a staging folder there and, once the launcher is idle (no setup, no
 * game, no dialog), swapped into the app folder: the running exe is renamed to
 * ShaolinRecomp.old.exe (deleted on the next start), the shipped folders and files are replaced,
 * and the new launcher starts with the same arguments plus --updated-from <old version>. Any
 * failure leaves the current install as it was. The store, saves and launcher.ini are never
 * touched. A development folder (.git or .gitignore next to the exe) is checked, never replaced.
 * Off: launcher.ini [options] auto_update=0, or --no-update.
 * On start, if local-build.json's build_id differs from tools\install_game.py's BUILD_ID, the
 * game is rebuilt (start_setup(1)), after the update check so an update doesn't rebuild twice.
 * Tests, no window; results go to <store>\update.log (or --log <file>):
 *   --check-update [--stage]                     latest version and URL; --stage also downloads,
 *                                                verifies and unpacks it (exit 0 current, 2 newer, 1 failed)
 *   --apply-update-from <zip> [--app-dir <dir>]  apply a local release zip (exit 0 applied, 3 not newer, 1 failed)
 * SHAOLIN_UPDATE_TEST_VERSION=<x.y.z> stands in for SH_VERSION in every comparison (tests). */
#include <stdarg.h>
#define UPD_REPO "Hotwire114/shaolin-recomp"
static const wchar_t *upd_items[] = {L"tools", L"source", L"recipe", L"licences", L"docs", L"README.md", L"LICENSE", L"Build-Launcher.ps1"};
#define UPD_NITEMS (int)(sizeof upd_items / sizeof *upd_items)
static wchar_t upd_log_path[32768], upd_root[32768];
static volatile LONG upd_state;       /* 0 off, 1 checking, 2 downloading, 3 staged, 4 nothing to do, 5 applying, 6 restarting */
static char upd_version[32];
static int upd_rebuild_pending, upd_old_left, upd_shown, upd_installed_at_start, upd_dev;
static DWORD upd_start_tick;
static int upd_argc; static wchar_t **upd_argv;

static void upd_log(const char *fmt, ...) {
    static int opened; if (!upd_log_path[0]) join(upd_log_path, store, L"update.log");
    FILE *f = _wfopen(upd_log_path, opened ? L"ab" : L"wb"); opened = 1; if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t); fprintf(f, "%02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a); fputs("\r\n", f); fclose(f);
}
static const char *upd_current(void) {
    static char v[32]; const wchar_t *e = _wgetenv(L"SHAOLIN_UPDATE_TEST_VERSION");
    if (e && *e) { WideCharToMultiByte(CP_UTF8, 0, e, -1, v, sizeof v, NULL, NULL); return v; }
    return SH_VERSION;
}
/* Numeric, part by part ("1.10.0" > "1.9.2"); a leading v and anything after the digits are ignored. */
static int upd_compare(const char *a, const char *b) {
    if (*a == 'v' || *a == 'V') a++; if (*b == 'v' || *b == 'V') b++;
    for (int i = 0; i < 4; i++) {
        unsigned long x = 0, y = 0;
        while (*a >= '0' && *a <= '9') x = x * 10 + (unsigned long)(*a++ - '0');
        while (*b >= '0' && *b <= '9') y = y * 10 + (unsigned long)(*b++ - '0');
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') a++; if (*b == '.') b++;
    }
    return 0;
}
static int upd_isdir(const wchar_t *p) { DWORD a = GetFileAttributesW(p); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
static void upd_remove(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p); if (a == INVALID_FILE_ATTRIBUTES) return;
    if (a & FILE_ATTRIBUTE_DIRECTORY) remove_tree(p); else { SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL); DeleteFileW(p); }
}
static char *upd_read(const wchar_t *p, size_t cap, size_t *len) {
    FILE *f = _wfopen(p, L"rb"); if (!f) return NULL; char *t = malloc(cap + 1); size_t n = t ? fread(t, 1, cap, f) : 0; fclose(f);
    if (t) t[n] = 0; if (len) *len = n; return t;
}
/* Minimal JSON scan: the string value of "key" between from and end; *at gets the key's position. */
static const char *upd_json_str(const char *from, const char *end, const char *key, char *out, size_t cap, const char **at) {
    char want[64]; snprintf(want, sizeof want, "\"%s\"", key); size_t wl = strlen(want);
    for (const char *p = strstr(from, want); p && p < end; p = strstr(p + 1, want)) {
        const char *q = p + wl; while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != ':') continue; q++; while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != '"') continue; q++;
        size_t n = 0; while (q[n] && q[n] != '"' && q[n] != '\\') n++;
        if (q[n] != '"' || n >= cap) continue;
        memcpy(out, q, n); out[n] = 0; if (at) *at = p; return q + n;
    }
    return NULL;
}
/* HTTPS GET with the updater's User-Agent. api: short timeouts and GitHub's JSON Accept header;
 * the body is returned in *buf. Otherwise it is written to the file out. */
static int upd_http(const char *url, int api, const wchar_t *out, char **buf, size_t *len) {
    wchar_t wurl[2048], host[256], pathq[2048]; MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 2048);
    URL_COMPONENTS u; memset(&u, 0, sizeof u); u.dwStructSize = sizeof u; u.lpszHostName = host; u.dwHostNameLength = 256; u.lpszUrlPath = pathq; u.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl, 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) return 0;
    int ok = 0; DWORD code = 0; HINTERNET s = WinHttpOpen(L"ShaolinRecomp-updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), c = NULL, r = NULL;
    if (!s) s = WinHttpOpen(L"ShaolinRecomp-updater", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (s) { if (api) WinHttpSetTimeouts(s, 5000, 5000, 5000, 8000); else WinHttpSetTimeouts(s, 10000, 10000, 15000, 60000); c = WinHttpConnect(s, host, u.nPort, 0); }
    if (c) r = WinHttpOpenRequest(c, L"GET", pathq, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (r && WinHttpSendRequest(r, api ? L"Accept: application/vnd.github+json\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS, api ? (DWORD)-1L : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, NULL)) {
        DWORD cl = sizeof code; WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &cl, WINHTTP_NO_HEADER_INDEX);
        if (code == 200 && buf) {
            size_t cap = 1 << 16, n = 0; char *b = malloc(cap + 1); DWORD got; ok = b != NULL;
            while (ok && WinHttpReadData(r, b + n, (DWORD)(cap - n), &got) && got) { n += got;
                if (n == cap) { char *g = cap < (4u << 20) ? realloc(b, cap * 2 + 1) : NULL; if (!g) ok = 0; else { b = g; cap *= 2; } } }
            if (ok) { b[n] = 0; *buf = b; if (len) *len = n; } else free(b);
        } else if (code == 200) {
            HANDLE f = CreateFileW(out, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (f != INVALID_HANDLE_VALUE) { static char chunk[1 << 16]; DWORD got, wrote; ok = 1;
                while (WinHttpReadData(r, chunk, sizeof chunk, &got)) { if (!got) break; if (!WriteFile(f, chunk, got, &wrote, NULL) || wrote != got) { ok = 0; break; } }
                CloseHandle(f); if (!ok) DeleteFileW(out); }
        }
    }
    if (!ok) upd_log("http: %s -> %s (status %lu, error %lu)", api ? "GitHub API" : "download", code ? "refused" : "no answer", (unsigned long)code, (unsigned long)GetLastError());
    if (r) WinHttpCloseHandle(r); if (c) WinHttpCloseHandle(c); if (s) WinHttpCloseHandle(s); return ok;
}
/* Latest release: 1 newer than this launcher, 0 not newer, -1 the check failed. */
static int upd_check(char *ver, size_t vcap, char *url, size_t ucap, char *digest, size_t dcap) {
    char *json = NULL; size_t n = 0; ver[0] = url[0] = digest[0] = 0;
    if (!upd_http("https://api.github.com/repos/" UPD_REPO "/releases/latest", 1, NULL, &json, &n)) { upd_log("check: GitHub could not be reached (offline or rate-limited)"); return -1; }
    const char *end = json + n, *at = NULL, *p = strstr(json, "\"assets\""), *e; int found = 0;
    if (!upd_json_str(json, end, "tag_name", ver, vcap, NULL)) { free(json); upd_log("check: the answer has no tag_name"); return -1; }
    while (p && (e = upd_json_str(p, end, "browser_download_url", url, ucap, &at))) {
        size_t k = strlen(url);
        if (k > 4 && !_stricmp(url + k - 4, ".zip")) { char d[100];
            if (upd_json_str(p, at, "digest", d, sizeof d, NULL) && !strncmp(d, "sha256:", 7) && strlen(d + 7) == 64 && dcap > 64) strcpy(digest, d + 7);
            found = 1; break; }
        p = e;
    }
    free(json);
    if (ver[0] == 'v' || ver[0] == 'V') memmove(ver, ver + 1, strlen(ver));
    if (!found) { url[0] = 0; upd_log("check: latest is %s, but it has no .zip asset", ver); return -1; }
    if (strncmp(url, "https://github.com/" UPD_REPO "/releases/download/", strlen("https://github.com/" UPD_REPO "/releases/download/"))) {
        upd_log("check: the asset URL is not this project's release download: %s", url); return -1; }
    int newer = upd_compare(ver, upd_current()) > 0;
    upd_log("check: current %s, latest %s, %s; zip %s; sha256 %s", upd_current(), ver, newer ? "NEWER" : "not newer", url, digest[0] ? digest : "(none listed)");
    return newer;
}
/* SH_VERSION of a staged release, read from its source\launcher.c. */
static int upd_staged_version(const wchar_t *root, char *out, size_t cap) {
    wchar_t p[32768]; join(p, root, L"source\\launcher.c"); char *t = upd_read(p, 1 << 20, NULL), *q; int ok = 0;
    if (t && (q = strstr(t, "#define SH_VERSION \""))) { q += 20; size_t n = 0; while (q[n] && q[n] != '"') n++; if (q[n] == '"' && n && n < cap) { memcpy(out, q, n); out[n] = 0; ok = 1; } }
    free(t); return ok;
}
/* Unpacks a release zip to <store>\update\staging and finds its root (the folder holding
 * ShaolinRecomp.exe, also when the zip wraps everything in one folder). */
static int upd_unpack(const wchar_t *zip, wchar_t *root) {
    wchar_t stage[32768], p[32768]; join(stage, store, L"update\\staging"); if (upd_isdir(stage)) remove_tree(stage); ensure(stage);
    char why[300]; if (!zip_extract(zip, stage, NULL, why, sizeof why)) { upd_log("unpack: %s", why); return 0; }
    wcscpy(root, stage); join(p, root, L"ShaolinRecomp.exe");
    if (!exists(p)) { WIN32_FIND_DATAW d; wchar_t pat[32768]; join(pat, stage, L"*"); HANDLE h = FindFirstFileW(pat, &d); int dirs = 0;
        if (h != INVALID_HANDLE_VALUE) { do if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(d.cFileName, L".") && wcscmp(d.cFileName, L"..")) { dirs++; join(root, stage, d.cFileName); } while (FindNextFileW(h, &d)); FindClose(h); }
        if (dirs != 1) wcscpy(root, stage); join(p, root, L"ShaolinRecomp.exe"); }
    char mz[2] = {0}; FILE *f = _wfopen(p, L"rb"); if (f) { fread(mz, 1, 2, f); fclose(f); }
    wchar_t a[32768], b[32768]; join(a, root, L"tools\\setup_game.py"); join(b, root, L"tools\\install_game.py");
    if (mz[0] != 'M' || mz[1] != 'Z' || !exists(a) || !exists(b)) { upd_log("unpack: the zip is not a Shaolin Recomp release (no ShaolinRecomp.exe or tools)"); return 0; }
    return 1;
}
static int upd_copy_tree(const wchar_t *src, const wchar_t *dst) {
    if (!CreateDirectoryW(dst, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return 0;
    WIN32_FIND_DATAW d; wchar_t pat[32768], s[32768], t[32768]; join(pat, src, L"*"); HANDLE h = FindFirstFileW(pat, &d); int ok = 1;
    if (h == INVALID_HANDLE_VALUE) return 1;
    do { if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue; join(s, src, d.cFileName); join(t, dst, d.cFileName);
        if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? upd_copy_tree(s, t) : CopyFileW(s, t, FALSE))) ok = 0; } while (ok && FindNextFileW(h, &d));
    FindClose(h); return ok;
}
/* Same volume: a rename. The store may be on another drive than the app: then a copy. */
static int upd_move(const wchar_t *src, const wchar_t *dst) {
    if (MoveFileExW(src, dst, MOVEFILE_COPY_ALLOWED)) return 1;
    return upd_isdir(src) && upd_copy_tree(src, dst);
}
static int upd_is_dev(const wchar_t *app) { wchar_t p[32768], q[32768]; join(p, app, L".git"); join(q, app, L".gitignore"); return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES || exists(q); }
/* Start of every run: delete *.old.exe left by an update, put back anything an interrupted
 * update set aside. Returns how many old exes could not be deleted yet (still running). */
static int upd_cleanup(const wchar_t *app) {
    wchar_t pat[32768], p[32768], a[32768]; int left = 0; WIN32_FIND_DATAW d; join(pat, app, L"*.old.exe"); HANDLE h = FindFirstFileW(pat, &d);
    if (h != INVALID_HANDLE_VALUE) { do { join(p, app, d.cFileName); SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
        if (DeleteFileW(p)) upd_log("cleanup: deleted %ls", d.cFileName); else left++; } while (FindNextFileW(h, &d)); FindClose(h); }
    for (int i = 0; i < UPD_NITEMS; i++) { join(a, app, upd_items[i]); swprintf(p, 32768, L"%ls.update-old", a);
        if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) continue;
        if (GetFileAttributesW(a) == INVALID_FILE_ATTRIBUTES) { MoveFileW(p, a); upd_log("cleanup: restored %ls from an interrupted update", upd_items[i]); }
        else { upd_remove(p); upd_log("cleanup: removed %ls.update-old", upd_items[i]); } }
    return left;
}
/* Swaps a staged release into app. All or nothing: on any failure everything is put back. */
static int upd_apply(const wchar_t *root, const wchar_t *app) {
    wchar_t s[32768], a[32768], b[32768], exe[32768], oldexe[32768]; int moved[UPD_NITEMS] = {0}, tried[UPD_NITEMS] = {0}, exe_moved = 0, exe_tried = 0, i;
    if (upd_is_dev(app)) { upd_log("apply: %ls is a development folder (.git/.gitignore); not replacing it", app); return 0; }
    join(a, app, L".update-probe"); HANDLE h = CreateFileW(a, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) { upd_log("apply: the app folder is not writable"); return 0; } CloseHandle(h);
    for (i = 0; i < UPD_NITEMS; i++) {          /* 1: set the old files aside (renames in the app folder) */
        join(s, root, upd_items[i]); join(a, app, upd_items[i]); swprintf(b, 32768, L"%ls.update-old", a);
        if (GetFileAttributesW(s) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(a) == INVALID_FILE_ATTRIBUTES) continue;
        upd_remove(b); if (!MoveFileW(a, b)) { upd_log("apply: %ls is in use (error %lu)", upd_items[i], (unsigned long)GetLastError()); goto undo; } moved[i] = 1;
    }
    join(exe, app, L"ShaolinRecomp.exe"); join(oldexe, app, L"ShaolinRecomp.old.exe");
    if (exists(oldexe)) { SetFileAttributesW(oldexe, FILE_ATTRIBUTE_NORMAL); if (!DeleteFileW(oldexe)) swprintf(oldexe, 32768, L"%ls\\ShaolinRecomp.%lu.old.exe", app, (unsigned long)GetTickCount()); }
    if (exists(exe)) { if (!MoveFileW(exe, oldexe)) { upd_log("apply: the launcher could not be renamed (error %lu)", (unsigned long)GetLastError()); goto undo; } exe_moved = 1; }
    for (i = 0; i < UPD_NITEMS; i++) {          /* 2: put the new ones in */
        join(s, root, upd_items[i]); join(a, app, upd_items[i]); if (GetFileAttributesW(s) == INVALID_FILE_ATTRIBUTES) continue;
        tried[i] = 1; if (!upd_move(s, a)) { upd_log("apply: %ls could not be put in place (error %lu)", upd_items[i], (unsigned long)GetLastError()); goto undo; }
    }
    join(s, root, L"ShaolinRecomp.exe"); exe_tried = 1;
    if (!upd_move(s, exe)) { upd_log("apply: the new launcher could not be put in place (error %lu)", (unsigned long)GetLastError()); goto undo; }
    for (i = 0; i < UPD_NITEMS; i++) if (moved[i]) { join(a, app, upd_items[i]); swprintf(b, 32768, L"%ls.update-old", a); upd_remove(b); }   /* 3: done */
    upd_log("apply: replaced the launcher and its files in %ls", app);
    return 1;
undo:
    for (i = 0; i < UPD_NITEMS; i++) { join(a, app, upd_items[i]); swprintf(b, 32768, L"%ls.update-old", a);
        if (tried[i] || moved[i]) upd_remove(a); if (moved[i]) MoveFileW(b, a); }
    if (exe_tried) DeleteFileW(exe);
    if (exe_moved) MoveFileW(oldexe, exe);
    upd_log("apply: undone; the current install is unchanged");
    return 0;
}
/* Appends one argument, quoted the way CommandLineToArgvW reads it back. */
static void upd_arg(wchar_t *cmd, size_t cap, const wchar_t *arg) {
    size_t n = wcslen(cmd); if (n + 4 + 2 * wcslen(arg) >= cap) return; wchar_t *o = cmd + n; *o++ = L' ';
    if (*arg && !wcspbrk(arg, L" \t\"")) { wcscpy(o, arg); return; }
    *o++ = L'"';
    for (const wchar_t *p = arg;; p++) { size_t bs = 0; while (*p == L'\\') { bs++; p++; }
        if (!*p) { while (bs--) { *o++ = L'\\'; *o++ = L'\\'; } break; }
        if (*p == L'"') { for (size_t k = 0; k < bs * 2 + 1; k++) *o++ = L'\\'; } else while (bs--) *o++ = L'\\';
        *o++ = *p; }
    *o++ = L'"'; *o = 0;
}
static void upd_command(wchar_t *cmd, size_t cap, const wchar_t *app, const char *from) {
    swprintf(cmd, cap, L"\"%ls\\ShaolinRecomp.exe\"", app);
    for (int i = 1; i < upd_argc; i++) {
        if (!wcscmp(upd_argv[i], L"--updated-from")) { i++; continue; }
        if (!wcscmp(upd_argv[i], L"--play") && upd_installed_at_start) continue;   /* the game was already started once */
        upd_arg(cmd, cap, upd_argv[i]);
    }
    wchar_t w[32]; MultiByteToWideChar(CP_UTF8, 0, from, -1, w, 32); upd_arg(cmd, cap, L"--updated-from"); upd_arg(cmd, cap, w);
}
static unsigned __stdcall upd_worker(void *arg) {
    (void)arg; char ver[32], url[1024], digest[80], staged[32];
    int newer = upd_check(ver, sizeof ver, url, sizeof url, digest, sizeof digest);
    if (newer == 1 && upd_dev) { upd_log("update: this is a development folder; not downloading"); newer = 0; }
    if (newer != 1) { InterlockedExchange(&upd_state, 4); return 0; }
    strcpy(upd_version, ver); InterlockedExchange(&upd_state, 2);
    wchar_t dir[32768], zip[32768]; join(dir, store, L"update"); ensure(dir); join(zip, dir, L"release.zip");
    char hex[65]; unsigned long long bytes = 0; int ok = upd_http(url, 0, zip, NULL, NULL);
    if (ok && digest[0] && !(file_sha256(zip, hex, &bytes) && !_stricmp(hex, digest))) { upd_log("update: the download failed its SHA-256 check"); ok = 0; }
    if (ok) ok = upd_unpack(zip, upd_root);
    if (ok && upd_staged_version(upd_root, staged, sizeof staged) && upd_compare(staged, upd_current()) <= 0) { upd_log("update: the release's launcher says %s, not newer; skipped", staged); ok = 0; }
    if (!ok) { remove_tree(dir); InterlockedExchange(&upd_state, 4); return 0; }
    upd_log("update: v%s downloaded and unpacked; applying when the launcher is idle", ver);
    InterlockedExchange(&upd_state, 3); return 0;
}
static int upd_needs_rebuild(void) {
    wchar_t p[32768]; char have[64] = "", want[64] = ""; size_t n = 0; char *t;
    join(p, store, L"local-build.json"); if ((t = upd_read(p, 1 << 16, &n))) { upd_json_str(t, t + n, "build_id", have, sizeof have, NULL); free(t); }
    join(p, appdir, L"tools\\install_game.py");
    if ((t = upd_read(p, 1 << 20, NULL))) { for (char *q = strstr(t, "BUILD_ID"); q; q = strstr(q + 1, "BUILD_ID")) {
            if (q != t && q[-1] != '\n') continue; char *v = q + 8; while (*v == ' ') v++; if (*v++ != '=') continue; while (*v == ' ') v++;
            char quote = *v++; if (quote != '\'' && quote != '"') continue; size_t k = 0; while (v[k] && v[k] != quote && v[k] != '\n') k++;
            if (v[k] == quote && k < sizeof want) { memcpy(want, v, k); want[k] = 0; } break; }
        free(t); }
    if (!have[0] || !want[0] || !strcmp(have, want)) return 0;
    upd_log("rebuild: the installed game is build %s, this version needs %s", have, want); return 1;
}
static void upd_rebuild(void) {
    upd_rebuild_pending = 0; start_setup(1); if (busy != 2) return;
    setup_status("Rebuilding your game for v" SH_VERSION ": this version changes the game.");
    notice(L"Rebuilding your game for v" SH_VERSION L": this version changes the game. This takes a few minutes.");
}
/* Startup hook (before the window): cleanup, and the headless test switches. -1: carry on. */
static int upd_cli(int argc, wchar_t **argv) {
    const wchar_t *from = NULL; wchar_t app[32768]; int check = 0, stage = 0; wcscpy(app, appdir);
    for (int i = 1; i < argc; i++) {
        if (!wcscmp(argv[i], L"--check-update")) check = 1; else if (!wcscmp(argv[i], L"--stage")) stage = 1;
        if (i + 1 >= argc) continue;
        if (!wcscmp(argv[i], L"--log")) GetFullPathNameW(argv[i + 1], 32768, upd_log_path, NULL);
        else if (!wcscmp(argv[i], L"--apply-update-from")) from = argv[i + 1];
        else if (!wcscmp(argv[i], L"--app-dir")) { GetFullPathNameW(argv[i + 1], 32768, app, NULL); size_t k = wcslen(app); while (k > 3 && app[k - 1] == L'\\') app[--k] = 0; }
    }
    wchar_t dir[32768]; join(dir, store, L"update");
    if (from) {
        wchar_t zip[32768], cmd[65536]; char staged[32]; GetFullPathNameW(from, 32768, zip, NULL);
        upd_log("apply-update-from %ls into %ls (current version %s)", zip, app, upd_current());
        upd_cleanup(app); if (upd_isdir(dir)) remove_tree(dir);
        if (!upd_unpack(zip, upd_root)) { remove_tree(dir); upd_log("result: FAILED (unpack)"); return 1; }
        if (!upd_staged_version(upd_root, staged, sizeof staged)) { remove_tree(dir); upd_log("result: FAILED (no SH_VERSION in source\\launcher.c)"); return 1; }
        if (upd_compare(staged, upd_current()) <= 0) { remove_tree(dir); upd_log("result: NOT NEWER (zip %s, current %s); nothing changed", staged, upd_current()); return 3; }
        int ok = upd_apply(upd_root, app); remove_tree(dir);
        if (ok) { upd_argc = argc; upd_argv = argv; upd_command(cmd, 65536, app, upd_current()); upd_log("result: APPLIED v%s; a launcher would now restart as: %ls", staged, cmd); }
        else upd_log("result: FAILED (apply)");
        return ok ? 0 : 1;
    }
    if (check) {
        char ver[32], url[1024], digest[80]; int newer = upd_check(ver, sizeof ver, url, sizeof url, digest, sizeof digest);
        if (newer >= 0) upd_log("latest: %s %s", ver, url);
        if (newer >= 0 && stage) {
            wchar_t zip[32768]; char hex[65] = "", staged[32] = "?"; unsigned long long bytes = 0; ensure(dir); join(zip, dir, L"release.zip");
            int ok = upd_http(url, 0, zip, NULL, NULL) && file_sha256(zip, hex, &bytes);
            upd_log("stage: download %s, %llu bytes, sha256 %s (%s)", ok ? "ok" : "FAILED", bytes, hex, !digest[0] ? "no digest listed" : !_stricmp(hex, digest) ? "matches" : "MISMATCH");
            if (ok && digest[0] && _stricmp(hex, digest)) ok = 0;
            if (ok) { ok = upd_unpack(zip, upd_root); if (ok) upd_staged_version(upd_root, staged, sizeof staged); upd_log("stage: unpack %s; its launcher is v%s", ok ? "ok" : "FAILED", staged); }
            remove_tree(dir); if (!ok) return 1;
        }
        return newer < 0 ? 1 : newer ? 2 : 0;
    }
    upd_old_left = upd_cleanup(appdir);
    return -1;
}
/* Startup hook (window shown): the rebuild check and the background update check. */
static void upd_begin(int argc, wchar_t **argv) {
    upd_argc = argc; upd_argv = argv; upd_installed_at_start = installed; upd_start_tick = GetTickCount(); upd_dev = upd_is_dev(appdir);
    wchar_t v[16], dir[32768]; int on = 1, updated = 0; GetPrivateProfileStringW(L"options", L"auto_update", L"", v, 16, ini);
    if (!v[0]) WritePrivateProfileStringW(L"options", L"auto_update", L"1", ini); else on = _wtoi(v) != 0;
    for (int i = 1; i < argc; i++) { if (!wcscmp(argv[i], L"--no-update")) on = 0; if (!wcscmp(argv[i], L"--updated-from")) updated = 1; }
    join(dir, store, L"update"); if (upd_isdir(dir)) remove_tree(dir);
    if (updated) { on = 0; notice(L"Updated to v" SH_VERSION L"."); }   /* never update twice in a row */
    if (!updated) upd_old_left = 0;
    upd_log("launcher v%s: auto update %s%s", SH_VERSION, on ? "on" : "off", upd_dev ? " (development folder: check only)" : "");
    if (installed && upd_needs_rebuild()) { if (on) upd_rebuild_pending = 1; else upd_rebuild(); }
    if (on) { upd_state = 1; uintptr_t t = _beginthreadex(NULL, 0, upd_worker, NULL, 0, NULL); if (t) CloseHandle((HANDLE)t); else upd_state = 4; }
}
/* Starts the new launcher off the UI thread: antivirus can hold a fresh exe's first start for many seconds. */
static wchar_t upd_cmd[65536]; static volatile LONG upd_launched;   /* 1 started, 2 failed */
static unsigned __stdcall upd_relaunch(void *arg) {
    (void)arg; STARTUPINFOW si = {0}; PROCESS_INFORMATION pi = {0}; si.cb = sizeof si;
    BOOL ok = CreateProcessW(NULL, upd_cmd, NULL, NULL, FALSE, 0, NULL, appdir, &si, &pi);
    if (ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); upd_log("update: restarted as %ls", upd_cmd); }
    else upd_log("update: installed, but the new launcher could not start (error %lu)", (unsigned long)GetLastError());
    InterlockedExchange(&upd_launched, ok ? 1 : 2); return 0;
}
/* Timer hook (every 500 ms). */
static void upd_poll(void) {
    if (upd_old_left && upd_old_left < 40) { upd_old_left++; if (!upd_cleanup(appdir)) upd_old_left = 0; }   /* the old launcher is still closing */
    LONG st = upd_state; wchar_t m[96], w[32]; MultiByteToWideChar(CP_UTF8, 0, upd_version, -1, w, 32);
    if (upd_rebuild_pending && !busy && !game_process && (st == 0 || st == 4 || ((st == 1 || st == 2) && GetTickCount() - upd_start_tick > 20000))) upd_rebuild();
    if (st == 2 && !upd_shown && !busy) { swprintf(m, 96, L"Updating to v%ls…", w); notice(m); upd_shown = 1; }
    if (st == 6) {   /* restarting */
        if (upd_launched == 1) DestroyWindow(mainwindow);
        else if (upd_launched == 2) { swprintf(m, 96, L"Updated to v%ls. Restart the launcher to use it.", w); notice(m); upd_state = 4; }
        return;
    }
    if (st != 3 || busy || game_process || !IsWindowEnabled(mainwindow)) return;
    upd_state = 5;
    swprintf(m, 96, L"Updating to v%ls…", w); notice(m); UpdateWindow(mainwindow);
    int ok = upd_apply(upd_root, appdir); wchar_t dir[32768]; join(dir, store, L"update"); remove_tree(dir);
    if (!ok) { status_text[0] = 0; InvalidateRect(mainwindow, NULL, FALSE); upd_state = 4; return; }   /* a pending rebuild starts on the next tick */
    upd_command(upd_cmd, 65536, appdir, SH_VERSION); upd_state = 6;
    uintptr_t t = _beginthreadex(NULL, 0, upd_relaunch, NULL, 0, NULL); if (t) CloseHandle((HANDLE)t); else upd_relaunch(NULL);
}

static LRESULT CALLBACK wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_SIZE: resize_buffers(LOWORD(lp), HIWORD(lp)); InvalidateRect(w, NULL, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(w, &ps); render(); BitBlt(dc, 0, 0, W_, H_, memdc, 0, 0, SRCCOPY); EndPaint(w, &ps); return 0; }
    case WM_KEYDOWN: key((int)wp); return 0;
    case WM_TIMER: if (wp == 1) pad_poll(); else { poll_work(); upd_poll(); } return 0;
    case WM_MOUSEMOVE: { int y = (short)HIWORD(lp), x = (short)LOWORD(lp); for (int i = 0; i < nrows; i++) if (x >= row_x0 && x < row_x1 && y >= row_y[i] && y < row_y[i] + row_h && sel != i && page != P_SETUP) { sel = i; InvalidateRect(w, NULL, FALSE); } return 0; }
    case WM_LBUTTONUP: case WM_RBUTTONUP: {
        int y = (short)HIWORD(lp), x = (short)LOWORD(lp);
        if (m == WM_RBUTTONUP) { back(); InvalidateRect(w, NULL, FALSE); return 0; }
        for (int i = 0; i < nrows; i++) if (x >= row_x0 && x < row_x1 && y >= row_y[i] && y < row_y[i] + row_h) {
            unsigned before = notice_serial; sel = i; Row r[16]; rows(r); if (r[i].value && !folder_row(i)) { int vx1 = row_x1 - (int)(56 * S), vx0 = vx1 - (int)(240 * S); change(x < (vx0 + vx1) / 2 ? -1 : 1); } else activate(); if (notice_serial == before) status_text[0] = 0; InvalidateRect(w, NULL, FALSE); }
        return 0; }
    case WM_MOUSEWHEEL: key(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? VK_UP : VK_DOWN); return 0;
    case WM_GETMINMAXINFO: { MINMAXINFO *mm = (MINMAXINFO *)lp; mm->ptMinTrackSize.x = 760; mm->ptMinTrackSize.y = 500; return 0; }
    case WM_CLOSE: if (busy == 3 && MessageBoxW(w, L"Your game is still being moved. Close anyway? It stays in its old folder.", APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        if (busy == 2 && MessageBoxW(w, L"Your game is still being built. Close anyway? The build continues next time.", APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) return 0; DestroyWindow(w); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

/* Report a problem: a ZIP (report_zip.h) with a picture of the launcher, the recent logs and
 * the settings, written to the game folder's reports\ and copied to the Desktop. */
static void report_problem(void) {
    wchar_t bmp[32768], out[32768]; join(bmp, store, L"report-launcher.bmp");
    render(); Image im = {(unsigned)W_, (unsigned)H_, px}; int have_pic = px && save_bmp(bmp, &im);
    char context[1024]; Row r[16]; (void)r;
    snprintf(context, sizeof context, "Launcher %s\r\nInstalled: %d  Disc present: %d  Last game exit was an error: %d\r\n"
             "Options: frame_rate=%d resolution=%d aspect=%d window=%d filter=%d aa=%d vsync=%d\r\nCheats: %d %d %d %d %d\r\n",
             SH_VERSION, installed, disc_present, game_crashed, opt_fps, opt_res, opt_aspect, opt_window, opt_filter, opt_aa, opt_vsync,
             cheat[0], cheat[1], cheat[2], cheat[3], 0);
    if (!rr_report_write(store, "launcher", have_pic ? bmp : NULL, "", context, out, 32768)) { DeleteFileW(bmp); notice(L"The report could not be written. Is the drive full?"); return; }
    DeleteFileW(bmp);
    wchar_t desk[MAX_PATH], copy[32768]; const wchar_t *shown = out;
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, desk))) {
        join(copy, desk, PathFindFileNameW(out)); if (CopyFileW(out, copy, FALSE)) shown = copy; }
    wchar_t args[33000]; swprintf(args, 33000, L"/select,\"%ls\"", shown); ShellExecuteW(NULL, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL);
    wchar_t m[600]; swprintf(m, 600, L"Report saved: %ls. Attach it to your bug report.", PathFindFileNameW(shown)); notice(m);
}
static int render_preview(int pg, const wchar_t *out) {
    page = pg; sel = _wtoi(_wgetenv(L"SH_PREVIEW_SEL") ? _wgetenv(L"SH_PREVIEW_SEL") : L"0"); installed = 1; resize_buffers(1000, 640);
    if (pg == P_ACH) ach_load();
    if (pg == P_SETUP) { busy = 2; build_percent = 42; notice(L"Building your native game: 42% - keep this window open"); }
    render(); Image im = {(unsigned)W_, (unsigned)H_, px}; return save_bmp(out, &im) ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show) {
    (void)prev; (void)cmdline;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    GetModuleFileNameW(NULL, appdir, 32768); PathRemoveFileSpecW(appdir);
    int argc; wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    wchar_t local[MAX_PATH]; SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, local); join(default_store, local, L"ShaolinRecomp");
    wcscpy(store, default_store);
    { wchar_t chosen[32768]; if (read_folder_choice(chosen)) { wcscpy(store, chosen); store_missing = !is_dir(store); } }   /* Install folder / Game folder */
    for (int i = 1; i < argc - 1; i++) if (!wcscmp(argv[i], L"--data-root")) { wcscpy(store, argv[i + 1]); store_missing = 0; }
    if (!store_missing) ensure(store); join(ini, store, L"launcher.ini"); load_settings(); refresh_install_state(); load_logo();
    { int r = upd_cli(argc, argv); if (r >= 0) return r; }   /* automatic updates: cleanup, headless test switches */
    /* --test-move <from> <to> [copy]: the Game folder move without a window (tests). */
    for (int i = 1; i < argc - 2; i++) if (!wcscmp(argv[i], L"--test-move")) {
        move_test = 1; wcscpy(move_from, argv[i + 1]); wcscpy(move_to, argv[i + 2]); move_created = !is_dir(move_to); ensure(move_to);
        unsigned r = move_worker(i + 3 < argc && !wcscmp(argv[i + 3], L"copy") ? (void *)1 : NULL);
        FILE *f = _wfopen(L"test-move.txt", L"wb"); if (f) { fprintf(f, "result=%u percent=%d\n", r, build_percent); fclose(f); } return (int)r;
    }
    for (int i = 1; i < argc - 2; i++) if (!wcscmp(argv[i], L"--render-preview")) return render_preview(_wtoi(argv[i + 1]), argv[i + 2]);
    page = installed ? P_MAIN : P_IMPORT;
    if (store_missing) { wchar_t m[600]; swprintf(m, 600, L"Your game folder %ls can't be found. Connect its drive and restart, or choose Install folder.", store); notice(m); }
    if (!installed && disc_present) { page = P_INSTALL; notice(L"Your disc is installed but the native game isn't built yet: choose Rebuild game."); }
    HMODULE xi = LoadLibraryW(L"xinput1_4.dll"); if (!xi) xi = LoadLibraryW(L"xinput9_1_0.dll");
    if (xi) xinput_get = (DWORD (WINAPI *)(DWORD, XS *))(void *)GetProcAddress(xi, "XInputGetState");
    WNDCLASSW wc = {0}; wc.lpfnWndProc = wndproc; wc.hInstance = inst; wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.lpszClassName = L"ShaolinRecompLauncher";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)); RegisterClassW(&wc);
    UINT dpi = GetDpiForSystem(); int w = MulDiv(1000, dpi, 96), h = MulDiv(640, dpi, 96);
    RECT rc = {0, 0, w, h}; AdjustWindowRectExForDpi(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    mainwindow = CreateWindowW(wc.lpszClassName, APP_TITLE, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, inst, NULL);
    BOOL dark = TRUE; DwmSetWindowAttribute(mainwindow, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    COLORREF cap = RGB(60, 8, 6); DwmSetWindowAttribute(mainwindow, 35 /* DWMWA_CAPTION_COLOR */, &cap, sizeof cap);
    ShowWindow(mainwindow, show); SetTimer(mainwindow, 1, 30, NULL); SetTimer(mainwindow, 2, 500, NULL);
    upd_begin(argc, argv);   /* rebuild after an update, background update check */
    /* --play: start the game straight away (tests, desktop shortcuts). */
    for (int i = 1; i < argc; i++) if (!wcscmp(argv[i], L"--play") && installed) play(0);
    /* --setup: run first-time setup for a folder that already holds the disc image (tests). */
    for (int i = 1; i < argc; i++) if (!wcscmp(argv[i], L"--setup") && disc_present && !installed) start_setup(0);
    MSG msg; while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
