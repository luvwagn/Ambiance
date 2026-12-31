/*
 * Ambiance - AAC decoded by the 680x0 itself: ambaac.library (FAAD2's
 * fixed point, 68020 and up) or ambaacfpu.library (its floating point, a
 * 68040 or 68060 with an FPU, or an emulator's), both in Ambiance's Libs
 * (extras/aac68k: github.com/luvwagn/aac.library, GPL; opened at run time,
 * nothing of them linked here).
 * Copyright (c) 2026 Brian King, MIT licence
 *
 * Only where it keeps up: a real 68060 at 50 MHz probably does not, an
 * emulator's JIT or a PiStorm (Emu68) does. Whether it does is measured
 * once a run (aac68k_probe): an Amiga plex_tier() puts below tier 1 is
 * not tried at all (a 68020 or 68030 at its own speed); otherwise the
 * libraries decode the same short stretch of 44.1 kHz stereo (AAC-LC at
 * 128 kbit/s, extras/aac68k/tests/fixtures/lc44s.aac's first frames, from
 * memory through the library's hook) and the faster is kept if it takes
 * at most half the time the sound lasts. The ZZ9000's ARM (aarplay.c),
 * where there is one, is used instead and this is never tried.
 */
#include <string.h>
#include <stdio.h>
#include <exec/types.h>
#include <exec/execbase.h>
#include <utility/hooks.h>
#include <proto/exec.h>
#include <devices/timer.h>
#include "amb.h"
#include "aac68k.h"

#include <libraries/ambaac.h>
#include <proto/ambaac.h>

extern struct ExecBase *SysBase;
struct Library *AacBase;                    /* (the stream process's, while it plays) */

#include "aacprobe.h"                       /* build/: aacprobe[], aacprobe_frames */

static const char *lib_name;                /* the one to use; NULL: none */
static ULONG speed_x10;                     /* the sound's time over the decoding's, x10 */

/* the probe's bytes, from memory, through the library's hook */
struct Mem {
    const UBYTE *p;
    LONG len, pos;
};

static ULONG mem_hook(struct Hook *h __asm("a0"), APTR obj __asm("a2"),
                      struct AacAccess *a __asm("a1"))
{
    struct Mem *m = (struct Mem *)obj;
    LONG n;
    (void)h;
    switch (a->aa_Op) {
    case AAC_ACCESS_READ:
        n = m->len - m->pos;
        if (n > a->aa_Length)
            n = a->aa_Length;
        if (n < 0)
            n = 0;
        CopyMem((APTR)(m->p + m->pos), a->aa_Buffer, (ULONG)n);
        m->pos += n;
        return (ULONG)n;
    case AAC_ACCESS_SEEK:
        if (a->aa_Position < 0 || a->aa_Position > m->len)
            return (ULONG)-1;
        m->pos = a->aa_Position;
        return (ULONG)m->pos;
    case AAC_ACCESS_SIZE:
        return (ULONG)m->len;
    }
    return (ULONG)-1;
}

/* name's microseconds for the probe's sound after its first frames (the
 * tables made, the first frame held back), and the sound's own
 * microseconds in *sound_us; 0 if it could not decode it */
static ULONG time_lib(const char *name, ULONG *sound_us)
{
    static WORD buf[2 * 1024];
    struct Mem m;
    struct Hook h;
    struct AacStreamInfo info;
    APTR dec;
    ULONG hz = 0, t0 = 0, us = 0, frames = 0;
    LONG n, k = 0;
    *sound_us = 0;
    if (!(AacBase = amb_open_own_lib(name, AACVERSION)))
        return 0;
    m.p = aacprobe;
    m.len = sizeof(aacprobe);
    m.pos = 0;
    memset(&h, 0, sizeof(h));
    h.h_Entry = (HOOKFUNC)(APTR)mem_hook;
    if ((dec = AacOpen(NULL, &h, &m, 0, &info))) {
        while ((n = AacRead(dec, buf, 1024)) > 0) {
            if (++k == 1) {
                t0 = time_ticks(&hz);       /* timed from the second block on */
                continue;
            }
            frames += (ULONG)n;
            if (hz) {
                ULONG spent = (ULONG)((unsigned long long)(time_ticks(&hz) - t0) * 1000000ULL / hz);
                /* far too slow already: no need to see the rest */
                if (spent > 4 * (ULONG)((unsigned long long)frames * 1000000ULL / info.ai_Rate) &&
                    spent > 200000)
                    break;
            }
        }
        if (frames && hz && info.ai_Rate) {
            us = (ULONG)((unsigned long long)(time_ticks(&hz) - t0) * 1000000ULL / hz);
            *sound_us = (ULONG)((unsigned long long)frames * 1000000ULL / info.ai_Rate);
            if (!us)
                us = 1;
        }
        AacClose(dec);
    }
    amb_close_own_lib(&AacBase);
    return us;
}

BOOL aac68k_forced;              /* debug only: ENV Ambiance/TestAAC68k (main.c) */

extern struct Device *TimerBase;    /* debug.c's: time_ticks reads the E clock through it */

/* the E clock for the probe: Ambiance opens timer.device after it, so the
 * probe opens it for itself when it isn't open yet (without a clock every
 * library timed 0, "would not decode": Brian's A3000, 31 Dec 2026) */
static struct MsgPort *tport;
static struct timerequest *treq;

static BOOL clock_own(void)
{
    if (TimerBase)
        return FALSE;
    if (!(tport = CreateMsgPort()))
        return FALSE;
    if ((treq = (struct timerequest *)CreateIORequest(tport, sizeof(*treq))) &&
        !OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)treq, 0)) {
        TimerBase = treq->tr_node.io_Device;
        return TRUE;
    }
    if (treq)
        DeleteIORequest((struct IORequest *)treq);
    DeleteMsgPort(tport);
    treq = NULL;
    tport = NULL;
    return FALSE;
}

