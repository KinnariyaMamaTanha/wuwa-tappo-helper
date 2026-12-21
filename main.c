#include "engine.h"
#include <shellapi.h>
#include <strsafe.h>

#define NAME L"Tappo 宝箱助手"
enum { TRAY = WM_APP + 1, REPORT, FATAL_ERROR, MENU_PAUSE = 10, MENU_SCAN, MENU_EXIT, MENU_F9 };
static HWND owner;
static HANDLE wake;
static LONG paused, stopping, allow_f9;
static UINT taskbar_created;
static NOTIFYICONDATAW icon;
static wchar_t line[100] = L"正在检查桌宠";
static unsigned total;
static bool inspect_only;
static const wchar_t *const descriptions[] = {
    L"等待桌宠窗口", L"未读到桌宠计数", L"计数不足 1000", L"等待宝箱刷新",
    L"等待动画结束", L"发现宝箱", L"正在核对领取结果", L"已确认领取",
    L"领取结果未确认", L"按钮调用失败", L"已暂停",
    L"等待 F9 或桌宠界面可用", L"请检查 F9 显隐状态"
};

static bool flag(LONG *p) { return InterlockedCompareExchange(p, 0, 0) != 0; }

static bool control(Status state, unsigned ms) {
    if (state == HIDDEN_WAIT && !flag(&allow_f9)) return false;
    if (flag(&stopping) || flag(&paused)) return false;
    if (state == SUBMITTED) PostMessageW(owner, REPORT, SUBMITTED, 0);
    /* A manual scan must not skip the animation or start another invocation. */
    if (ms) {
        ULONGLONG until = GetTickCount64() + ms;
        while (WaitForSingleObject(wake, ms) == WAIT_OBJECT_0) {
            if (flag(&stopping) || flag(&paused)) return false;
            ULONGLONG now = GetTickCount64();
            if (now >= until) break;
            ms = (DWORD)(until - now);
        }
    }
    return !flag(&stopping) && !flag(&paused);
}

static DWORD WINAPI worker(void *arg) {
    (void)arg;
    Reader reader = {0};
    History history = {0};
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED))) {
        PostMessageW(owner, FATAL_ERROR, 0, 0);
        return 1;
    }
    if (!open_reader(&reader)) {
        PostMessageW(owner, FATAL_ERROR, 0, 0);
        CoUninitialize();
        return 1;
    }
    while (!flag(&stopping)) {
        if (flag(&paused)) {
            WaitForSingleObject(wake, INFINITE);
            continue;
        }
        Result r = cycle(&reader, &history, inspect_only, flag(&allow_f9), control);
        if (r.status == RESTORE_FAILED) {
            InterlockedExchange(&allow_f9, 0);
            InterlockedExchange(&paused, 1);
        }
        if (inspect_only && r.status == AVAILABLE) r.delay = 60;
        if (flag(&stopping)) break;
        PostMessageW(owner, REPORT, r.status | (r.hidden ? 0x100 : 0),
                     MAKELPARAM(r.delay, history.total));
        WaitForSingleObject(wake, r.delay * 1000);
    }
    close_reader(&reader);
    CoUninitialize();
    return 0;
}

/* Pixel art at native tray resolution. Transparent pixels have zero alpha. */
static HICON make_icon(void) {
    const char *rows[] = {
        "................", "................", "..############..",
        ".#yyyyyyyyyyyy#.", "#yooyooooooyooy#", "#yooyooooooyooy#",
        "#yyyyyyyyyyyyyy#", "######yyyy######", "#ydddy####ydddy#",
        "#ybbbyy##yybbby#", "#ybbbyyyyyybbby#", "#ybbbbbbbbbbbby#",
        "#yyyyyyyyyyyyyy#", ".##############.", "................",
        "................"
    };
    DWORD pixels[16 * 16];
    BYTE mask[32] = {0};
    for (int i = 0; i < 256; ++i) {
        char c = rows[i / 16][i % 16];
        pixels[i] = c == '#' ? 0xff142439 : c == 'y' ? 0xffffdc76 :
                    c == 'o' ? 0xffe68942 : c == 'b' ? 0xff35c5b3 :
                    c == 'd' ? 0xff177a80 : 0;
        if (c == '.') mask[i / 8] |= 0x80 >> (i % 8);
    }
    HICON h = CreateIcon(NULL, 16, 16, 1, 32, mask, (BYTE *)pixels);
    return h ? h : CopyIcon(LoadIconW(NULL, IDI_APPLICATION));
}

static void refresh(DWORD op) {
    StringCchPrintfW(icon.szTip, ARRAYSIZE(icon.szTip), NAME L"%ls\n%ls\n本次已确认 %u 箱",
                     inspect_only ? L"（只读）" : L"", flag(&paused) ? descriptions[PAUSED] : line, total);
    Shell_NotifyIconW(op, &icon);
}

