#ifndef TAPPO_ENGINE_H
#define TAPPO_ENGINE_H
#include "desktop.h"

typedef enum {
    MISSING, UNREADABLE, LOW_BALANCE, WAITING, BUSY, AVAILABLE,
    SUBMITTED, VERIFIED, UNCERTAIN, INVOKE_ERROR, PAUSED
} Status;
typedef struct {
    uint64_t last, both_until;
    DWORD pid;
    unsigned total;
} History;
typedef struct {
    Status status;
    unsigned delay;
    int before, after, buttons;
    HRESULT hr;
} Result;

static uint64_t seconds_now(void) { return GetTickCount64() / 1000; }

/* The callback may update the tray or interrupt the waiting period. */
typedef bool (*Control)(Status, unsigned);

typedef struct {
    bool (*read)(Reader *, HWND, Snapshot *);
    HRESULT (*invoke)(const Snapshot *, bool);
    Control control;
} Driver;

static Result run_cycle(Reader *r, History *h, bool check_only, HWND w, Driver io) {
    Result out = {MISSING, 60, -1, -1, 0, S_OK};
    if (!w) return out;
    Snapshot s;
    out.status = UNREADABLE;
    if (!io.read(r, w, &s)) {
        /* The first UIA request can activate Chromium accessibility asynchronously. */
        if (!io.control(UNREADABLE, 900) || !io.read(r, w, &s)) return out;
    }
    if (h->pid != s.pid) {
        h->pid = s.pid;
        h->last = h->both_until = 0;
    }
    View v = s.view;
    out.before = v.balance;
    out.buttons = v.buttons;
    out.delay = next_scan(v, seconds_now(), h->both_until);
    out.status = v.busy ? BUSY : v.balance < COST ? LOW_BALANCE : WAITING;
    if (ready(v) && io.control(AVAILABLE, 0)) {
        out.hr = io.invoke(&s, check_only);
        if (FAILED(out.hr)) {
            out.status = INVOKE_ERROR;
            out.delay = 300;
        } else if (check_only) out.status = AVAILABLE;
        else {
            out.status = UNCERTAIN;
            out.delay = 300;
            for (int i = 0; i < 3; i++) {
                if (!io.control(SUBMITTED, i == 0 ? 5200 : 3000)) break;
                Snapshot t;
                if (!io.read(r, w, &t)) continue;
                DROP(t.button);
                if (t.pid != s.pid) break;
                out.after = t.view.balance;
                if (confirmed(v, t.view)) {
                    uint64_t now = seconds_now();
                    if (h->last && now < h->last + PERIOD) h->both_until = h->last + PERIOD;
                    h->last = now;
                    h->total++;
                    out.status = VERIFIED;
                    out.delay = next_scan(t.view, now, h->both_until);
                    break;
                }
            }
        }
    }
    DROP(s.button);
    return out;
}

static inline Result cycle(Reader *r, History *h, bool check_only, Control control) {
    HWND w = FindWindowW(L"Tauri Window", L"Wuwa Tappo");
    if (w && (!IsWindowVisible(w) || IsIconic(w))) w = NULL;
    return run_cycle(r, h, check_only, w, (Driver){snapshot, invoke_chest, control});
}
#endif