static void clock_give_back(BOOL own)
{
    if (!own)
        return;
    TimerBase = NULL;
    CloseDevice((struct IORequest *)treq);
    DeleteIORequest((struct IORequest *)treq);
    DeleteMsgPort(tport);
    treq = NULL;
    tport = NULL;
}

static BOOL probe_(char *why, LONG max);

BOOL aac68k_probe(char *why, LONG max)
{
    BOOL own = clock_own(), r = probe_(why, max);
    clock_give_back(own);
    return r;
}

static BOOL probe_(char *why, LONG max)
{
    ULONG fu = 0, iu = 0, fs = 0, is = 0, us, sound;
    const char *best;
    BOOL fpu;
    lib_name = NULL;
    speed_x10 = 0;
    if (!(SysBase->AttnFlags & AFF_68020)) {
        amb_strlcpy(why, "needs a 68020 or better", max);
        return FALSE;
    }
    if (plex_tier() < 1 && !aac68k_forced) {
        amb_strlcpy(why, "this Amiga is too slow for it (not tried)", max);
        return FALSE;
    }
    /* both, where there is a 68040/68060's FPU (on a real 68060 at 50 MHz,
     * Brian's A3000, 31 Dec 2026: the FPU library 0.75 times as fast as the
     * sound, the fixed-point one 0.12: its 64-bit multiplies are the
     * 68060.library's to emulate) */
    iu = time_lib(AACNAME, &is);
    if ((SysBase->AttnFlags & AFF_FPU40) && (SysBase->AttnFlags & (AFF_68040 | AFF_68060)))
        fu = time_lib(AACFPUNAME, &fs);
    if (!fu && !iu) {
        amb_strlcpy(why, "no ambaac.library in Ambiance's Libs, or it would not decode", max);
        return FALSE;
    }
    fpu = fu && (!iu || (unsigned long long)fu * is <= (unsigned long long)iu * fs);
    best = fpu ? AACFPUNAME : AACNAME;
    us = fpu ? fu : iu;
    sound = fpu ? fs : is;
    speed_x10 = (ULONG)((unsigned long long)sound * 10ULL / us);
    {
        ULONG other = fpu ? iu : fu;
        char o[60];
        if (other)
            snprintf(o, sizeof(o), "%s %lu ms", fpu ? AACNAME : AACFPUNAME, (unsigned long)(other / 1000));
        else
            snprintf(o, sizeof(o), "%s not tried", fpu ? AACNAME : AACFPUNAME);
        snprintf(why, (size_t)max, "%s: %lu.%lu times as fast as the sound (%lu ms for %lu ms; %s)",
                 best, (unsigned long)(speed_x10 / 10), (unsigned long)(speed_x10 % 10),
                 (unsigned long)(us / 1000), (unsigned long)(sound / 1000), o);
    }
    if (speed_x10 < 20) {
        if (aac68k_forced) {
            amb_strlcat(why, ": too slow here, used anyway (TestAAC68k)", max);
            lib_name = best;
            return TRUE;
        }
        amb_strlcat(why, ": too slow here", max);
        return FALSE;
    }
    lib_name = best;
    return TRUE;
}

const char *aac68k_lib(void)
{
    return lib_name;
}

BOOL aac68k_core_only(void)
{
    /* HE-AAC (SBR) costs about twice LC: at its core rate (half) unless
     * there is room for twice the work */
    return speed_x10 < 40;
}

/* ---- playing (the stream process) */
APTR aac68k_open(const char *path, ULONG flags, struct AacStreamInfo *info, char *err, LONG errmax)
{
    return aac68k_open_hook(path, NULL, NULL, flags, info, err, errmax);
}

/* As aac68k_open, its bytes from hook (handle given to it) when hook is
 * not NULL (a server's file: stream.c), path then only for errors */
APTR aac68k_open_hook(const char *path, struct Hook *hook, APTR handle, ULONG flags,
                      struct AacStreamInfo *info, char *err, LONG errmax)
{
    APTR dec;
    memset(info, 0, sizeof(*info));
    if (!lib_name) {
        amb_strlcpy(err, "AAC by the 680x0 is not possible here", errmax);
        return NULL;
    }
    if (!AacBase && !(AacBase = amb_open_own_lib(lib_name, AACVERSION))) {
        snprintf(err, (size_t)errmax, "%s would not open", lib_name);
        return NULL;
    }
    if (!(dec = AacOpen(hook ? NULL : (STRPTR)path, hook, handle, flags, info))) {
        LONG e = info->ai_Error;
        amb_strlcpy(err, e == AACERR_NOMEM ? "Not enough memory for the AAC decoder"
                         : e == AACERR_NOFILE ? "The file could not be opened"
                         : e == AACERR_FORMAT ? "Not AAC in an MP4/M4A or ADTS file"
                         : e == AACERR_CORRUPT ? "The AAC file is damaged"
                         : "The AAC could not be decoded", errmax);
        amb_close_own_lib(&AacBase);
        return NULL;
    }
    return dec;
}

LONG aac68k_read(APTR dec, WORD *buf, LONG frames)
{
    return AacRead(dec, buf, frames);
}

LONG aac68k_seek(APTR dec, ULONG ms)
{
    return AacSeek(dec, ms);
}

void aac68k_close(APTR dec)
{
    if (dec)
        AacClose(dec);
    amb_close_own_lib(&AacBase);
}