static void menu(HWND hwnd) {
    HMENU m = CreatePopupMenu();
    if (!m) return;
    bool held = flag(&paused);
    wchar_t summary[72];
    StringCchPrintfW(summary, ARRAYSIZE(summary), NAME L" 0.2.0%ls    已确认 %u 箱",
                     inspect_only ? L"（只读）" : L"", total);
    AppendMenuW(m, MF_GRAYED, 0, summary);
    AppendMenuW(m, MF_GRAYED, 0, held ? descriptions[PAUSED] : line);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, MENU_PAUSE, held ? L"继续" : L"暂停");
    if (!inspect_only)
        AppendMenuW(m, flag(&allow_f9) ? MF_CHECKED : MF_STRING, MENU_F9, L"F9 隐藏时自动领取");
    AppendMenuW(m, held ? MF_GRAYED : MF_STRING, MENU_SCAN, inspect_only ? L"立即检查" : L"立即检查并领取");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, MENU_EXIT, L"退出助手");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    int id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
    DestroyMenu(m);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    if (id == MENU_PAUSE || id == MENU_SCAN) {
        if (id == MENU_PAUSE) InterlockedExchange(&paused, !held);
        StringCchCopyW(line, ARRAYSIZE(line), L"正在检查桌宠");
        refresh(NIM_MODIFY);
        SetEvent(wake);
    } else if (id == MENU_F9) {
        InterlockedExchange(&allow_f9, !flag(&allow_f9));
        SetEvent(wake);
    } else if (id == MENU_EXIT) DestroyWindow(hwnd);
}

static LRESULT CALLBACK events(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == taskbar_created && taskbar_created) {
        refresh(NIM_ADD);
        return 0;
    }
    switch (msg) {
        case TRAY:
            if (lp == WM_LBUTTONUP || lp == WM_RBUTTONUP) menu(hwnd);
            return 0;
        case REPORT: {
            bool hidden = (wp & 0x100) != 0;
            wp &= 0xff;
            if (wp >= ARRAYSIZE(descriptions)) return 0;
            if (wp == RESTORE_FAILED) {
                icon.uFlags |= NIF_INFO;
                icon.dwInfoFlags = NIIF_WARNING;
                StringCchCopyW(icon.szInfoTitle, ARRAYSIZE(icon.szInfoTitle), L"助手已暂停");
                StringCchCopyW(icon.szInfo, ARRAYSIZE(icon.szInfo),
                               L"未能确认 F9 切换结果。请检查桌宠显隐和快捷键，再从托盘继续。");
                Shell_NotifyIconW(NIM_MODIFY, &icon);
                icon.uFlags &= ~NIF_INFO;
            }
            if (wp == SUBMITTED) StringCchCopyW(line, ARRAYSIZE(line), descriptions[wp]);
            else {
                total = HIWORD(lp);
                SYSTEMTIME when;
                FILETIME ft;
                GetLocalTime(&when);
                SystemTimeToFileTime(&when, &ft);
                ULARGE_INTEGER ticks = {.LowPart=ft.dwLowDateTime, .HighPart=ft.dwHighDateTime};
                ticks.QuadPart += LOWORD(lp) * 10000000ULL;
                ft = (FILETIME){ticks.LowPart, ticks.HighPart};
                FileTimeToSystemTime(&ft, &when);
                StringCchPrintfW(line, ARRAYSIZE(line), L"%ls%ls · %02u:%02u:%02u 再检查",
                                 hidden ? L"F9 · " : L"", descriptions[wp],
                                 when.wHour, when.wMinute, when.wSecond);
            }
            refresh(NIM_MODIFY);
            return 0;
        }
        case FATAL_ERROR:
            MessageBoxW(hwnd, L"无法初始化 Windows UI 自动化服务。", NAME, MB_ICONERROR);
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            InterlockedExchange(&stopping, 1);
            SetEvent(wake);
            Shell_NotifyIconW(NIM_DELETE, &icon);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE previous, LPSTR cmd, int show) {
    (void)previous; (void)show;
    if (*cmd && strcmp(cmd, "--inspect") && strcmp(cmd, "--visible-only")) return 1;
    inspect_only = !strcmp(cmd, "--inspect");
    allow_f9 = !*cmd;
    HANDLE lock = CreateMutexW(NULL, FALSE, inspect_only ? L"Local\\TappoHelperInspect" : L"Local\\TappoHelperSingle");
    if (!lock || GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(NULL, L"助手已在运行，或检查程序尚未退出。", NAME, MB_ICONINFORMATION);
        return 1;
    }
    wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc = {.hInstance=inst, .lpfnWndProc=events, .lpszClassName=L"TappoHelperTray"};
    if (!wake || !RegisterClassW(&wc)) return 2;
    owner = CreateWindowW(wc.lpszClassName, inspect_only ? NAME L" Inspect" : NAME, WS_POPUP,
                          0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!owner) return 3;
    icon.cbSize = sizeof(icon);
    icon.hWnd = owner;
    icon.uID = 1;
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    icon.uCallbackMessage = TRAY;
    icon.hIcon = make_icon();
    StringCchCopyW(icon.szTip, ARRAYSIZE(icon.szTip), NAME);
    if (!Shell_NotifyIconW(NIM_ADD, &icon)) {
        MessageBoxW(NULL, L"无法添加托盘图标，助手已停止。", NAME, MB_ICONERROR);
        return 4;
    }
    HANDLE thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (!thread) {
        DestroyWindow(owner);
        return 5;
    }
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    /* Let the worker unwind any temporary window clip before exiting. */
    if (WaitForSingleObject(thread, INFINITE) != WAIT_OBJECT_0) return 6;
    CloseHandle(thread);
    CloseHandle(wake);
    DestroyIcon(icon.hIcon);
    CloseHandle(lock);
    return 0;
}
