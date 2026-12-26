/* AuroraOS - Clock: analog and digital clock, stopwatch, timer */
#include "desktop.h"

typedef struct {
    int tab;                    /* 0 clock, 1 stopwatch, 2 timer */
    bool sw_running;
    uint64_t sw_start, sw_acc;
    uint64_t laps[8];
    int nlaps;
    int timer_min;
    bool t_running;
    uint64_t t_end;
    int last_sec;
} clock_t_;

enum { C_TAB = 1, C_START = 10, C_LAP, C_RESET, C_MINUS, C_PLUS };

static const int16_t sin_q[16] = { 0, 105, 208, 309, 407, 500, 588, 669, 743, 809, 866, 914, 951, 978, 995, 1000 };

static int isin60(int i) {        /* sin(i * 6 degrees) * 1000 */
    i = ((i % 60) + 60) % 60;
    if (i <= 15) return sin_q[i];
    if (i <= 30) return sin_q[30 - i];
    if (i <= 45) return -sin_q[i - 30];
    return -sin_q[60 - i];
}
static int icos60(int i) { return isin60(i + 15); }

static void hand(surface_t *s, int cx, int cy, int pos60, int len, int width, uint32_t col) {
    /* pos60 is in 1/60 turns; draw a thick line as a row of discs */
    int ex = cx + isin60(pos60) * len / 1000, ey = cy - icos60(pos60) * len / 1000;
    int steps = len;
    for (int i = 0; i <= steps; i++) fill_circle(s, cx + (ex - cx) * i / steps, cy + (ey - cy) * i / steps, width, col, 255);
}

static void fmt_ms(char *b, size_t n, uint64_t ms, bool cs) {
    uint64_t h = ms / 3600000, m = (ms / 60000) % 60, sec = (ms / 1000) % 60, c = (ms / 10) % 100;
    if (cs) { if (h) snprintf(b, n, "%lu:%02lu:%02lu.%02lu", h, m, sec, c); else snprintf(b, n, "%02lu:%02lu.%02lu", m, sec, c); }
    else snprintf(b, n, "%02lu:%02lu:%02lu", h, m, sec);
}

static uint64_t sw_value(clock_t_ *k) { return k->sw_acc + (k->sw_running ? uptime_ms() - k->sw_start : 0); }

