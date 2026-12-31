/*
 * aarplay: AAC played through ambaudio.elf, an AAR app on the ZZ9000's ARM
 * (extras/ambaudio). The app opens the file itself (its reads served here
 * with AAR's aar_serve) and puts PCM in a ring in the card's memory, which
 * the playback process reads into its FIFO, as FLAC's decoder's output.
 *
 * Copyright (c) 2026 Brian King, MIT
 */
#ifndef AARPLAY_H
#define AARPLAY_H

#include <exec/types.h>

/* At start (any task): AAC can be played here: aar.library opens with an
 * API it speaks, and PROGDIR:Libs/ambaudio.elf is an app it would run.
 * why: for the log, either way. */
BOOL aac_probe(char *why, LONG max);

/* What OPENED said of a track */
struct AacInfo {
    ULONG rate;                 /* the ring's frames a second (the track's divided) */
    ULONG channels;             /* the ring's: 1 or 2 */
    ULONG src_rate;             /* the track's */
    ULONG src_channels;
    ULONG len_ms;               /* 0 unknown (ADTS) */
    ULONG bitrate;              /* bit/s, 0 unknown */
};

struct AacPlay;

/* The playback process: the app loaded and started, path opened from
 * start_ms in, its ring asked for at the track's rate divided by div (1, 2,
 * 4), mono if asked, 16-bit. While it waits, signals in extra (and the
 * serve's) wake it and idle(got) is called with them; *quit set stops it.
 * NULL: err says why. */
struct AacPlay *aac_open(const char *path, ULONG start_ms, ULONG div, BOOL mono, struct AacInfo *info,
                         ULONG extra, void (*idle)(ULONG got), volatile BOOL *quit, char *err,
                         LONG errmax);

/* The signals that wake it while it waits, from now on (AHI's hook takes
 * its own signal once the sound has started). */
void aac_wake_on(struct AacPlay *p, ULONG extra);

/* Up to max bytes of S16BE frames (whole frames), waiting for some: bytes,
 * 0 at the end (or quit), -1 an error (err says it). */
LONG aac_read(struct AacPlay *p, UBYTE *dst, ULONG max, char *err, LONG errmax);

/* The app asked to quit, served until it has, everything given back. */
void aac_close(struct AacPlay *p);

#endif
