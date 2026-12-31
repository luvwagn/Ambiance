/*
 * zzword - the smallest repro of a hang seen on an A3000 (68060, ZZ9000
 * on Zorro III, PrismRTG): 16-bit CPU writes into a locked RTG bitmap
 * never finish, while 32-bit writes to the same memory do.
 *
 *   zzword [LONG|WORD|BYTE] [TIGHT|COPY] [N=<writes>] [NOLOCK] [CM] [LL] [PAT] [RUNS=<n>]
 *
 * Allocates a 640 x 480 bitmap like the Workbench screen's (on the card;
 * never shown), locks it (LockBitMapTags) and writes N values of the given
 * size (default WORD, 65536 writes) from its base address up, in a plain
 * loop. Progress goes to Work:zzword.log every 4096 writes (a local disk:
 * the network may be the card's own), with the time, so a hang shows how
 * far it got and a slow write shows its speed. NOLOCK takes the base
 * address from a lock and writes after unlocking (to tell the lock from
 * the write).
 *
 * 1.1: zzword WORD alone did not hang (65536 or 307200 writes, Z3 writes
 * "Safe" or "Fast"), but zzbus's word copy did. That loop compiles to a
 * tight 'move.w (a1)+,(a0)+ / dbra' from fast RAM. TIGHT writes with
 * 'move.w d0,(a0)+ / dbra' (back to back, from a register), COPY with
 * 'move.w (a1)+,(a0)+ / dbra' (from fast RAM): 4096 writes a burst, the
 * log written between bursts. LONG with them uses move.l.
 *
 * 1.2: CM first copies the whole bitmap from fast RAM with CopyMem (as
 * zzbus did before its word copy; on a 68060 CopyMem may use move16),
 * LL with a move.l loop, before the writes; each logged.
 *
 * 1.3: PAT fills the source with zzbus's pattern (byte i = i * 7) where
 * it was zeros; RUNS repeats the writes (zzbus timed each test 3 times).
 * Copyright (c) 2026 Brian King, MIT
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <devices/timer.h>
#include <graphics/gfx.h>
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

static ULONG ms_now(void)
{
    struct timeval tv;
    GetSysTime(&tv);
    return tv.tv_secs * 1000 + tv.tv_micro / 1000;
}

static void note(const char *s)
{
    BPTR f = Open((CONST_STRPTR)"Work:zzword.log", MODE_READWRITE);
    char line[160];
    if (!f)
        return;
    Seek(f, 0, OFFSET_END);
    sprintf(line, "%10lu %s\n", ms_now(), s);
    Write(f, line, strlen(line));
    Close(f);
}

int main(int argc, char **argv)
{
    ULONG size = 2, n = 65536, i, t0;
    BOOL nolock = FALSE;
    BOOL cm = FALSE, ll = FALSE, pat = FALSE;
    ULONG runs = 1, r;
    int mode = 0;                           /* 0 spaced, 1 TIGHT, 2 COPY */
    UBYTE *src;
    struct Screen *wb;
    struct BitMap *bm;
    APTR lk;
    volatile UBYTE *base = NULL;
    char m[160];
    int a;
    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "LONG")) size = 4;
        else if (!strcmp(argv[a], "WORD")) size = 2;
        else if (!strcmp(argv[a], "BYTE")) size = 1;
        else if (!strncmp(argv[a], "N=", 2)) n = strtoul(argv[a] + 2, NULL, 0);
        else if (!strcmp(argv[a], "NOLOCK")) nolock = TRUE;
        else if (!strcmp(argv[a], "TIGHT")) mode = 1;
        else if (!strcmp(argv[a], "COPY")) mode = 2;
        else if (!strcmp(argv[a], "CM")) cm = TRUE;
        else if (!strcmp(argv[a], "LL")) ll = TRUE;
        else if (!strcmp(argv[a], "PAT")) pat = TRUE;
        else if (!strncmp(argv[a], "RUNS=", 5)) runs = strtoul(argv[a] + 5, NULL, 0);
    }
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)&tr, 0))
        return 20;
    TimerBase = tr.tr_node.io_Device;
    if (!(CyberGfxBase = OpenLibrary((CONST_STRPTR)"cybergraphics.library", 40)))
        return 20;
    if (!(wb = LockPubScreen(NULL)))
        return 20;
    bm = AllocBitMap(640, 480, GetBitMapAttr(wb->RastPort.BitMap, BMA_DEPTH), BMF_MINPLANES,
                     wb->RastPort.BitMap);
    UnlockPubScreen(NULL, wb);
    if (!bm)
        return 20;
    if (n * size > 640 * 480 * 2)
        n = 640 * 480 * 2 / size;
    if (!(src = AllocVec(640 * 480 * 2, MEMF_FAST | MEMF_CLEAR)))
        return 20;
    if (pat)
        for (i = 0; i < 640 * 480 * 2; i++)
            src[i] = (UBYTE)(i * 7);
    if (mode && size == 1)
        size = 2;
    lk = LockBitMapTags(bm, LBMI_BASEADDRESS, (ULONG)&base, TAG_DONE);
    sprintf(m, "zzword 1.3: %lu writes of %lu bytes at %08lx%s%s", n, size, (ULONG)base,
            nolock ? ", after unlocking" : ", locked",
            mode == 1 ? ", tight from a register" : mode == 2 ? ", tight copy from fast RAM" : ", spaced");
    printf("%s\n", m);
    fflush(stdout);
    if (!lk || !base) {
        printf("no lock or no base address\n");
        if (lk)
            UnLockBitMap(lk);
        FreeBitMap(bm);
        return 20;
    }
    if (nolock) {
        UnLockBitMap(lk);
        lk = NULL;
    }
    note(m);
    if (cm) {
        t0 = ms_now();
        CopyMem(src, (APTR)base, 640 * 480 * 2);
        sprintf(m, "CopyMem of the whole bitmap first: %lu ms", ms_now() - t0);
        note(m);
    }
    if (ll) {
        ULONG *s4 = (ULONG *)src, k;
        volatile ULONG *d4 = (volatile ULONG *)base;
        t0 = ms_now();
        for (k = 0; k < 640 * 480 / 2; k++)
            d4[k] = s4[k];
        sprintf(m, "long loop over the whole bitmap first: %lu ms", ms_now() - t0);
        note(m);
    }
    t0 = ms_now();
    for (r = 0; r < runs; r++) {
    if (mode) {
        ULONG done = 0;
        while (done < n) {
            ULONG k = n - done > 4096 ? 4096 : n - done;
            register ULONG cnt __asm("d1") = k - 1;
            register volatile UBYTE *d __asm("a0") = base + done * size;
            register UBYTE *sp __asm("a1") = src + done * size;
            register ULONG v __asm("d0") = done;
            if (mode == 1 && size == 2)
                __asm volatile("1: move.w %0,(%1)+\n\tdbra %2,1b" : "+d"(v), "+a"(d), "+d"(cnt) : : "memory");
            else if (mode == 1)
                __asm volatile("1: move.l %0,(%1)+\n\tdbra %2,1b" : "+d"(v), "+a"(d), "+d"(cnt) : : "memory");
            else if (size == 2)
                __asm volatile("1: move.w (%1)+,(%0)+\n\tdbra %2,1b" : "+a"(d), "+a"(sp), "+d"(cnt) : : "memory");
            else
                __asm volatile("1: move.l (%1)+,(%0)+\n\tdbra %2,1b" : "+a"(d), "+a"(sp), "+d"(cnt) : : "memory");
            done += k;
            sprintf(m, "%lu written", done);
            note(m);
        }
        i = n;
    }
    for (i = mode ? n : 0; i < n; i++) {
        if (size == 4)
            ((volatile ULONG *)base)[i] = i;
        else if (size == 2)
            ((volatile UWORD *)base)[i] = (UWORD)i;
        else
            base[i] = (UBYTE)i;
        if ((i & 4095) == 4095) {
            sprintf(m, "%lu written", i + 1);
            note(m);
        }
    }
    sprintf(m, "run %lu done", r + 1);
    note(m);
    }
    sprintf(m, "done: %lu writes in %lu ms", n, ms_now() - t0);
    note(m);
    if (lk)
        UnLockBitMap(lk);
    printf("%s\n", m);
    FreeBitMap(bm);
    FreeVec(src);
    CloseLibrary(CyberGfxBase);
    CloseDevice((struct IORequest *)&tr);
    return 0;
}
