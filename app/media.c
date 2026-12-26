// Pictures and sound for the preview: looks up converted frames, blends transitions and mixes audio.
// The export uses the same mixer, so what you hear is what you get.
#include "host.h"

#define SLOTS 1024
#define PEAK 480

typedef struct {
    const u8 *view; size_t view_len; uint64_t *off; int frames;
    const int16_t *snd; size_t snd_len; i64 samples; u8 *peaks;
} Media;
static Media media[SLOTS];

typedef struct { int slot; i64 src, at, n; float g0, g1; } Sound;
static Sound *list, *next_list; static int list_n, next_n, next_cap;
static i64 mix_pos, play_from; static int playing; static double play_clock;

static void drop(Media *m) {
    if (m->view) host_unmap(m->view, m->view_len);
    if (m->snd) host_unmap((const u8 *)m->snd, m->snd_len);
    free(m->off); free(m->peaks);
    memset(m, 0, sizeof *m);
}

// ---- decoded pictures, a few of the latest ----
typedef struct { int slot, frame, w, h; u8 *px; unsigned used; } Shot;
static Shot shots[4]; static unsigned tick;
#define SHOT_BYTES (1024 * 1024 * 4)

static Shot *shot(int slot, i64 frame) {
    if (slot < 0 || slot >= SLOTS || media[slot].frames <= 0) return NULL;
    Media *m = &media[slot];
    if (frame < 0) frame = 0;
    if (frame >= m->frames) frame = m->frames - 1;
    Shot *s = &shots[0];
    for (int i = 0; i < 4; i++) {
        if (shots[i].px && shots[i].slot == slot && shots[i].frame == frame) { shots[i].used = ++tick; return &shots[i]; }
        if (shots[i].used < s->used) s = &shots[i];
    }
    if (!s->px && !(s->px = malloc(SHOT_BYTES))) return NULL;
    s->slot = -1; s->used = ++tick;
    if (!host_jpeg(m->view + m->off[frame], (size_t)(m->off[frame + 1] - m->off[frame]), s->px, SHOT_BYTES, &s->w, &s->h)) return NULL;
    s->slot = slot; s->frame = (int)frame;
    return s;
}

void papercut_unload(void) {
    host_lock(); list_n = 0; host_unlock();
    for (int i = 0; i < SLOTS; i++) drop(&media[i]);
    for (int i = 0; i < 4; i++) shots[i].slot = -1;
}

// Where each picture starts. ffmpeg wrote the sizes down; without them, look for the markers.
static int find_frames(Media *m, const char *dir) {
    char path[4400]; size_t cap = 1024, n = 0; uint64_t at = 0;
    m->off = malloc((cap + 1) * sizeof *m->off);
    snprintf(path, sizeof path, "%s/view.txt", dir);
    FILE *f = host_open(path, "rb"); unsigned long long size;
    #define ADD(x) do { if (n + 1 >= cap) { cap *= 2; uint64_t *o = realloc(m->off, (cap + 1) * sizeof *o); if (!o) { if (f) fclose(f); return 0; } m->off = o; } m->off[n++] = (x); } while (0)
    if (!m->off) { if (f) fclose(f); return 0; }
    while (f && fscanf(f, "%llu", &size) == 1) { ADD(at); at += size; }
    if (f) { fclose(f); f = NULL; }
    if (!n || at != m->view_len) {
        n = 0; const u8 *p = m->view, *end = p + m->view_len;
        while (p + 1 < end && (p = memchr(p, 0xFF, (size_t)(end - p - 1)))) { if (p[1] == 0xD8) ADD((uint64_t)(p - m->view)); p++; }
    }
    #undef ADD
    m->off[n] = m->view_len; m->frames = (int)n;
    return (int)n;
}

// Opens the converted files in `dir`. 1 if there is a picture, 2 if there is sound, 3 for both.
int papercut_load(int slot, const u8 *d, size_t dn) {
    if (slot < 0 || slot >= SLOTS) return 0;
    char *dir = text(d, dn), path[4400]; Media m = {0}; int got = 0;
    if (!dir) return 0;
    snprintf(path, sizeof path, "%s/view.mjpg", dir);
    if ((m.view = host_map(path, &m.view_len)) && find_frames(&m, dir)) got |= 1;
    snprintf(path, sizeof path, "%s/sound.pcm", dir);
    if ((m.snd = (const int16_t *)host_map(path, &m.snd_len)) && (m.samples = (i64)(m.snd_len / 4)) > 0) {
        got |= 2; i64 n = m.samples / PEAK + 1;
        if ((m.peaks = calloc(1, (size_t)n)))
            for (i64 i = 0; i < m.samples * 2; i++) { int v = abs(m.snd[i]) >> 7; if (v > 255) v = 255; u8 *p = &m.peaks[i / 2 / PEAK]; if (v > *p) *p = (u8)v; }
    }
    free(dir);
    host_lock(); Media old = media[slot]; media[slot] = m; host_unlock();
    drop(&old);
    for (int i = 0; i < 4; i++) if (shots[i].slot == slot) shots[i].slot = -1;
    return got;
}
i64 papercut_frames(int slot) { return slot < 0 || slot >= SLOTS ? 0 : media[slot].frames; }
i64 papercut_samples(int slot) { return slot < 0 || slot >= SLOTS ? 0 : media[slot].samples; }

// The loudest moment in a stretch of sound, 0 to 255.
int papercut_peak(int slot, i64 from, i64 n) {
    if (slot < 0 || slot >= SLOTS || !media[slot].peaks) return 0;
    Media *m = &media[slot]; int top = 0;
    if (from < 0) { n += from; from = 0; }
    if (from + n > m->samples) n = m->samples - from;
    if (n <= 0) return 0;
    for (i64 i = from / PEAK; i <= (from + n - 1) / PEAK; i++) if (m->peaks[i] > top) top = m->peaks[i];
    return top;
}

