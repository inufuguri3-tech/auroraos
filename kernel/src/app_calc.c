/* AuroraOS - Calculator (fixed-point decimal arithmetic: 6 digits after the point) */
#include "desktop.h"

#define SCALE 1000000LL
#define LIMIT 999999999999LL       /* largest whole part shown */

typedef struct {
    int64_t acc;                   /* left operand */
    char entry[24];                /* digits being typed, e.g. "12.5" */
    int op;                        /* 0, '+', '-', '*', '/' */
    bool have_acc, fresh, error;
    char expr[64];                 /* small line above the result */
} calc_t;

static const char *labels[24] = {
    "%", "CE", "C", "\xe2\x86\x90",
    "1/x", "x\xc2\xb2", "\xe2\x88\x9ax", "\xc3\xb7",
    "7", "8", "9", "\xc3\x97",
    "4", "5", "6", "\xe2\x80\x93",
    "1", "2", "3", "+",
    "\xc2\xb1", "0", ".", "=",
};

static bool mul_fx(int64_t a, int64_t b, int64_t *r) {
    bool neg = (a < 0) != (b < 0);
    uint64_t ua = a < 0 ? (uint64_t)-a : (uint64_t)a, ub = b < 0 ? (uint64_t)-b : (uint64_t)b;
    uint64_t hi, lo, q, rem;
    __asm__("mulq %3" : "=a"(lo), "=d"(hi) : "a"(ua), "rm"(ub));
    if (hi >= (uint64_t)SCALE) return false;
    __asm__("divq %4" : "=a"(q), "=d"(rem) : "a"(lo), "d"(hi), "rm"((uint64_t)SCALE));
    if (q > (uint64_t)(LIMIT * SCALE)) return false;
    *r = neg ? -(int64_t)q : (int64_t)q;
    return true;
}

static bool div_fx(int64_t a, int64_t b, int64_t *r) {
    if (!b) return false;
    bool neg = (a < 0) != (b < 0);
    uint64_t ua = a < 0 ? (uint64_t)-a : (uint64_t)a, ub = b < 0 ? (uint64_t)-b : (uint64_t)b;
    uint64_t hi, lo, q, rem;
    __asm__("mulq %3" : "=a"(lo), "=d"(hi) : "a"(ua), "rm"((uint64_t)SCALE));
    if (hi >= ub) return false;
    __asm__("divq %4" : "=a"(q), "=d"(rem) : "a"(lo), "d"(hi), "rm"(ub));
    if (rem * 2 >= ub) q++;                              /* round to nearest */
    if (q > (uint64_t)(LIMIT * SCALE)) return false;
    *r = neg ? -(int64_t)q : (int64_t)q;
    return true;
}

static int64_t parse(const char *s) {
    bool neg = *s == '-';
    if (neg) s++;
    int64_t whole = 0, frac = 0, fd = SCALE;
    while (*s >= '0' && *s <= '9') whole = whole * 10 + (*s++ - '0');
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9' && fd > 1) { fd /= 10; frac += (*s++ - '0') * fd; }
    }
    int64_t v = whole * SCALE + frac;
    return neg ? -v : v;
}

static void format(int64_t v, char *out, size_t n) {
    bool neg = v < 0;
    uint64_t u = neg ? (uint64_t)-v : (uint64_t)v;
    uint64_t whole = u / SCALE, frac = u % SCALE;
    char w[32], g[40];
    snprintf(w, sizeof w, "%lu", whole);
    int l = (int)strlen(w), k = 0;
    for (int i = 0; i < l; i++) {                        /* thousands separators */
        g[k++] = w[i];
        if ((l - i - 1) % 3 == 0 && i < l - 1) g[k++] = ',';
    }
    g[k] = 0;
    char f[16] = "";
    if (frac) {
        snprintf(f, sizeof f, ".%06lu", frac);
        int e = (int)strlen(f);
        while (e > 1 && f[e - 1] == '0') f[--e] = 0;
    }
    snprintf(out, n, "%s%s%s", neg ? "-" : "", g, f);
}

static int64_t current(calc_t *c) { return c->entry[0] ? parse(c->entry) : (c->have_acc ? c->acc : 0); }

static const char *op_str(int op) {
    return op == '+' ? "+" : op == '-' ? "\xe2\x80\x93" : op == '*' ? "\xc3\x97" : op == '/' ? "\xc3\xb7" : "";
}

