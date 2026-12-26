/* AuroraOS - tiny music synthesizer for ".tune" files (integer only).
 *
 *   title: Name
 *   tempo: 120               beats per minute
 *   track: lead soft         wave: soft, tri or square
 *   C5 1 E5 1 G5 2 r 1       note + octave (C4 = middle C), length in beats; r = rest
 */
#include "desktop.h"

#define MAXTRACKS 4
#define MAXNOTES 512

typedef struct { uint32_t freq_mhz; uint32_t start, len; } note_t;   /* start/len in frames */
typedef struct { int wave; int n; note_t notes[MAXNOTES]; int cur; uint32_t phase; } track_t;
struct tune {
    char title[64];
    int tempo;
    int ntracks;
    track_t tracks[MAXTRACKS];
    uint32_t total;          /* frames */
};

static tune_t *playing;
static uint32_t pos;         /* frames rendered */
static int level;
static int16_t sine[256];

static const uint32_t base4[12] = {   /* octave 4 in millihertz, C..B */
    261626, 277183, 293665, 311127, 329628, 349228, 369994, 391995, 415305, 440000, 466164, 493883 };

static void sine_init(void) {
    if (sine[64]) return;
    for (int i = 0; i < 256; i++) {
        int d = i * 360 / 256, sgn = 1;
        if (d >= 180) { d -= 180; sgn = -1; }
        int num = 4 * d * (180 - d), den = 40500 - d * (180 - d);
        sine[i] = (int16_t)(sgn * 32000 * num / den);
    }
}

static const char *skip_ws(const char *p, const char *end) { while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) p++; return p; }

static uint32_t note_freq(const char *t, int n) {
    static const int semis[7] = { 9, 11, 0, 2, 4, 5, 7 };  /* A B C D E F G */
    if (n < 2) return 0;
    char c = t[0] & ~0x20;
    if (c < 'A' || c > 'G') return 0;
    int semi = semis[c - 'A'], i = 1;
    if (t[i] == '#') { semi++; i++; } else if (t[i] == 'b') { semi--; i++; }
    if (i >= n || t[i] < '0' || t[i] > '8') return 0;
    int oct = t[i] - '0';
    while (semi < 0) { semi += 12; oct--; }
    while (semi > 11) { semi -= 12; oct++; }
    uint32_t f = base4[semi];
    for (; oct > 4; oct--) f *= 2;
    for (; oct < 4; oct++) f /= 2;
    return f;
}

tune_t *tune_parse(const char *text, uint32_t len) {
    sine_init();
    tune_t *t = kzalloc(sizeof *t);
    if (!t) return 0;
    t->tempo = 120;
    strlcpy(t->title, "Untitled", sizeof t->title);
    const char *p = text, *end = text + len;
    track_t *tr = 0;
    uint32_t when = 0;
    uint32_t rate = audio_rate();
    while (p < end) {
        const char *le = p;
        while (le < end && *le != '\n') le++;
        const char *q = skip_ws(p, le);
        if (q < le && *q != '#') {
            if (le - q > 6 && !strncmp(q, "title:", 6)) {
                q = skip_ws(q + 6, le);
                int k = (int)MIN(le - q, 63);
                memcpy(t->title, q, (size_t)k); t->title[k] = 0;
                while (k > 0 && (t->title[k - 1] == ' ' || t->title[k - 1] == '\r')) t->title[--k] = 0;
            } else if (le - q > 6 && !strncmp(q, "tempo:", 6)) {
                q = skip_ws(q + 6, le);
                int v = 0;
                while (q < le && *q >= '0' && *q <= '9') v = v * 10 + (*q++ - '0');
                if (v >= 30 && v <= 300) t->tempo = v;
            } else if (le - q > 6 && !strncmp(q, "track:", 6)) {
                if (t->ntracks < MAXTRACKS) {
                    tr = &t->tracks[t->ntracks++];
                    when = 0;
                    tr->wave = 0;
                    if (stristr(q, "tri") && stristr(q, "tri") < le) tr->wave = 1;
                    const char *sq = stristr(q, "square");
                    if (sq && sq < le) tr->wave = 2;
                } else tr = 0;
            } else if (tr) {
                /* note tokens */
                while (q < le) {
                    q = skip_ws(q, le);
                    if (q >= le) break;
                    const char *a = q;
                    while (q < le && *q != ' ' && *q != '\t' && *q != '\r') q++;
                    int an = (int)(q - a);
                    q = skip_ws(q, le);
                    int beats = 0, frac = 0, fd = 1;
                    bool any = false;
                    while (q < le && *q >= '0' && *q <= '9') { beats = beats * 10 + (*q++ - '0'); any = true; }
                    if (q < le && *q == '.') { q++; while (q < le && *q >= '0' && *q <= '9' && fd < 100) { frac = frac * 10 + (*q++ - '0'); fd *= 10; any = true; } }
                    if (!any) beats = 1;
                    uint32_t len_frames = (uint32_t)((uint64_t)rate * 60 * (beats * fd + frac) / ((uint64_t)t->tempo * fd));
                    uint32_t f = (an == 1 && (a[0] == 'r' || a[0] == 'R')) ? 0 : note_freq(a, an);
                    if (f && tr->n < MAXNOTES) tr->notes[tr->n++] = (note_t){ f, when, len_frames };
                    when += len_frames;
                }
                if (when > t->total) t->total = when;
            }
        }
        p = le + 1;
    }
    if (!t->total) { kfree(t); return 0; }
    return t;
}