static void paint(window_t *w, surface_t *s) {
    clock_t_ *k = w->state;
    fill_rect(s, 0, 0, s->w, s->h, T.win_bg);
    static const char *tabs[3] = { "Clock", "Stopwatch", "Timer" };
    int tx = 16;
    for (int i = 0; i < 3; i++) {
        int tw = text_width(F_SEMI, tabs[i]) + 28;
        ui_hover_bg(s, tx, 10, tw, 34, 5, w->hover_hit == C_TAB + i && k->tab != i, false);
        text_draw(s, F_SEMI, tx + 14, 18, tabs[i], k->tab == i ? T.text : T.text2);
        if (k->tab == i) fill_round(s, tx + tw / 2 - 10, 40, 20, 3, 1, T.accent, 255);
        hits_add(&w->hits, C_TAB + i, tx, 10, tw, 34);
        tx += tw + 4;
    }
    int top = 56, cx = s->w / 2;
    if (k->tab == 0) {
        datetime_t d;
        rtc_read_local(&d);
        int r = MIN(s->w, s->h - top - 110) / 2 - 16;
        if (r < 40) r = 40;
        int cy = top + 16 + r;
        fill_circle(s, cx, cy, r, T.card, 255);
        stroke_circle(s, cx, cy, r, 1, T.card_border, 255);
        for (int i = 0; i < 60; i++) {
            int r0 = i % 5 ? r - 10 : r - 18, r1 = r - 6;
            int x0 = cx + isin60(i) * r0 / 1000, y0 = cy - icos60(i) * r0 / 1000;
            int x1 = cx + isin60(i) * r1 / 1000, y1 = cy - icos60(i) * r1 / 1000;
            if (i % 5) fill_circle(s, x1, y1, 1, T.text3, 255);
            else for (int t = 0; t <= 8; t++) fill_circle(s, x0 + (x1 - x0) * t / 8, y0 + (y1 - y0) * t / 8, 2, T.text, 255);
        }
        hand(s, cx, cy, (d.hour % 12) * 5 + d.minute / 12, r * 50 / 100, 4, T.text);
        hand(s, cx, cy, d.minute, r * 75 / 100, 3, T.text);
        hand(s, cx, cy, d.second, r * 85 / 100, 1, T.accent);
        fill_circle(s, cx, cy, 6, T.accent, 255);
        char t[16], dt[48];
        snprintf(t, sizeof t, "%d:%02d:%02d", d.hour, d.minute, d.second);
        static const char *mn[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
        static const char *wd[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
        snprintf(dt, sizeof dt, "%s, %s %d, %d", wd[d.weekday], mn[d.month - 1], d.day, d.year);
        text_draw_center(s, F_DISPLAY, cx, cy + r + 14, t, T.text);
        text_draw_center(s, F_BODY, cx, cy + r + 66, dt, T.text2);
    } else if (k->tab == 1) {
        char t[32];
        fmt_ms(t, sizeof t, sw_value(k), true);
        text_draw_center(s, F_DISPLAY, cx, top + 50, t, T.text);
        int bw = 110, by = top + 130;
        ui_button(s, cx - bw - 60, by, bw, 36, k->sw_running ? "Stop" : "Start", true, w->hover_hit == C_START);
        hits_add(&w->hits, C_START, cx - bw - 60, by, bw, 36);
        ui_button(s, cx - bw / 2, by, bw, 36, "Lap", false, w->hover_hit == C_LAP);
        hits_add(&w->hits, C_LAP, cx - bw / 2, by, bw, 36);
        ui_button(s, cx + 60, by, bw, 36, "Reset", false, w->hover_hit == C_RESET);
        hits_add(&w->hits, C_RESET, cx + 60, by, bw, 36);
        for (int i = 0; i < k->nlaps; i++) {
            char l[48], v[32];
            fmt_ms(v, sizeof v, k->laps[i], true);
            snprintf(l, sizeof l, "Lap %d", i + 1);
            int y = by + 60 + i * 28;
            text_draw(s, F_BODY, cx - 120, y, l, T.text2);
            text_draw(s, F_BODY, cx + 120 - text_width(F_BODY, v), y, v, T.text);
        }
    } else {
        char t[32];
        uint64_t left = k->t_running ? (k->t_end > uptime_ms() ? k->t_end - uptime_ms() : 0) : (uint64_t)k->timer_min * 60000;
        fmt_ms(t, sizeof t, left + (k->t_running ? 999 : 0), false);
        text_draw_center(s, F_DISPLAY, cx, top + 50, t, T.text);
        int by = top + 130;
        if (!k->t_running) {
            ui_button(s, cx - 150, by, 44, 36, "-", false, w->hover_hit == C_MINUS);
            hits_add(&w->hits, C_MINUS, cx - 150, by, 44, 36);
            ui_button(s, cx - 100, by, 44, 36, "+", false, w->hover_hit == C_PLUS);
            hits_add(&w->hits, C_PLUS, cx - 100, by, 44, 36);
        }
        ui_button(s, cx - 40, by, 110, 36, k->t_running ? "Cancel" : "Start", !k->t_running, w->hover_hit == C_START);
        hits_add(&w->hits, C_START, cx - 40, by, 110, 36);
        text_draw_center(s, F_SMALL, cx, by + 56, "You get a notification when the time is up.", T.text3);
    }
}

static void click(window_t *w, int hit, int lx, int ly) {
    clock_t_ *k = w->state;
    (void)lx; (void)ly;
    if (hit >= C_TAB && hit < C_TAB + 3) k->tab = hit - C_TAB;
    else if (k->tab == 1 && hit == C_START) {
        if (k->sw_running) { k->sw_acc = sw_value(k); k->sw_running = false; }
        else { k->sw_start = uptime_ms(); k->sw_running = true; }
    } else if (k->tab == 1 && hit == C_LAP && k->nlaps < 8 && sw_value(k)) k->laps[k->nlaps++] = sw_value(k);
    else if (k->tab == 1 && hit == C_RESET) { k->sw_running = false; k->sw_acc = 0; k->nlaps = 0; }
    else if (k->tab == 2 && hit == C_MINUS) k->timer_min = MAX(1, k->timer_min - 1);
    else if (k->tab == 2 && hit == C_PLUS) k->timer_min = MIN(180, k->timer_min + 1);
    else if (k->tab == 2 && hit == C_START) {
        if (k->t_running) k->t_running = false;
        else { k->t_running = true; k->t_end = uptime_ms() + (uint64_t)k->timer_min * 60000; }
    }
    wm_invalidate(w);
}

static void tick(window_t *w) {
    clock_t_ *k = w->state;
    if (k->t_running && uptime_ms() >= k->t_end) {
        k->t_running = false;
        notify("clock", "Clock", "Time is up", "Your timer has finished.");
        desktop_beep();
        wm_invalidate(w);
    }
    if (w->minimized) return;
    if (k->tab == 1 && k->sw_running) { static uint64_t last; if (uptime_ms() - last > 40) { last = uptime_ms(); wm_invalidate(w); } return; }
    int sec = (int)(uptime_ms() / 1000);
    if (sec != k->last_sec) { k->last_sec = sec; wm_invalidate(w); }
}

void clock_open(void) {
    window_t *w = wm_open("clock", "Clock", "clock", 520, 600);
    if (!w) return;
    clock_t_ *k = kzalloc(sizeof *k);
    k->timer_min = 5;
    w->state = k;
    w->minw = 380; w->minh = 460;
    w->paint = paint; w->click = click; w->tick = tick;
}
