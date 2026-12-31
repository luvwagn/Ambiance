/*
 * aactest - Ambiance's AAC client (src/aarplay.c) on its own, for a real
 * ZZ9000: probes, opens FILE (from START ms), reads the PCM ring to the end
 * as the playback process would (thrown away, or into TO), and says how
 * long it took. A test tool, not shipped.
 *
 *   aactest FILE=<path> [START=<ms>] [DIV=1|2|4] [MONO] [TO=<file>]
 *
 * Copyright (c) 2026 Brian King, MIT
 */
#include <exec/types.h>
#include <dos/dos.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <stdio.h>
#include <string.h>
#include "../../src/aarplay.h"

struct Device *TimerBase;
static struct timerequest tr;

/* what aarplay.c takes from Ambiance (util.c's) */
ULONG time_ms(void)
{
    struct timeval tv;
    GetSysTime(&tv);
    return tv.tv_secs * 1000 + tv.tv_micro / 1000;
}

void amb_strlcpy(char *d, const char *s, LONG n)
{
    if (n <= 0)
        return;
    strncpy(d, s, n - 1);
    d[n - 1] = 0;
}

static volatile BOOL quit;
static ULONG idles;

static void idle(ULONG got)
{
    (void)got;
    idles++;
}

int main(void)
{
    LONG a[6] = { 0 };
    struct RDArgs *rd = ReadArgs((CONST_STRPTR)"FILE/A,START/K/N,DIV/K/N,MONO/S,TO/K", a, NULL);
    char why[200], err[160];
    struct AacInfo in;
    struct AacPlay *p;
    static UBYTE buf[16384];
    ULONG t0, t1, bytes = 0, div = 2, start = 0;
    BPTR out = 0;
    LONG n;
    if (!rd) {
        PrintFault(IoErr(), (CONST_STRPTR)"aactest");
        return 10;
    }
    if (a[1])
        start = *(ULONG *)a[1];
    if (a[2])
        div = *(ULONG *)a[2];
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)&tr, 0))
        return 20;
    TimerBase = tr.tr_node.io_Device;
    printf("probe: %s: %s\n", aac_probe(why, sizeof(why)) ? "yes" : "no", why);
    t0 = time_ms();
    p = aac_open((const char *)a[0], start, div, a[3] != 0, &in, 0, idle, &quit, err, sizeof(err));
    t1 = time_ms();
    if (!p) {
        printf("open: failed in %lu ms: %s\n", (unsigned long)(t1 - t0), err);
        CloseDevice((struct IORequest *)&tr);
        FreeArgs(rd);
        return 10;
    }
    printf("open: %lu ms; track %lu Hz %lu ch, %lu ms, %lu bit/s; ring %lu Hz %lu ch\n",
           (unsigned long)(t1 - t0), (unsigned long)in.src_rate, (unsigned long)in.src_channels,
           (unsigned long)in.len_ms, (unsigned long)in.bitrate, (unsigned long)in.rate,
           (unsigned long)in.channels);
    if (a[4])
        out = Open((CONST_STRPTR)a[4], MODE_NEWFILE);
    while ((n = aac_read(p, buf, sizeof(buf), err, sizeof(err))) > 0) {
        bytes += (ULONG)n;
        if (out)
            Write(out, buf, n);
        if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) {
            quit = TRUE;
            break;
        }
    }
    t1 = time_ms();
    printf("read: %lu bytes (%lu ms of sound) in %lu ms%s%s\n", (unsigned long)bytes,
           (unsigned long)(in.rate ? (bytes / (in.channels * 2)) * 1000 / in.rate : 0),
           (unsigned long)(t1 - t0), n < 0 ? "; error: " : "", n < 0 ? err : "");
    t0 = time_ms();
    aac_close(p);
    printf("close: %lu ms\n", (unsigned long)(time_ms() - t0));
    if (out)
        Close(out);
    CloseDevice((struct IORequest *)&tr);
    FreeArgs(rd);
    return n < 0 ? 10 : 0;
}