static bool apply(calc_t *c, int64_t b) {
    int64_t r = c->acc;
    switch (c->op) {
    case '+': r = c->acc + b; break;
    case '-': r = c->acc - b; break;
    case '*': if (!mul_fx(c->acc, b, &r)) return false; break;
    case '/': if (!div_fx(c->acc, b, &r)) return false; break;
    default: r = b;
    }
    if (r > LIMIT * SCALE || r < -LIMIT * SCALE) return false;
    c->acc = r;
    return true;
}

static void set_entry_value(calc_t *c, int64_t v) {
    char t[40];
    format(v, t, sizeof t);
    int k = 0;
    for (char *p = t; *p && k < 23; p++) if (*p != ',') c->entry[k++] = *p;
    c->entry[k] = 0;
}

static void press(calc_t *c, int b) {
    const char *l = labels[b];
    if (c->error && b != 2 && b != 1) return;
    char cur[40];
    if (l[0] >= '0' && l[0] <= '9' && !l[1]) {
        if (c->fresh) { c->entry[0] = 0; c->fresh = false; }
        int len = (int)strlen(c->entry), digits = 0;
        for (char *p = c->entry; *p; p++) if (*p >= '0' && *p <= '9') digits++;
        if (digits >= 15) return;
        if (!strcmp(c->entry, "0")) len = 0;
        c->entry[len] = l[0];
        c->entry[len + 1] = 0;
        return;
    }
    switch (b) {
    case 22:                                             /* . */
        if (c->fresh) { c->entry[0] = 0; c->fresh = false; }
        if (!strstr(c->entry, ".")) { if (!c->entry[0]) strlcpy(c->entry, "0", sizeof c->entry); strlcpy(c->entry + strlen(c->entry), ".", 2); }
        return;
    case 3: { int len = (int)strlen(c->entry); if (len && !c->fresh) c->entry[len - 1] = 0; return; }
    case 1: c->entry[0] = 0; c->error = false; return;   /* CE */
    case 2: memset(c, 0, sizeof *c); return;             /* C */
    case 20: {                                           /* +/- */
        int64_t v = -current(c);
        set_entry_value(c, v);
        c->fresh = false;
        return;
    }
    case 0: case 4: case 5: case 6: {                    /* % 1/x x^2 sqrt */
        int64_t v = current(c), r = v;
        bool ok = true;
        if (b == 0) ok = c->have_acc ? mul_fx(c->acc, v / 100, &r) : (r = v / 100, true);
        else if (b == 4) ok = div_fx(SCALE, v, &r);
        else if (b == 5) ok = mul_fx(v, v, &r);
        else {
            if (v < 0) ok = false;
            else {
                int64_t x = v > SCALE ? v : SCALE;
                for (int i = 0; i < 80 && x; i++) { int64_t q; if (!div_fx(v, x, &q)) break; int64_t nx = (x + q) / 2; if (nx == x) break; x = nx; }
                r = v ? x : 0;
            }
        }
        if (!ok) { c->error = true; strlcpy(c->entry, b == 4 ? "Cannot divide by zero" : "Invalid input", sizeof c->entry); return; }
        set_entry_value(c, r);
        c->fresh = true;
        return;
    }
    case 7: case 11: case 15: case 19: {                 /* operators */
        int op = b == 7 ? '/' : b == 11 ? '*' : b == 15 ? '-' : '+';
        if (c->entry[0] && !c->fresh) {
            if (c->have_acc && c->op) { if (!apply(c, parse(c->entry))) { c->error = true; strlcpy(c->entry, "Overflow", sizeof c->entry); return; } }
            else c->acc = parse(c->entry);
            c->have_acc = true;
        } else if (!c->have_acc) { c->acc = current(c); c->have_acc = true; }
        c->op = op;
        format(c->acc, cur, sizeof cur);
        snprintf(c->expr, sizeof c->expr, "%s %s", cur, op_str(op));
        set_entry_value(c, c->acc);
        c->fresh = true;
        return;
    }
    case 23: {                                           /* = */
        if (!c->op) return;
        int64_t bv = parse(c->entry);
        char a[40], bs[40];
        format(c->acc, a, sizeof a);
        format(bv, bs, sizeof bs);
        if (!apply(c, bv)) { c->error = true; strlcpy(c->entry, c->op == '/' && !bv ? "Cannot divide by zero" : "Overflow", sizeof c->entry); c->op = 0; return; }
        snprintf(c->expr, sizeof c->expr, "%s %s %s =", a, op_str(c->op), bs);
        set_entry_value(c, c->acc);
        kprintf("CALC: %s %s\n", c->expr, c->entry);
        c->op = 0;
        c->have_acc = false;
        c->fresh = true;
        return;
    }
    }
}

