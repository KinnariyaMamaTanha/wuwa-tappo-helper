#ifdef NDEBUG
#undef NDEBUG
#endif
#include "engine.h"
#include <assert.h>
#include <stdio.h>

/* Simulate the UI and clock waits. This test never calls the live UI driver. */
static View frames[8];
static int reads, invokes;
static bool failed, cancel;

static bool fake_read(Reader *r, HWND w, Snapshot *s) {
    (void)r; (void)w;
    assert(reads < 8);
    *s = (Snapshot){.pid=1, .view=frames[reads++]};
    return s->view.balance >= 0;
}

static HRESULT fake_invoke(const Snapshot *s, bool inspect) {
    assert(ready(s->view));
    if (!inspect) invokes++;
    return failed ? E_FAIL : S_OK;
}

static bool fake_control(Status status, unsigned delay) {
    (void)status; (void)delay;
    return !cancel;
}

static Result simulate(History *h, bool inspect) {
    reads = invokes = 0;
    Driver io = {fake_read, fake_invoke, fake_control, NULL, NULL};
    return run_cycle(NULL, h, inspect, (HWND)1, io);
}

static void test_cycle(void) {
    History h = {0};
    View two = {5000, 2, 0, -1, false};
    View one = {4001, 1, 0, -1, false};
    View zero = {3004, 0, 0, -1, false};
    frames[0] = two;
    assert(simulate(&h, true).status == AVAILABLE && invokes == 0);
    cancel = true;
    simulate(&h, false);
    assert(invokes == 0);
    cancel = false;
    failed = true;
    assert(simulate(&h, false).status == INVOKE_ERROR && invokes == 1);
    failed = false;
    frames[1] = frames[2] = frames[3] = two;
    Result result = simulate(&h, false);
    assert(result.status == UNCERTAIN && result.delay == 300);
    assert(reads == 4 && invokes == 1 && h.total == 0);
    frames[1].busy = true;
    frames[2] = one;
    result = simulate(&h, false);
    assert(result.status == VERIFIED && result.delay == 2);
    assert(reads == 3 && invokes == 1 && h.total == 1);
    frames[0] = one;
    frames[1] = zero;
    result = simulate(&h, false);
    assert(result.status == VERIFIED && result.delay > 1790);
    assert(invokes == 1 && h.total == 2);
    frames[0] = zero;
    assert(simulate(&h, false).status == WAITING && invokes == 0);
    frames[0].balance = frames[1].balance = -1;
    assert(simulate(&h, false).status == UNREADABLE && invokes == 0);
}

static int opened, closed;
static bool open_failure, close_failure, cancel_after_open;

static bool fake_open(HiddenSession *s, Reader *r, HWND w) {
    (void)r; (void)w;
    assert(opened == closed);
    opened++;
    s->clipped = true;
    if (cancel_after_open) cancel = true;
    return !open_failure;
}

static bool fake_close(HiddenSession *s) {
    assert(s->clipped && opened == closed + 1);
    s->clipped = false;
    closed++;
    return !close_failure;
}

static Result simulate_hidden(bool inspect) {
    History h = {0};
    reads = invokes = opened = closed = 0;
    Driver io = {fake_read, fake_invoke, fake_control, fake_open, fake_close};
    Result result = run_cycle(NULL, &h, inspect, (HWND)1, io);
    assert(opened == closed);
    return result;
}

static void test_hidden(void) {
    View absent = {.balance=-1};
    View one = {4000, 1, 0, -1, false};
    frames[0] = frames[1] = absent;
    frames[2] = one;
    frames[3] = absent;
    frames[4] = (View){3002, 0, 0, -1, false};
    Result result = simulate_hidden(false);
    assert(result.hidden && result.status == VERIFIED);
    assert(opened == 2 && invokes == 1 && reads == 5);
    assert(simulate_hidden(true).status == AVAILABLE && invokes == 0 && opened == 1);
    open_failure = true;
    assert(simulate_hidden(false).status == HIDDEN_WAIT && invokes == 0);
    open_failure = false;
    close_failure = true;
    assert(simulate_hidden(false).status == RESTORE_FAILED && invokes == 1 && reads == 3);
    close_failure = false;
    cancel_after_open = true;
    simulate_hidden(false);
    assert(invokes == 0 && opened == 1);
    cancel = cancel_after_open = false;
    frames[2] = (View){500, 0, 0, -1, false};
    assert(simulate_hidden(false).status == LOW_BALANCE && invokes == 0);
    frames[2] = absent;
    assert(simulate_hidden(false).status == HIDDEN_WAIT && invokes == 0);
    frames[0] = one;
    assert(simulate_hidden(true).status == AVAILABLE && !opened && !invokes);
}

int main(void) {
    test_cycle();
    test_hidden();
    assert(read_balance(NULL) == -1);
    assert(read_balance(L"") == -1);
    assert(read_balance(L"1234x") == -1);
    assert(read_balance(L"2147483648") == -1);
    assert(read_balance(L"1000") == COST);
    assert(read_timer(L"00:01") == 1);
    assert(read_timer(L"30:00") == PERIOD);
    assert(read_timer(L"30:01") == -1);
    assert(read_timer(L"12:60") == -1);
    assert(read_timer(L"3:02") == -1);
    assert(read_timer(L"a0:00") == -1);
    View v = {2000, 2, 0, -1, false};
    View one = {1003, 1, 0, -1, false};
    View end = {4, 0, 0, -1, false};
    assert(ready(v) && ready(one) && !ready(end));
    assert(confirmed(v, one) && confirmed(one, end));
    assert(!confirmed(one, one));
    assert(!confirmed(v, (View){2000,1,0,-1,false}));
    assert(!confirmed(v, (View){1000,2,0,-1,false}));
    assert(!confirmed(v, (View){-1,0,0,-1,false}));
    assert(!confirmed(v, (View){1000,1,0,-1,true}));
    assert(!ready((View){999,1,0,-1,false}));
    assert(ready((View){1000,1,0,-1,false}));
    assert(!ready((View){9999,3,0,-1,false}));
    assert(!ready((View){9999,1,2,10,false}));
    assert(!ready((View){9999,1,0,-1,true}));
    assert(next_scan(one, 10, 500) == 2);
    assert(next_scan(end, 10, 500) == 492);
    assert(next_scan(end, 600, 500) == 60);
    assert(next_scan((View){5000,0,2,22,false},10,500) == 24);
    puts("All logic and simulated UI tests passed.");
    return 0;
}
