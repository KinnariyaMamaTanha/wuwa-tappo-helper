#ifndef TAPPO_ENGINE_H
#define TAPPO_ENGINE_H
#include "hidden.h"

typedef enum {
    MISSING, UNREADABLE, LOW_BALANCE, WAITING, BUSY, AVAILABLE,
    SUBMITTED, VERIFIED, UNCERTAIN, INVOKE_ERROR, PAUSED, HIDDEN_WAIT, RESTORE_FAILED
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
    bool hidden;
} Result;

static uint64_t seconds_now(void) { return GetTickCount64() / 1000; }

/* The callback may update the tray or interrupt the waiting period. */
typedef bool (*Control)(Status, unsigned);

typedef struct {
    bool (*read)(Reader *, HWND, Snapshot *);
    HRESULT (*invoke)(const Snapshot *, bool);
    Control control;
    bool (*open)(HiddenSession *, Reader *, HWND);
    bool (*close)(HiddenSession *);
} Driver;

/* Release the clip before waiting for the reward animation. This keeps the
   invisible input window active only during actual UIA access. */
static bool finish_access(Driver io, HiddenSession *session, Result *out) {
    if (!session->clipped) return true;
    if (io.close(session)) return true;
    out->status = RESTORE_FAILED;
    out->delay = 300;
    return false;
}

static bool acquire(Reader *r, HWND w, Driver io, Snapshot *s, Result *out,
                    HiddenSession *session, bool verify) {
    *session = (HiddenSession){0};
    if (io.read(r, w, s)) return true;
    if (!verify) {
        /* Allow time for Chromium to initialize its accessibility tree. */
        if (!io.control(UNREADABLE, 900)) return false;
        if (io.read(r, w, s)) return true;
    }
    if (!io.open || !io.close || (verify && !out->hidden) ||
        !io.control(HIDDEN_WAIT, 0)) return false;
    if (!verify) out->status = HIDDEN_WAIT;
    if (io.open(session, r, w)) {
        out->hidden = true;
        if (io.read(r, w, s)) return true;
        if (io.control(HIDDEN_WAIT, 200) && io.read(r, w, s)) return true;
    }
    finish_access(io, session, out);
    return false;
}

static Result run_cycle(Reader *r, History *h, bool check_only, HWND w, Driver io) {
    Result out = {MISSING, 60, -1, -1, 0, S_OK, false};
    if (!w) return out;
    Snapshot s;
    out.status = UNREADABLE;
    HiddenSession session;
    if (!acquire(r, w, io, &s, &out, &session, false)) return out;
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
            if (!finish_access(io, &session, &out)) goto done;
            for (int i = 0; i < 3; i++) {
                if (!io.control(SUBMITTED, i == 0 ? 5200 : 3000)) break;
                Snapshot t;
                if (!acquire(r, w, io, &t, &out, &session, true)) {
                    if (out.status == RESTORE_FAILED) break;
                    continue;
                }
                DROP(t.button);
                if (!finish_access(io, &session, &out)) break;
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
done:
    DROP(s.button);
    finish_access(io, &session, &out);
    if (out.hidden && (out.status == LOW_BALANCE || out.status == WAITING) &&
        out.delay == 60 && v.timers < 2) out.delay = 120;
    return out;
}

static inline Result cycle(Reader *r, History *h, bool check_only, bool allow_f9, Control control) {
    HWND w = FindWindowW(L"Tauri Window", L"Wuwa Tappo");
    if (w && (!IsWindowVisible(w) || IsIconic(w))) w = NULL;
    Driver io = {snapshot, invoke_chest, control, allow_f9 ? open_hidden : NULL, close_hidden};
    return run_cycle(r, h, check_only, w, io);
}
#endif