void tune_free(tune_t *t) {
    if (t == playing) { audio_stop(); playing = 0; }
    kfree(t);
}

const char *tune_title(tune_t *t) { return t ? t->title : ""; }
uint32_t tune_length_ms(tune_t *t) { return t ? (uint32_t)((uint64_t)t->total * 1000 / audio_rate()) : 0; }
uint32_t tune_position_ms(void) { return playing ? (uint32_t)((uint64_t)pos * 1000 / audio_rate()) : 0; }
int tune_level(void) { return playing ? level : 0; }

void tune_start(tune_t *t) {
    playing = t;
    pos = 0;
    for (int i = 0; t && i < t->ntracks; i++) { t->tracks[i].cur = 0; t->tracks[i].phase = 0; }
    if (t) audio_play(tune_render);
}

static int voice(track_t *tr, note_t *n, uint32_t at, uint32_t rate) {
    uint32_t inc = (uint32_t)(((uint64_t)n->freq_mhz << 32) / ((uint64_t)rate * 1000));
    tr->phase += inc;
    uint8_t ph = (uint8_t)(tr->phase >> 24);
    int s;
    if (tr->wave == 1) s = ph < 128 ? (ph * 512 - 32768) : (32767 - (ph - 128) * 512);          /* triangle */
    else if (tr->wave == 2) s = ph < 64 ? 20000 : -20000;                                         /* 25% pulse */
    else s = (sine[ph] * 3 + sine[(uint8_t)(ph * 2)] / 2) / 4;                                    /* soft */
    /* envelope: 8 ms attack, then a gentle decay, 40 ms release at the end */
    uint32_t a = rate / 125, r = rate / 25;
    int env = 1000;
    if (at < a) env = (int)(at * 1000 / a);
    else env = 1000 - (int)MIN(400, (at - a) * 400 / (rate * 2));
    if (n->len > r && at > n->len - r) env = env * (int)(n->len - at) / (int)r;
    return s * env / 1000;
}

int tune_render(int16_t *out, int frames) {
    tune_t *t = playing;
    if (!t) return 0;
    uint32_t rate = audio_rate();
    int n = 0, peak = 0;
    for (; n < frames && pos < t->total; n++, pos++) {
        int mixv = 0;
        for (int k = 0; k < t->ntracks; k++) {
            track_t *tr = &t->tracks[k];
            while (tr->cur < tr->n && tr->notes[tr->cur].start + tr->notes[tr->cur].len <= pos) tr->cur++;
            if (tr->cur >= tr->n) continue;
            note_t *nt = &tr->notes[tr->cur];
            if (pos < nt->start) continue;
            int v = voice(tr, nt, pos - nt->start, rate);
            mixv += k == 0 ? v / 3 : v / 4;
        }
        if (mixv > 32767) mixv = 32767;
        if (mixv < -32768) mixv = -32768;
        out[n * 2] = out[n * 2 + 1] = (int16_t)mixv;
        int av = mixv < 0 ? -mixv : mixv;
        if (av > peak) peak = av;
    }
    level = peak * 100 / 16000;
    if (level > 100) level = 100;
    if (pos >= t->total) playing = 0;
    return n;
}

/* restart t silently at the given position (used to resume after a pause) */
void tune_seek(tune_t *t, uint32_t ms) {
    playing = t;
    pos = 0;
    for (int i = 0; i < t->ntracks; i++) { t->tracks[i].cur = 0; t->tracks[i].phase = 0; }
    static int16_t scratch[2048];
    uint32_t frames = (uint32_t)((uint64_t)ms * audio_rate() / 1000);
    while (frames && playing) { int k = (int)MIN(frames, 1024u); tune_render(scratch, k); frames -= (uint32_t)k; }
    playing = t;
}
