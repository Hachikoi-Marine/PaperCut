// What media.c needs from the system, done by host_win.c on Windows and host_linux.c on Linux.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int64_t i64;
typedef uint8_t u8;

#define RATE 48000

// Text from Blood isn't zero-terminated. Free the copy.
static inline char *text(const u8 *s, size_t n) { char *t = malloc(n + 1); if (t) { memcpy(t, s, n); t[n] = 0; } return t; }

// Maps a file to read. NULL if it is missing or empty.
const u8 *host_map(const char *path, size_t *len);
void host_unmap(const u8 *p, size_t len);
FILE *host_open(const char *path, const char *mode);
// Decodes a JPEG to RGBA, at most `cap` bytes.
int host_jpeg(const u8 *data, size_t len, u8 *out, size_t cap, int *w, int *h);
void host_lock(void);
void host_unlock(void);
double host_seconds(void);
// Plays what mix() gives until told to stop. host_audio_played counts what has been heard, or is -1
// when there is no sound device.
void host_audio_start(void);
void host_audio_stop(void);
i64 host_audio_played(void);

// media.c: fills `out` with the next `n` stereo samples.
void mix_next(int16_t *out, int n);