// ---- blending, with the same formulas as ffmpeg's xfade, whose progress runs from 1 down to 0 ----
static float smooth(float a, float b, float x) { float t = (x - a) / (b - a); t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3 - 2 * t); }

static void lay(u8 *out, int w, int h, Shot *s) {
    for (i64 i = 0; i < (i64)w * h; i++) ((uint32_t *)out)[i] = 0xFF000000u;
    if (!s) return;
    int cw = s->w < w ? s->w : w, ch = s->h < h ? s->h : h, dx = (w - cw) / 2, dy = (h - ch) / 2, sx = (s->w - cw) / 2, sy = (s->h - ch) / 2;
    for (int y = 0; y < ch; y++) memcpy(out + ((size_t)(y + dy) * w + dx) * 4, s->px + ((size_t)(y + sy) * s->w + sx) * 4, (size_t)cw * 4);
}

// Draws one picture of the edit. `done` is how much of the transition is over, from 0 to 1.
int papercut_compose(int w, int h, int a, i64 af, int b, i64 bf, int join, float done, u8 *out, size_t cap) {
    if (w <= 0 || h <= 0 || cap < (size_t)w * h * 4) return 0;
    if (!join) { lay(out, w, h, shot(a, af)); return 1; }
    static u8 *second; static size_t second_n;
    size_t n = (size_t)w * h * 4;
    if (second_n < n) { u8 *p = realloc(second, n); if (!p) return 0; second = p; second_n = n; }
    lay(out, w, h, shot(a, af));
    lay(second, w, h, shot(b, bf));
    float p = 1 - done;
    if (join == 3) {
        int z = (int)(w * p);
        for (int y = 0; y < h; y++) if (z + 1 < w) memcpy(out + ((size_t)y * w + z + 1) * 4, second + ((size_t)y * w + z + 1) * 4, (size_t)(w - z - 1) * 4);
        return 1;
    }
    float ka = p, kb = 1 - p;
    if (join == 2) { ka = p * smooth(0.8f, 1, p); kb = (1 - p) * (1 - smooth(0.2f, 1, p)); }
    int ia = (int)(ka * 256 + 0.5f), ib = (int)(kb * 256 + 0.5f);
    for (size_t i = 0; i < n; i++) { int v = (out[i] * ia + second[i] * ib) >> 8; out[i] = (u8)(v > 255 ? 255 : v); }
    for (size_t i = 3; i < n; i += 4) out[i] = 255;
    return 1;
}

// ---- sound ----
void papercut_mix_begin(void) { next_n = 0; }
void papercut_mix_add(int slot, i64 src, i64 at, i64 n, float g0, float g1) {
    if (next_n == next_cap) { int c = next_cap ? next_cap * 2 : 64; Sound *l = realloc(next_list, (size_t)c * sizeof *l); if (!l) return; next_list = l; next_cap = c; }
    next_list[next_n++] = (Sound){slot, src, at, n, g0, g1};
}
void papercut_mix_commit(void) {
    Sound *l = malloc((size_t)(next_n ? next_n : 1) * sizeof *l);
    if (!l) return;
    if (next_n) memcpy(l, next_list, (size_t)next_n * sizeof *l);
    host_lock(); Sound *old = list; list = l; list_n = next_n; host_unlock();
    free(old);
}

static void mix(i64 pos, int16_t *out, int n) {
    float sum[2048];
    while (n > 0) {
        int k = n > 1024 ? 1024 : n;
        memset(sum, 0, sizeof sum);
        for (int j = 0; j < list_n; j++) {
            Sound *s = &list[j];
            if (s->at >= pos + k || s->at + s->n <= pos || s->slot < 0 || s->slot >= SLOTS || !media[s->slot].snd) continue;
            const Media *m = &media[s->slot];
            for (int i = 0; i < k; i++) {
                i64 t = pos + i - s->at, src = s->src + t;
                if (t < 0 || t >= s->n || src < 0 || src >= m->samples) continue;
                float g = s->g0 + (s->g1 - s->g0) * (float)((double)t / (double)s->n);
                sum[i * 2] += m->snd[src * 2] * g; sum[i * 2 + 1] += m->snd[src * 2 + 1] * g;
            }
        }
        for (int i = 0; i < k * 2; i++) { float v = sum[i]; out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
        out += k * 2; pos += k; n -= k;
    }
}
void mix_next(int16_t *out, int n) { host_lock(); mix(mix_pos, out, n); mix_pos += n; host_unlock(); }

void papercut_stop(void) { if (playing) { playing = 0; host_audio_stop(); } }
void papercut_play(i64 sample) {
    papercut_stop();
    mix_pos = play_from = sample; playing = 1; play_clock = host_seconds();
    host_audio_start();
}
// The sample being heard now, or -1 when nothing plays.
i64 papercut_playhead(void) {
    if (!playing) return -1;
    i64 n = host_audio_played();
    return play_from + (n >= 0 ? n : (i64)((host_seconds() - play_clock) * RATE));
}

// Writes the whole mix as plain 16-bit stereo.
int papercut_mix_save(const u8 *p, size_t pn, i64 total) {
    char *path = text(p, pn); if (!path) return 0;
    FILE *f = host_open(path, "wb"); free(path);
    if (!f) return 0;
    int16_t buf[8192]; int ok = 1;
    for (i64 at = 0; at < total && ok; at += 4096) {
        int n = total - at < 4096 ? (int)(total - at) : 4096;
        host_lock(); mix(at, buf, n); host_unlock();
        ok = fwrite(buf, 4, (size_t)n, f) == (size_t)n;
    }
    return !fclose(f) && ok;
}
