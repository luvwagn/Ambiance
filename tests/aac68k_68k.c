/*
 * aac68k.c run under vamos (a 68020) against ambaac.library: the speed
 * probe (its 24 frames from memory through the library's hook) and a
 * track by name, its samples the same as the library's own test's host
 * build gives (extras/aac68k: build/hostfix's CRC, passed as argv[2]).
 * vamos is no measure of a real 68k's speed: the stubs say tier 1 and a
 * clock that hardly moves, so the probe runs to the end and chooses the
 * library (the integer build: vamos has no FPU's).
 */
#include "../src/amb.h"
#include "../src/aac68k.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <proto/exec.h>
#include <proto/dos.h>

/* what aac68k.c and ownlib.c use from the rest of Ambiance */
const char *amb_tr(const char *s) { return s; }
void amb_log(const char *what, const char *m) { printf("  log: %s: %s\n", what, m); }
int plex_tier(void) { return 1; }
static struct Device test_timer;
struct Device *TimerBase = &test_timer;    /* "open", so aac68k.c doesn't open timer.device */
ULONG time_ticks(ULONG *hz)
{
    static ULONG t;
    *hz = 1000000;
    return t += 1;                          /* (no E-clock here: a clock that hardly moves) */
}

static unsigned long crc_tab[256];

static unsigned long crc_words(unsigned long crc, const WORD *w, long n)
{
    long i;
    for (i = 0; i < n; i++) {
        unsigned char b[2];
        b[0] = (unsigned char)((unsigned short)w[i] >> 8);
        b[1] = (unsigned char)w[i];
        crc = crc_tab[(crc ^ b[0]) & 0xff] ^ (crc >> 8);
        crc = crc_tab[(crc ^ b[1]) & 0xff] ^ (crc >> 8);
    }
    return crc;
}

static WORD buf[2 * 1024];

int main(int argc, char **argv)
{
    char why[200], err[120];
    struct AacStreamInfo in;
    APTR dec;
    unsigned long crc = 0xffffffffUL, frames = 0, want;
    BOOL ok;
    LONG n;
    int i, k, fails = 0;
    if (argc < 3)
        return 20;
    for (i = 0; i < 256; i++) {
        unsigned long c = (unsigned long)i;
        for (k = 0; k < 8; k++)
            c = c & 1 ? 0xedb88320UL ^ (c >> 1) : c >> 1;
        crc_tab[i] = c;
    }
    want = strtoul(argv[2], NULL, 16);
    ok = aac68k_probe(why, sizeof(why));
    printf("probe: %s: %s\n", ok ? "fast enough" : "not used", why);
    if (!ok || !aac68k_lib() || strcmp(aac68k_lib(), AACNAME)) {
        printf("FAIL the probe did not choose %s\n", AACNAME);
        fails++;
    }
    if (!(dec = aac68k_open(argv[1], 0, &in, err, sizeof(err)))) {
        printf("FAIL open: %s\n", err);
        return 20;
    }
    while ((n = aac68k_read(dec, buf, 1024)) > 0) {
        crc = crc_words(crc, buf, n * 2);
        frames += (unsigned long)n;
    }
    aac68k_close(dec);
    crc ^= 0xffffffffUL;
    printf("%s: %lu Hz, %lu frames, crc %08lx (want %08lx)\n", argv[1], (unsigned long)in.ai_Rate,
           frames, crc, want);
    if (crc != want || n < 0) {
        printf("FAIL the track's samples\n");
        fails++;
    }
    if ((dec = aac68k_open("prog:no-such.m4a", 0, &in, err, sizeof(err)))) {
        printf("FAIL a missing file opened\n");
        aac68k_close(dec);
        fails++;
    } else
        printf("missing file: %s\n", err);
    printf(fails ? "%d FAILED\n" : "aac68k tests passed\n", fails);
    return fails ? 20 : 0;
}
