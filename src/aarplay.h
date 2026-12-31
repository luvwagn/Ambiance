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

/* Push mode (ambaudio.elf protocol 5): a server's file, its bytes from the
 * playback process's own connection, handed to the ARM as it asks. */
#define AAC_FEED_FAILED (-1)        /* AAR_E_IO: the fetch failed */

struct AacFeed {
    /* Up to max bytes that have come, without waiting: how many (0 none
     * yet), or -1 at the end of this fetch (*status 0 the file's end, else
     * AAC_FEED_FAILED). */
    LONG (*take)(UBYTE *dst, ULONG max, LONG *status);
    /* Wait for any of sigs, or (bytes TRUE) the connection's next bytes, a
     * short while at most: the signals that came. */
    ULONG (*wait)(ULONG sigs, BOOL bytes);
    /* The file again, from offset (a Range request): FALSE failed. */
    BOOL (*from)(ULONG offset);
};

/* As aac_open, the file's bytes from feed (size: its length, 0 unknown,
 * then only ADTS opens). The connection is open at the file's start. */
struct AacPlay *aac_open_push(const struct AacFeed *feed, ULONG size, ULONG start_ms, ULONG div,
                              BOOL mono, struct AacInfo *info, ULONG extra, void (*idle)(ULONG got),
                              volatile BOOL *quit, char *err, LONG errmax);

/* The signals that wake it while it waits, from now on (AHI's hook takes
 * its own signal once the sound has started). */
void aac_wake_on(struct AacPlay *p, ULONG extra);

/* Up to max bytes of S16BE frames (whole frames), waiting for some: bytes,
 * 0 at the end (or quit), -1 an error (err says it). */
LONG aac_read(struct AacPlay *p, UBYTE *dst, ULONG max, char *err, LONG errmax);

/* The app asked to quit, served until it has, everything given back. */
void aac_close(struct AacPlay *p);

/* Gapless: p kept loaded after its track (instead of aac_close), the next
 * aac_open or aac_open_push of this process opening in it; aac_release
 * quits it (the process's end, or a track not for the ARM). */
void aac_keep(struct AacPlay *p);
void aac_release(void);

#endif