static void paint(window_t *w, surface_t *s) {
    calc_t *c = w->state;
    fill_rect(s, 0, 0, s->w, s->h, T.win_bg);
    int disp_h = 120;
    text_draw(s, F_BODY, s->w - 20 - text_width(F_BODY, c->expr), 14, c->expr, T.text2);
    char shown[48];
    if (c->error) strlcpy(shown, c->entry, sizeof shown);
    else if (c->entry[0]) {
        /* add separators to the digits being typed */
        const char *dot = strstr(c->entry, ".");
        int64_t v = parse(c->entry);
        format(v - (dot ? v % SCALE : 0), shown, sizeof shown);
        if (dot) strlcpy(shown + strlen(shown), dot, sizeof shown - strlen(shown));
        if (c->entry[0] == '-' && v == 0) { char t[48]; snprintf(t, sizeof t, "-%s", shown); strlcpy(shown, t, sizeof shown); }
    } else strlcpy(shown, "0", sizeof shown);
    int font = text_width(F_DISPLAY, shown) < s->w - 40 ? F_DISPLAY : (text_width(F_TITLE, shown) < s->w - 40 ? F_TITLE : F_SUBTITLE);
    text_draw(s, font, s->w - 20 - text_width(font, shown), disp_h - font_height(font) - 10, shown, T.text);
    int gx = 6, gy = disp_h, gw = s->w - 12, gh = s->h - disp_h - 6;
    int bw = gw / 4, bh = gh / 6;
    for (int i = 0; i < 24; i++) {
        int x = gx + (i % 4) * bw, y = gy + (i / 4) * bh;
        bool digit = (labels[i][0] >= '0' && labels[i][0] <= '9' && !labels[i][1]) || i == 20 || i == 22;
        bool eq = i == 23;
        bool hov = w->hover_hit == i + 1, prs = w->press_hit == i + 1;
        uint32_t bg = eq ? (hov ? T.accent_hover : T.accent) : digit ? (hov ? T.card_hover : T.card) : (hov ? T.card_hover : mix(T.card, T.win_bg, 120));
        fill_round(s, x + 2, y + 2, bw - 4, bh - 4, 6, bg, 255);
        if (prs) fill_round(s, x + 2, y + 2, bw - 4, bh - 4, 6, T.overlay, 20);
        if (!eq) stroke_round(s, x + 2, y + 2, bw - 4, bh - 4, 6, T.card_border, 255);
        int f = digit ? F_LARGE : F_BODY;
        text_draw_center(s, f, x + bw / 2, y + (bh - font_height(f)) / 2, labels[i], eq ? T.on_accent : T.text);
        hits_add(&w->hits, i + 1, x + 2, y + 2, bw - 4, bh - 4);
    }
}

static void click(window_t *w, int hit, int lx, int ly) {
    (void)lx; (void)ly;
    if (hit >= 1 && hit <= 24) { press(w->state, hit - 1); wm_invalidate(w); }
}

static void key(window_t *w, const event_t *ev) {
    int b = -1;
    int ch = ev->ch;
    if (ch >= '0' && ch <= '9') { static const int map[10] = { 21, 16, 17, 18, 12, 13, 14, 8, 9, 10 }; b = map[ch - '0']; }
    else if (ch == '.' || ch == ',') b = 22;
    else if (ch == '+') b = 19;
    else if (ch == '-') b = 15;
    else if (ch == '*' || ch == 'x') b = 11;
    else if (ch == '/') b = 7;
    else if (ch == '%') b = 0;
    else if (ch == '=' || ev->key == KEY_ENTER) b = 23;
    else if (ev->key == KEY_BACKSPACE) b = 3;
    else if (ev->key == KEY_ESC) b = 2;
    else if (ev->key == KEY_DELETE) b = 1;
    if (b < 0) return;
    press(w->state, b);
    wm_invalidate(w);
}

void calculator_open(void) {
    window_t *w = wm_open("calculator", "Calculator", "calculator", 340, 520);
    if (!w) return;
    w->state = kzalloc(sizeof(calc_t));
    w->minw = 280; w->minh = 420;
    w->paint = paint; w->click = click; w->key = key;
}
