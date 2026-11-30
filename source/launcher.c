/* Shaolin Recomp launcher. LGPL-2.1-or-later. Original author code.
 * No original or translated game code is linked into this binary. The look (temple red, gold
 * fret bands, stone plaque) is drawn by code below; the project logo (logo.png, resource 2) is
 * the only picture. The native game is a private build made on the player's PC from their disc.
 *
 * Pages: Find your game (until a disc validates) -> setup progress -> Main (Play, Options,
 * Game installation, Quit). Keyboard, mouse and XInput controllers all drive it.
 *
 * Switches: --render-preview <page> <out.bmp>  draws one page to a file and exits (tests);
 *           --data-root <dir>                    another game folder;
 *           --play                               start the game at once;
 *           --setup                              first-time setup for a folder holding the disc (tests). */
#define COBJMACROS
#define _WIN32_WINNT 0x0A00
#define WINVER 0x0A00
#include "disc_reader.h"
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

#define SH_VERSION "1.0.0"
#define APP_TITLE L"Way of the Fist — Shaolin native recomp"
#define EXE_HASH "00f84ef128796f4e6d518112ebb43ab60fefdeaadccf6dfc8d1167c4d77f249b"

/* ---- State --------------------------------------------------------------- */
static wchar_t appdir[32768], store[32768], ini[32768];
static HWND mainwindow;
enum { P_IMPORT, P_SETUP, P_MAIN, P_OPTIONS, P_INSTALL, P_CHEATS, P_CONTROLS, P_COUNT };
static int page, sel, installed, disc_present;
static volatile LONG busy;          /* 1 copying the disc, 2 setup/build running */
static HANDLE worker, game_process;
static int build_percent = -1;
static wchar_t status_text[512] = L"";
static DWORD status_tick;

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
static int opt_mouse = 1;       /* mouse in the game's menus */
static int opt_keys = 0;        /* keyboard: 0 PC layout, 1 classic (runtime default), 2 custom (keybinds.ini left alone) */
static const wchar_t *keys_names[] = {L"PC (WASD)", L"Classic (arrows)", L"Custom"};
/* Cheats (launcher.ini [cheats]); the game reads SHAOLIN_CHEATS (shaolin_pc.c). */
enum { CH_VITALITY, CH_ENDURANCE, CH_MONEY, CH_STATS, CH_COUNT };
static int cheat[CH_COUNT];
static const wchar_t *cheat_keys[CH_COUNT] = {L"unlimited_vitality", L"unlimited_endurance", L"max_money", L"max_stats"};
static const wchar_t *cheat_names[CH_COUNT] = {L"Unlimited vitality", L"Unlimited endurance", L"Max money", L"Max level and stats"};
static const char *cheat_tokens[CH_COUNT] = {"vitality", "endurance", "money", "stats"};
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

