/*
 * zzbus - how fast the 68k reaches an RTG card's memory, and what the card
 * does itself. A test tool, not shipped.
 *
 *   zzbus [W=<width>] [H=<height>] [PPA] [VEC]
 *
 * A bitmap like the Workbench screen's (so on the card, in its pixels) is
 * allocated, W x H (default 640 x 480), never shown. Timed, each a few
 * times, best kept:
 *   - CPU writes into it, locked (LockBitMapTags): CopyMem from fast RAM,
 *     a long loop, a word loop; CPU reads back: CopyMem, a long loop
 *   - the same copies within fast RAM (the CPU's own speed, to compare)
 *   - WritePixelArray RGB24 from fast RAM, ReadPixelArray RGB24,
 *     FillPixelArray, BltBitMap card to card
 * VEC prints cybergraphics.library's version and where its v43+ entries
 * (WritePixelArrayAlpha, ProcessPixelArray, BltBitMapAlpha...) point.
 * PPA also times ProcessPixelArray(POP_DARKEN) on the bitmap and checks a
 * pixel changed (only if the library is v43 or later).
 * Copyright (c) 2026 Brian King, MIT
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/libraries.h>
#include <devices/timer.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/cybergraphics.h>
#include <proto/timer.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

struct Device *TimerBase;
struct Library *CyberGfxBase;
static struct timerequest tr;

/* Each step written to Work:zzbus.log as it begins (opened, written,
 * closed: a local disk, so a hang shows where it happened) */
static ULONG us_now(void);
static void step(const char *what)
{
    BPTR f = Open((CONST_STRPTR)"Work:zzbus.log", MODE_READWRITE);
    char line[120];
    if (!f)
        return;
    Seek(f, 0, OFFSET_END);
    sprintf(line, "%10lu %s\n", us_now() / 1000, what);
    Write(f, line, strlen(line));
    Close(f);
}

static ULONG us_now(void)
{
    struct timeval tv;
    GetSysTime(&tv);
    return tv.tv_secs * 1000000 + tv.tv_micro;
}

/* ProcessPixelArray, LVO -228 (cybergraphics v43+, MorphOS/AROS): the
 * RastPort in a0 (and a1, as some builds take it there) */
static void ppa(struct RastPort *rp, ULONG x, ULONG y, ULONG w, ULONG h, ULONG op, LONG v)
{
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    register struct RastPort *a0 __asm("a0") = rp;
    register struct RastPort *a1 __asm("a1") = rp;
    register ULONG d0 __asm("d0") = x, d1 __asm("d1") = y, d2 __asm("d2") = w, d3 __asm("d3") = h,
                   d4 __asm("d4") = op;
    register LONG d5 __asm("d5") = v;
    register APTR a2 __asm("a2") = NULL;
    __asm volatile("jsr a6@(-228:W)"
                   : "+r"(d0), "+r"(d1), "+r"(a0), "+r"(a1)
                   : "r"(a6), "r"(d2), "r"(d3), "r"(d4), "r"(d5), "r"(a2)
                   : "cc", "memory");
}

/* Results kept, printed only when no bitmap is locked: output goes to a
 * file that may be on the network, and on a ZZ9000 the network is the
 * card's own (a lock held while writing it hung 1.0 on the A3000) */
static struct { const char *what; ULONG bytes, us; } res[32];
static int nres;

static void rate(const char *what, ULONG bytes, ULONG us)
{
    step(what);
    if (nres < 32) {
        res[nres].what = what;
        res[nres].bytes = bytes;
        res[nres].us = us;
        nres++;
    }
}

static void flush_rates(void)
{
    int i;
    for (i = 0; i < nres; i++)
        printf("  %-44s %7lu us  %6lu KB/s\n", res[i].what, res[i].us,
               res[i].us ? (ULONG)((double)res[i].bytes * 1000000.0 / res[i].us / 1024) : 0);
    nres = 0;
    fflush(stdout);
}

#define RUNS 3
#define BEST(...) ({ ULONG _b = ~0UL, _i; for (_i = 0; _i < RUNS; _i++) { ULONG _t = us_now(); __VA_ARGS__; _t = us_now() - _t; if (_t < _b) _b = _t; } _b; })

