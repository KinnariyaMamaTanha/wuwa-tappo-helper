#ifndef TAPPO_LOGIC_H
#define TAPPO_LOGIC_H
#include <stdbool.h>
#include <stdint.h>
#include <wchar.h>

enum { COST = 1000, PERIOD = 1800 };
typedef struct {
    int balance;        /* -1 when the counter is missing */
    int buttons;
    int timers;
    int earliest;
    bool busy;
} View;

static inline int read_balance(const wchar_t *s) {
    if (!s || !*s) return -1;
    int value = 0;
    for (; *s; ++s) {
        if (*s < L'0' || *s > L'9') return -1;
        int digit = *s - L'0';
        if (value > (INT32_MAX - digit) / 10) return -1;
        value = value * 10 + digit;
    }
    return value;
}

static inline int read_timer(const wchar_t *s) {
    if (!s || wcslen(s) != 5 || s[2] != L':') return -1;
    wchar_t minpart[] = {s[0], s[1], 0};
    int m = read_balance(minpart), sec = read_balance(s + 3);
    if (m < 0 || sec < 0 || sec > 59 || m * 60 + sec > PERIOD) return -1;
    return m * 60 + sec;
}

static inline bool ready(View v) {
    return v.balance >= COST && !v.busy && v.buttons > 0 &&
           v.buttons <= 2 && v.buttons + v.timers <= 2;
}

/* New keystrokes may arrive while the animation plays. Require both signals. */
static inline bool confirmed(View before, View after) {
    return ready(before) && !after.busy && after.balance >= 0 &&
           after.balance < before.balance && after.buttons < before.buttons;
}

static inline unsigned next_scan(View v, uint64_t now, uint64_t both_until) {
    if (v.busy) return 8;
    if (ready(v)) return 2;
    if (v.buttons == 0 && v.timers == 2 && v.earliest >= 0 && v.earliest <= PERIOD)
        return (unsigned)v.earliest + 2;
    if (!v.buttons && both_until > now && both_until - now <= PERIOD)
        return (unsigned)(both_until - now) + 2;
    return 60;
}
#endif