static void join(wchar_t *d, const wchar_t *a, const wchar_t *b) { swprintf(d, 32768, L"%ls\\%ls", a, b); }
static int exists(const wchar_t *p) { DWORD a = GetFileAttributesW(p); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static void ensure(const wchar_t *p) { SHCreateDirectoryExW(NULL, p, NULL); }
static void notice(const wchar_t *t) { wcsncpy(status_text, t, 511); status_text[511] = 0; status_tick = GetTickCount() | 1; if (mainwindow) InvalidateRect(mainwindow, NULL, FALSE); }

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
    opt_mouse = GetPrivateProfileIntW(L"options", L"mouse", 1, ini) ? 1 : 0;
    opt_keys = GetPrivateProfileIntW(L"options", L"keyboard", 0, ini) % 3;
    for (int i = 0; i < CH_COUNT; i++) cheat[i] = GetPrivateProfileIntW(L"cheats", cheat_keys[i], 0, ini) ? 1 : 0;
}
static void save_settings(void) {
    wchar_t v[16];
#define W_(k, x) swprintf(v, 16, L"%d", x); WritePrivateProfileStringW(L"options", k, v, ini);
    W_(L"frame_rate", opt_fps) W_(L"resolution", opt_res) W_(L"window", opt_window)
    W_(L"filter", opt_filter) W_(L"antialiasing", opt_aa) W_(L"vsync", opt_vsync) W_(L"aspect", opt_aspect) W_(L"fast_loading", opt_fast_loading)
    W_(L"hud_upscale", opt_hud) W_(L"smooth_shadows", opt_shadow)
    W_(L"mouse", opt_mouse) W_(L"keyboard", opt_keys)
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
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(p); else { SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL); DeleteFileW(p); } } while (FindNextFileW(h, &d)); FindClose(h); }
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
    fputs("[game]\nname=\"Shaolin\"\nid=\"SLES-01658\"\nplayers=2\nexe=", f); toml_path(f, exe); fputs("\ndisc=", f); toml_path(f, cue);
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
    if (opt_fps != 1) fputs("[timing]\nguest_cycle_scale=5\nguest_cycle_scale_gated=true\n", f);
    /* Widescreen pieces are inert at 4:3; the culling key must match the build's. Gameplay
     * frames (widened) are those of the battle (module ID 4) and field (9) modules resident
     * at 0x801A13D8; title, menus, loading cards and movies stay 4:3. gte_game_mode: without
     * it the runtime's 2D-scene check (no polygons past the 4:3 edge yet) kept the field at
     * 4:3 pillarboxed; with it, 3D gameplay frames are always presented wide. */
    fputs("[widescreen]\nauto_ui_squash=true\nhud_sprt_squash=true\ngte_game_mode=true\n"
          "gameplay_state_addr=\"0x801A13D8\"\ngameplay_state_values=[\"0x4\",\"0x9\"]\n"
          "[widescreen.cull]\nauto_screen_x=true\n", f);
    /* Controllers: player 1 takes the first one connected (the game adds the keyboard on top,
     * shaolin_pc's pad hook), player 2 the second. With none, player 1 is the keyboard. */
    { const int pads = connected_pads();
      if (pads) fprintf(f, "[controller]\np1_device=\"gamepad\"\n%s", pads > 1 ? "p2_device=\"gamepad\"\n" : ""); }
    fclose(f);
    /* Window mode lives in the runtime's own settings.toml ([video] fullscreen 0/1/2). */
    join(settings, runtime, L"settings.toml");
    f = _wfopen(settings, L"wb"); if (f) { fprintf(f, "[video]\nfullscreen = %d\n", opt_window); fclose(f); }
    write_keybinds(runtime, 0);
    return 1;
}
static void play(void) {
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
    SetEnvironmentVariableW(L"SHAOLIN_MOUSE", opt_mouse ? L"1" : L"0");
    wchar_t asp[16]; MultiByteToWideChar(CP_UTF8, 0, aspect_values[opt_aspect], -1, asp, 16); SetEnvironmentVariableW(L"SHAOLIN_ASPECT", asp);
    char ch[128] = ""; for (int i = 0; i < CH_COUNT; i++) if (cheat[i]) { if (ch[0]) strcat(ch, ","); strcat(ch, cheat_tokens[i]); }
    wchar_t wch[128]; MultiByteToWideChar(CP_UTF8, 0, ch, -1, wch, 128); SetEnvironmentVariableW(L"SHAOLIN_CHEATS", ch[0] ? wch : NULL);
    swprintf(cmd, 65536, L"\"%ls\" --game \"%ls\"", exe, cfg);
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

/* ---- Rows ------------------------------------------------------------------ */
typedef struct { const wchar_t *label; const wchar_t *value; } Row;
static int rows(Row *r) {
    int n = 0;
    switch (page) {
    case P_IMPORT: r[n++] = (Row){L"Find your game (.bin)", NULL}; r[n++] = (Row){L"Quit", NULL}; break;
    case P_SETUP: r[n++] = (Row){busy ? L"Please wait" : L"Continue", NULL}; break;
    case P_MAIN: r[n++] = (Row){L"Play", NULL}; r[n++] = (Row){L"Options", NULL};
        r[n++] = (Row){L"Controls", NULL}; r[n++] = (Row){L"Cheats", NULL};
        r[n++] = (Row){L"Game installation", NULL}; r[n++] = (Row){L"Quit", NULL}; break;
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
        r[n++] = (Row){L"Shadows", opt_shadow ? L"Smooth" : L"Original"};
        r[n++] = (Row){L"V-Sync", opt_vsync ? L"On" : L"Off"};
        r[n++] = (Row){L"Fast loading", opt_fast_loading ? L"On" : L"Off"}; r[n++] = (Row){L"Back", NULL}; break;
    case P_INSTALL:
        r[n++] = (Row){L"Rebuild game", NULL}; r[n++] = (Row){L"Change game disc", NULL}; r[n++] = (Row){L"Open game folder", NULL};
        r[n++] = (Row){L"Open setup log", NULL}; r[n++] = (Row){L"Report a problem", NULL}; r[n++] = (Row){L"Back", NULL}; break;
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
        case 7: return opt_shadow ? L"Shadows get smooth, rounded edges at your resolution, in the story and in fights."
                                  : L"The PlayStation's own blocky shadow edges.";
        case 8: return L"Matches frames to your display to stop tearing.";
        case 9: return L"Loads finish about 3x sooner. Fights, movies and music still play at normal speed.";
    }
    if (page == P_CONTROLS) switch (sel) {
        case 0: return opt_keys == 0 ? L"WASD move, K/Enter X, L O, J Square, I/Backspace Triangle, U O Y P shoulders, Esc Start."
             : opt_keys == 1 ? L"Arrows move, X X, S O, Z Square, A Triangle, Q W E R shoulders, Enter Start."
             : L"Your own keys from keybinds.ini (Edit keyboard keys). The launcher leaves them alone.";
        case 1: return L"Opens keybinds.ini in Notepad and switches the layout to Custom.";
        case 2: return L"Wheel moves through menus, left click chooses, right click goes back. Off during fights.";
    }
    if (page == P_IMPORT) return L"Pick the .bin (or .cue) of your own Shaolin disc (Europe, SLES-01658). Nothing is downloaded from the game.";
    if (page == P_INSTALL) switch (sel) {
        case 0: return L"Compiles your native game again from your installed disc.";
        case 1: return L"Choose a different disc image of Shaolin.";
        case 4: return L"Saves a ZIP to your Desktop with the launcher's picture, recent logs and your settings (no game data), to attach to a bug report.";
    }
    if (page == P_CHEATS) switch (sel) {
        case 0: return L"Story: your vitality stays full.";
        case 1: return L"Story: your endurance never runs down.";
        case 2: return L"Story: your purse holds the game's maximum, 9,999 copper.";
        case 3: return L"Story: level 99 with maximum might, defense, vitality and endurance.";
    }
    return NULL;
}
static void change(int dir) {
    if (page == P_CHEATS) { if (sel < CH_COUNT) { cheat[sel] = !cheat[sel]; save_settings(); } (void)dir; return; }
    if (page == P_CONTROLS) {
        if (sel == 0) { opt_keys = (opt_keys + (dir > 0 ? 1 : 2)) % 3; save_settings(); }
        else if (sel == 2) { opt_mouse = !opt_mouse; save_settings(); }
        return;
    }
    if (page != P_OPTIONS) return;
    int *v[] = {&opt_fps, &opt_res, &opt_aspect, &opt_window, &opt_filter, &opt_aa, &opt_hud, &opt_shadow, &opt_vsync, &opt_fast_loading}; int m[] = {2, 5, 3, 3, 3, 3, 2, 2, 2, 2};
    if (sel < 10) { *v[sel] = (*v[sel] + (dir > 0 ? 1 : m[sel] - 1)) % m[sel]; save_settings(); }
}
static void back(void) {
    if (page == P_OPTIONS || page == P_INSTALL || page == P_CHEATS || page == P_CONTROLS) {
        sel = page == P_OPTIONS ? 1 : page == P_CONTROLS ? 2 : page == P_CHEATS ? 3 : 4; page = P_MAIN;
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
    case P_IMPORT: if (sel == 0) find_game(); else PostQuitMessage(0); break;
    case P_SETUP: if (!busy) { refresh_install_state(); page = installed ? P_MAIN : P_IMPORT; sel = 0; } break;
    case P_MAIN:
        if (sel == 0) play(); else if (sel == 1) { page = P_OPTIONS; sel = 0; }
        else if (sel == 2) { page = P_CONTROLS; sel = 0; } else if (sel == 3) { page = P_CHEATS; sel = 0; }
        else if (sel == 4) { page = P_INSTALL; sel = 0; } else PostQuitMessage(0); break;
    case P_CONTROLS: if (sel == 3) back(); else if (sel == 1) edit_keys(); else change(1); break;
    case P_CHEATS: if (sel == CH_COUNT) back(); else change(1); break;
    case P_OPTIONS: if (sel == 10) back(); else change(1); break;
    case P_INSTALL:
        if (sel == 0) start_setup(1);
        else if (sel == 1) find_game();
        else if (sel == 2) ShellExecuteW(NULL, L"open", store, NULL, NULL, SW_SHOWNORMAL);
        else if (sel == 3) { wchar_t p[32768]; join(p, store, L"build.log"); if (!exists(p)) join(p, store, L"setup.log"); ShellExecuteW(NULL, L"open", p, NULL, NULL, SW_SHOWNORMAL); }
        else if (sel == 4) report_problem();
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
static int plaque_h(void) { return (int)((page == P_OPTIONS || page == P_INSTALL || page == P_CHEATS || page == P_MAIN ? 132 : 170) * S); }   /* long pages: a shorter plaque leaves room for the help line */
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
    int longp = nrows > 4, tall = nrows > 9;   /* tall: the eleven-row Options page, kept clear of the help line */
    row_h = (int)((nrows > 10 ? 22 : tall ? 26 : longp ? 30 : 40) * S);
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
        if (r[i].value) {
            RECT a = {lab, ry, vx0, ry + row_h}, b = {vx0, ry, vx1, ry + row_h};
            text_shadowed(r[i].label, a, item, c, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            text_shadowed(r[i].value, b, itemv, on ? RGB(170, 210, 255) : RGB(240, 226, 190), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (on) {   /* arrows pinned to the value column's edges, so the text never moves */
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
    text(page == P_IMPORT || page == P_SETUP ? L"Enter / Ⓐ  choose" : L"↑↓ move    ←→ change    Enter / Ⓐ choose    Esc / Ⓑ back",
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
    int n = nrows ? nrows : 1;
    if (vk == VK_UP) sel = (sel + n - 1) % n; else if (vk == VK_DOWN) sel = (sel + 1) % n;
    else if (vk == VK_LEFT) change(-1); else if (vk == VK_RIGHT) change(1);
    else if (vk == VK_RETURN || vk == VK_SPACE) activate(); else if (vk == VK_ESCAPE || vk == VK_BACK) back();
    status_text[0] = 0; InvalidateRect(mainwindow, NULL, FALSE);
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
        if (code != STILL_ACTIVE) {
            CloseHandle(worker); worker = NULL; LONG was = busy; busy = 0;
            if (was == 1) { if (code) { notice(L"The disc image could not be copied into the game folder. Is the drive full?"); page = P_IMPORT; } else start_setup(0); }
            else { refresh_install_state(); build_percent = code ? build_percent : 100;
                if (code || !installed) { if (!status_text[0] || !wcsstr(status_text, L"FAILED")) notice(L"Setup stopped. Choose Game installation > Open setup log to see why, then Rebuild game."); }
                else notice(L"Your native Shaolin is ready. Choose Continue, then Play."); }
        }
        InvalidateRect(mainwindow, NULL, FALSE);
    }
    if (game_process) { DWORD c; if (GetExitCodeProcess(game_process, &c) && c != STILL_ACTIVE) { CloseHandle(game_process); game_process = NULL; ShowWindow(mainwindow, SW_RESTORE); SetForegroundWindow(mainwindow); status_text[0] = 0;
        if (c != 0) { game_crashed = 1; page = P_INSTALL; sel = 4; wchar_t m[200]; swprintf(m, 200, L"Shaolin stopped unexpectedly (code 0x%08lX). Choose Report a problem to save a report for us.", (unsigned long)c); notice(m); }
        InvalidateRect(mainwindow, NULL, FALSE); } }
}
static LRESULT CALLBACK wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_SIZE: resize_buffers(LOWORD(lp), HIWORD(lp)); InvalidateRect(w, NULL, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(w, &ps); render(); BitBlt(dc, 0, 0, W_, H_, memdc, 0, 0, SRCCOPY); EndPaint(w, &ps); return 0; }
    case WM_KEYDOWN: key((int)wp); return 0;
    case WM_TIMER: if (wp == 1) pad_poll(); else poll_work(); return 0;
    case WM_MOUSEMOVE: { int y = (short)HIWORD(lp), x = (short)LOWORD(lp); for (int i = 0; i < nrows; i++) if (x >= row_x0 && x < row_x1 && y >= row_y[i] && y < row_y[i] + row_h && sel != i && page != P_SETUP) { sel = i; InvalidateRect(w, NULL, FALSE); } return 0; }
    case WM_LBUTTONUP: case WM_RBUTTONUP: {
        int y = (short)HIWORD(lp), x = (short)LOWORD(lp);
        if (m == WM_RBUTTONUP) { back(); InvalidateRect(w, NULL, FALSE); return 0; }
        for (int i = 0; i < nrows; i++) if (x >= row_x0 && x < row_x1 && y >= row_y[i] && y < row_y[i] + row_h) {
            sel = i; Row r[16]; rows(r); if (r[i].value) { int vx1 = row_x1 - (int)(56 * S), vx0 = vx1 - (int)(240 * S); change(x < (vx0 + vx1) / 2 ? -1 : 1); } else activate(); status_text[0] = 0; InvalidateRect(w, NULL, FALSE); }
        return 0; }
    case WM_MOUSEWHEEL: key(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? VK_UP : VK_DOWN); return 0;
    case WM_GETMINMAXINFO: { MINMAXINFO *mm = (MINMAXINFO *)lp; mm->ptMinTrackSize.x = 760; mm->ptMinTrackSize.y = 500; return 0; }
    case WM_CLOSE: if (busy == 2 && MessageBoxW(w, L"Your game is still being built. Close anyway? The build continues next time.", APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) return 0; DestroyWindow(w); return 0;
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
    if (pg == P_SETUP) { busy = 2; build_percent = 42; notice(L"Building your native game: 42% - keep this window open"); }
    render(); Image im = {(unsigned)W_, (unsigned)H_, px}; return save_bmp(out, &im) ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show) {
    (void)prev; (void)cmdline;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    GetModuleFileNameW(NULL, appdir, 32768); PathRemoveFileSpecW(appdir);
    int argc; wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    wchar_t local[MAX_PATH]; SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, local); join(store, local, L"ShaolinRecomp");
    for (int i = 1; i < argc - 1; i++) if (!wcscmp(argv[i], L"--data-root")) wcscpy(store, argv[i + 1]);
    ensure(store); join(ini, store, L"launcher.ini"); load_settings(); refresh_install_state(); load_logo();
    for (int i = 1; i < argc - 2; i++) if (!wcscmp(argv[i], L"--render-preview")) return render_preview(_wtoi(argv[i + 1]), argv[i + 2]);
    page = installed ? P_MAIN : P_IMPORT;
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
    /* --play: start the game straight away (tests, desktop shortcuts). */
    for (int i = 1; i < argc; i++) if (!wcscmp(argv[i], L"--play") && installed) play();
    /* --setup: run first-time setup for a folder that already holds the disc image (tests). */
    for (int i = 1; i < argc; i++) if (!wcscmp(argv[i], L"--setup") && disc_present && !installed) start_setup(0);
    MSG msg; while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