int main(int argc, char **argv)
{
    ULONG w = 640, h = 480, bpr = 0, bpp = 0, fmt = 0, bytes, i, n;
    BOOL do_ppa = FALSE, do_vec = FALSE, do_word = FALSE, no_cm = FALSE, no_ll = FALSE;
    struct Screen *wb;
    struct BitMap *bm, *bm2;
    struct RastPort rp;
    APTR lk, base = NULL;
    UBYTE *fast, *fast2, *rgb;
    int a;
    for (a = 1; a < argc; a++) {
        if (!strncmp(argv[a], "W=", 2)) w = atoi(argv[a] + 2);
        else if (!strncmp(argv[a], "H=", 2)) h = atoi(argv[a] + 2);
        else if (!strcmp(argv[a], "PPA")) do_ppa = TRUE;
        else if (!strcmp(argv[a], "VEC")) do_vec = TRUE;
        else if (!strcmp(argv[a], "WORD")) do_word = TRUE;
        else if (!strcmp(argv[a], "NOCM")) no_cm = TRUE;     /* (to narrow the WORD hang) */
        else if (!strcmp(argv[a], "NOLL")) no_ll = TRUE;
    }
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)&tr, 0))
        return 20;
    TimerBase = tr.tr_node.io_Device;
    if (!(CyberGfxBase = OpenLibrary((CONST_STRPTR)"cybergraphics.library", 40))) {
        printf("no cybergraphics.library\n");
        return 20;
    }
    step("start: cybergraphics opened");
    printf("zzbus 1.4: cybergraphics.library %u.%u\n", CyberGfxBase->lib_Version, CyberGfxBase->lib_Revision);
    if (do_vec) {
        static const struct { const char *n; WORD lvo; } v[] = {
            { "WritePixelArray", -126 }, { "FillPixelArray", -150 }, { "LockBitMapTagList", -168 },
            { "UnLockBitMapTagList", -180 }, { "ExtractColor", -186 }, { "(-192)", -192 },
            { "WriteLUTPixelArray", -198 }, { "(-204)", -204 }, { "(-210)", -210 },
            { "WritePixelArrayAlpha", -216 }, { "BltTemplateAlpha", -222 }, { "ProcessPixelArray", -228 },
            { "BltBitMapAlpha", -234 }, { "BltBitMapRastPortAlpha", -240 }, { "(-246)", -246 },
            { "ScalePixelArrayAlpha", -252 } };
        printf("library negsize %u\n", CyberGfxBase->lib_NegSize);
        for (i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
            UWORD *p = (UWORD *)((UBYTE *)CyberGfxBase + v[i].lvo);
            if ((ULONG)(-v[i].lvo) > CyberGfxBase->lib_NegSize) {
                printf("  %-24s %4d  (past the table)\n", v[i].n, v[i].lvo);
                continue;
            }
            printf("  %-24s %4d  %04x %08lx\n", v[i].n, v[i].lvo, p[0], *(ULONG *)(p + 1));
        }
    }
    step("LockPubScreen");
    if (!(wb = LockPubScreen(NULL)))
        return 20;
    step("AllocBitMap x2");
    bm = AllocBitMap(w, h, GetBitMapAttr(wb->RastPort.BitMap, BMA_DEPTH), BMF_MINPLANES,
                     wb->RastPort.BitMap);
    bm2 = AllocBitMap(w, h, GetBitMapAttr(wb->RastPort.BitMap, BMA_DEPTH), BMF_MINPLANES,
                      wb->RastPort.BitMap);
    UnlockPubScreen(NULL, wb);
    if (!bm || !bm2 || !GetCyberMapAttr(bm, CYBRMATTR_ISCYBERGFX)) {
        printf("no card bitmap\n");
        return 20;
    }
    step("allocated; LockBitMapTags (info)");
    InitRastPort(&rp);
    rp.BitMap = bm;
    lk = LockBitMapTags(bm, LBMI_BASEADDRESS, (ULONG)&base, LBMI_BYTESPERROW, (ULONG)&bpr,
                        LBMI_BYTESPERPIX, (ULONG)&bpp, LBMI_PIXFMT, (ULONG)&fmt, TAG_DONE);
    if (lk)
        UnLockBitMap(lk);
    step("info lock released");
    bytes = bpr * h;
    printf("bitmap %lu x %lu, format %lu, %lu bytes a pixel, %lu a row, at %08lx (%lu KB)\n",
           w, h, fmt, bpp, bpr, (ULONG)base, bytes / 1024);
    fflush(stdout);
    fast = AllocVec(bytes, MEMF_FAST | MEMF_CLEAR);
    fast2 = AllocVec(bytes, MEMF_FAST | MEMF_CLEAR);
    rgb = AllocVec(w * h * 3, MEMF_FAST | MEMF_CLEAR);
    if (!fast || !fast2 || !rgb || !lk) {
        printf("no memory, or the bitmap could not be locked\n");
        return 20;
    }
    for (i = 0; i < bytes; i++)
        fast[i] = (UBYTE)(i * 7);
    for (i = 0; i < w * h * 3; i++)
        rgb[i] = (UBYTE)(i * 13);
    n = bytes / 4;
    printf("CPU, fast RAM only (best of %d):\n", RUNS);
    fflush(stdout);
    rate("CopyMem fast -> fast", bytes, BEST(CopyMem(fast, fast2, bytes)));
    rate("long loop fast -> fast", bytes, BEST({ ULONG *s = (ULONG *)fast, *d = (ULONG *)fast2, k; for (k = 0; k < n; k++) d[k] = s[k]; }));
    flush_rates();
    printf("CPU into the card's memory (locked):\n");
    fflush(stdout);
    step("LockBitMapTags (writes)");
    lk = LockBitMapTags(bm, LBMI_BASEADDRESS, (ULONG)&base, TAG_DONE);
    step(base ? "locked, base set" : "locked, base NULL");
    if (!base) { if (lk) UnLockBitMap(lk); printf("no base address\n"); return 20; }
    step("about to: CopyMem fast -> card");
    if (!no_cm)
        rate("CopyMem fast -> card", bytes, BEST(CopyMem(fast, base, bytes)));
    if (!no_ll)
        rate("long loop fast -> card", bytes, BEST({ ULONG *s = (ULONG *)fast, *d = (ULONG *)base, k; for (k = 0; k < n; k++) d[k] = s[k]; }));
    if (do_word)
        step("about to: word loop fast -> card");
    if (do_word)            /* (16-bit writes hung zzbus 1.2 on the A3000: only when asked) */
        rate("word loop fast -> card", bytes, BEST({ UWORD *s = (UWORD *)fast, *d = (UWORD *)base; ULONG k; for (k = 0; k < n * 2; k++) d[k] = s[k]; }));
    rate("long fill card (no reads)", bytes, BEST({ ULONG *d = (ULONG *)base, k; for (k = 0; k < n; k++) d[k] = k; }));
    rate("CopyMem card -> fast", bytes, BEST(CopyMem(base, fast2, bytes)));
    rate("long loop card -> fast", bytes, BEST({ ULONG *s = (ULONG *)base, *d = (ULONG *)fast2, k; for (k = 0; k < n; k++) d[k] = s[k]; }));
    UnLockBitMap(lk);
    step("unlocked");
    flush_rates();
    printf("Through cybergraphics (%lu x %lu):\n", w, h);
    fflush(stdout);
    step("about to: WritePixelArray");
    rate("WritePixelArray RGB24 fast -> card", w * h * 3, BEST(WritePixelArray(rgb, 0, 0, w * 3, &rp, 0, 0, w, h, RECTFMT_RGB)));
    rate("ReadPixelArray card -> RGB24 fast", w * h * 3, BEST(ReadPixelArray(rgb, 0, 0, w * 3, &rp, 0, 0, w, h, RECTFMT_RGB)));
    rate("FillPixelArray", bytes, BEST(FillPixelArray(&rp, 0, 0, w, h, 0x336699)));
    step("about to: BltBitMap");
    rate("BltBitMap card -> card", bytes, BEST({ BltBitMap(bm2, 0, 0, bm, 0, 0, w, h, 0xC0, 0xFF, NULL); WaitBlit(); }));
    flush_rates();
    if (do_ppa) {
        if (CyberGfxBase->lib_Version < 43 || CyberGfxBase->lib_NegSize < 228) {
            printf("ProcessPixelArray: not in this library (v%u, table %u bytes)\n",
                   CyberGfxBase->lib_Version, CyberGfxBase->lib_NegSize);
        } else {
            ULONG before, after;
            FillPixelArray(&rp, 0, 0, w, h, 0xC0C0C0);
            before = ReadRGBPixel(&rp, w / 2, h / 2);
            {
                ULONG t = us_now();
                ppa(&rp, 0, 0, w, h, 1 /* POP_DARKEN */, 128);
                WaitBlit();
                t = us_now() - t;
                after = ReadRGBPixel(&rp, w / 2, h / 2);
                rate("ProcessPixelArray POP_DARKEN 128", bytes, t);
                flush_rates();
                printf("  a pixel: %06lx before, %06lx after (%s)\n", before & 0xFFFFFF, after & 0xFFFFFF,
                       (before & 0xFFFFFF) != (after & 0xFFFFFF) ? "changed: it works" : "unchanged: not done");
            }
        }
    }
    step("freeing");
    FreeVec(fast);
    FreeVec(fast2);
    FreeVec(rgb);
    WaitBlit();
    FreeBitMap(bm);
    FreeBitMap(bm2);
    CloseLibrary(CyberGfxBase);
    step("done");
    CloseDevice((struct IORequest *)&tr);
    return 0;
}
