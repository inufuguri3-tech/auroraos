/* AuroraOS kernel - CMOS real-time clock and calendar helpers */
#include "kernel.h"

static uint8_t cmos(uint8_t reg) { outb(0x70, reg); return inb(0x71); }
static int bcd(int v) { return (v & 0x0F) + (v >> 4) * 10; }

void rtc_read(datetime_t *t) {
    uint8_t s, m, h, d, mo, y, s2, m2, h2, d2, mo2, y2;
    int guard = 0;
    do {
        while ((cmos(0x0A) & 0x80) && guard++ < 100000) {}   /* update in progress */
        s = cmos(0x00); m = cmos(0x02); h = cmos(0x04); d = cmos(0x07); mo = cmos(0x08); y = cmos(0x09);
        while ((cmos(0x0A) & 0x80) && guard++ < 100000) {}
        s2 = cmos(0x00); m2 = cmos(0x02); h2 = cmos(0x04); d2 = cmos(0x07); mo2 = cmos(0x08); y2 = cmos(0x09);
    } while ((s != s2 || m != m2 || h != h2 || d != d2 || mo != mo2 || y != y2) && guard++ < 200000);
    uint8_t regb = cmos(0x0B);
    bool pm = h & 0x80;
    h &= 0x7F;
    int hour = h, min = m, sec = s, day = d, mon = mo, year = y;
    if (!(regb & 0x04)) { hour = bcd(h); min = bcd(m); sec = bcd(s); day = bcd(d); mon = bcd(mo); year = bcd(y); }
    if (!(regb & 0x02)) { hour %= 12; if (pm) hour += 12; }   /* 12-hour mode */
    year += 2000;
    if (mon < 1 || mon > 12) mon = 1;
    if (day < 1 || day > 31) day = 1;
    t->year = year; t->month = mon; t->day = day;
    t->hour = hour % 24; t->minute = min % 60; t->second = sec % 60;
    t->weekday = weekday_of(year, mon, day);
}

int days_in_month(int y, int m) {
    static const int d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return d[(m - 1) % 12];
}

int weekday_of(int y, int m, int d) {   /* Sakamoto's method, 0 = Sunday */
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}
