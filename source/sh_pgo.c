/* Shaolin Recomp: speed-profile training build only (SH_PGO_GENERATE). LGPL-2.1-or-later.
 * Original author code. The instrumented game writes its execution counts every 15 seconds
 * (LLVM_PROFILE_FILE), so a training run can be ended at any point without losing them. */
#include <windows.h>
int __llvm_profile_write_file(void);
static DWORD WINAPI writer(LPVOID unused) {
    (void)unused;
    for (;;) { Sleep(15000); __llvm_profile_write_file(); }
    return 0;
}
__attribute__((constructor)) static void sh_pgo_start(void) {
    HANDLE t = CreateThread(NULL, 0, writer, NULL, 0, NULL);
    if (t) CloseHandle(t);
}
