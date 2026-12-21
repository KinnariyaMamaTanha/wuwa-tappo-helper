/* Console diagnostic. Default is strictly read-only. */
#include "engine.h"
#include <stdio.h>

static bool wait_step(Status status, unsigned ms) {
    (void)status;
    if (ms) Sleep(ms);
    return true;
}

int main(int argc, char **argv) {
    bool once = argc == 2 && !strcmp(argv[1], "--once");
    bool check_f9 = argc == 2 && !strcmp(argv[1], "--f9-check");
    if (argc > 1 && !once && !check_f9) return 2;
    HANDLE lock = CreateMutexW(NULL, FALSE, L"Local\\TappoHelperSingle");
    if (!lock || GetLastError() == ERROR_ALREADY_EXISTS) return 3;
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED))) return 4;
    Reader r = {0};
    History h = {0};
    if (!open_reader(&r)) return 5;
    const char *names[] = {"missing", "unreadable", "low", "waiting", "busy", "available",
                           "submitted", "verified", "uncertain", "invoke-error", "paused",
                           "hidden-wait", "restore-failed"};
    Result result = cycle(&r, &h, !once, once || check_f9, wait_step);
    printf("Used F9 mask: %s\n", result.hidden ? "yes" : "no");
    printf("mode=%s status=%s before=%d after=%d buttons=%d hr=%08lx next=%u\n",
           once ? "once" : "inspect", names[result.status], result.before, result.after,
           result.buttons, result.hr, result.delay);
    close_reader(&r);
    CoUninitialize();
    CloseHandle(lock);
    return result.status == INVOKE_ERROR || result.status == UNCERTAIN ||
           result.status == MISSING || result.status == UNREADABLE ||
           result.status == HIDDEN_WAIT || result.status == RESTORE_FAILED;
}
