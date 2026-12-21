#ifndef TAPPO_HIDDEN_H
#define TAPPO_HIDDEN_H
#include "desktop.h"

/* F9 removes the dock from UIA. Clip only the rendering child while Tappo
   temporarily exposes the dock. Never replace an existing custom region. */
typedef struct {
    HWND main, web, input;
    DWORD pid, web_pid;
    bool clipped, sent, observed;
    ULONGLONG started;
} HiddenSession;

static DWORD window_pid(HWND w) {
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    return pid;
}

static bool same_windows(const HiddenSession *s) {
    return s->pid && window_pid(s->main) == s->pid && window_pid(s->input) == s->pid &&
           s->web_pid && window_pid(s->web) == s->web_pid && web_view(s->main) == s->web;
}

static int region_type(HWND w) {
    RECT bounds;
    return GetWindowRgnBox(w, &bounds);
}

static bool chrome_hidden(Reader *r, HWND web) {
    /* A failed query or unloaded document is not evidence of a hidden pet. */
    Element *root = NULL, *dock = NULL, *container = NULL;
    IUIAutomationCondition *condition = NULL;
    VARIANT name = {.vt=VT_BSTR, .bstrVal=SysAllocString(L"container locale-zh")};
    bool ok = false;
    if (!name.bstrVal) return false;
    CHECK(COM(r->uia, ElementFromHandle, web, &root));
    if (!root) goto done;
    CHECK(COM(root, FindFirst, TreeScope_Descendants, r->dock, &dock));
    if (dock) goto done;
    CHECK(COM(r->uia, CreatePropertyCondition, UIA_ClassNamePropertyId, name, &condition));
    CHECK(COM(root, FindFirst, TreeScope_Descendants, condition, &container));
    ok = container != NULL;
done:
    VariantClear(&name);
    DROP(condition);
    DROP(container);
    DROP(dock);
    DROP(root);
    return ok;
}

static bool f9_clear(void) {
    const int keys[] = {VK_SHIFT, VK_CONTROL, VK_MENU, VK_LWIN, VK_RWIN, VK_F9};
    for (size_t i = 0; i < ARRAYSIZE(keys); i++)
        if (GetAsyncKeyState(keys[i]) & 0x8000) return false;
    return true;
}

static bool send_toggle(const HiddenSession *s, bool closing) {
    if (!same_windows(s) || !f9_clear() || !!IsWindowVisible(s->input) != closing)
        return false;
    /* An unregistered F9 would go directly to the foreground application.
       Windows does not disclose the owner of a registered hotkey. */
    if (RegisterHotKey(NULL, 0x5441, 0, VK_F9)) {
        UnregisterHotKey(NULL, 0x5441);
        return false;
    }
    if (GetLastError() != ERROR_HOTKEY_ALREADY_REGISTERED || !f9_clear()) return false;
    INPUT pair[2] = {0};
    pair[0].type = INPUT_KEYBOARD;
    pair[0].ki.wVk = VK_F9;
    pair[0].ki.wScan = (WORD)MapVirtualKeyW(VK_F9, MAPVK_VK_TO_VSC);
    pair[1] = pair[0];
    pair[1].ki.dwFlags = KEYEVENTF_KEYUP;
    UINT sent = SendInput(2, pair, sizeof(INPUT));
    if (sent == 1) SendInput(1, &pair[1], sizeof(INPUT));
    return sent != 0;
}

static bool open_hidden(HiddenSession *s, Reader *r, HWND w) {
    s->main = w;
    s->pid = target_pid(w);
    s->web = web_view(w);
    s->web_pid = window_pid(s->web);
    s->input = FindWindowW(L"DesktopCatInput", L"DesktopCatInput");
    if (!same_windows(s) || IsWindowVisible(s->input) || !IsWindowVisible(s->web) ||
        !GetForegroundWindow() || !f9_clear() || !chrome_hidden(r, s->web)) return false;
    if (!same_windows(s) || IsWindowVisible(s->input) || region_type(s->web) != ERROR)
        return false;
    HRGN empty = CreateRectRgn(0, 0, 0, 0);
    if (!empty) return false;
    if (!SetWindowRgn(s->web, empty, TRUE)) {
        DeleteObject(empty);
        return false;
    }
    s->clipped = true; /* Windows owns empty now. Always call close_hidden. */
    if (region_type(s->web) != NULLREGION) return false;
    s->started = GetTickCount64();
    s->sent = send_toggle(s, false);
    if (!s->sent) return false;
    for (int i = 0; i < 30; i++) {
        Sleep(50);
        if (!same_windows(s) || region_type(s->web) != NULLREGION) return false;
        if (IsWindowVisible(s->input)) {
            s->observed = true;
            Sleep(80); /* Allow Chromium to refresh the accessibility tree. */
            return same_windows(s) && IsWindowVisible(s->input) &&
                   region_type(s->web) == NULLREGION;
        }
    }
    return false;
}

/* Cleanup must run even after cancellation, app restart, or failed UIA calls.
   The app debounces shortcuts for 280 ms. Never blindly repeat a toggle. */
static bool close_hidden(HiddenSession *s) {
    if (!s->clipped) return true;
    bool ok = true;
    if (s->sent && same_windows(s)) {
        ULONGLONG elapsed = GetTickCount64() - s->started;
        if (elapsed < 420) Sleep((DWORD)(420 - elapsed));
        if (IsWindowVisible(s->input)) {
            for (int i = 0; i < 40 && !f9_clear(); i++) Sleep(50);
            if (send_toggle(s, true)) {
                for (int i = 0; i < 30 && IsWindowVisible(s->input); i++) Sleep(50);
            }
        }
        /* A registered shortcut with no observed response may belong to
           another application. Stop automatic F9 attempts in that case. */
        ok = !same_windows(s) || (s->observed && !IsWindowVisible(s->input));
        Sleep(100); /* Allow the last visible frame to be replaced. */
    }
    if (window_pid(s->web) == s->web_pid && IsChild(s->main, s->web) &&
        region_type(s->web) == NULLREGION) {
        if (!SetWindowRgn(s->web, NULL, TRUE)) ok = false;
    }
    s->clipped = false;
    return ok;
}
#endif
