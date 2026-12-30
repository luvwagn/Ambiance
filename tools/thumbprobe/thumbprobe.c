/*
 * thumbprobe - times Ambiance's own ILBM/ANIM thumbnail (ilbm.c) on a real
 * Amiga: the picture made for a W x H box in true colour, as Classic's
 * pane on an RTG screen makes it. A test tool, not shipped.
 *
 *   thumbprobe <file> <w> <h> [<runs>]
 *
 * Copyright (c) 2026 Brian King, MIT
 */
#include "../../src/amb.h"
#include <stdio.h>
#include <stdlib.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>

struct Device *TimerBase;
struct Library *DataTypesBase;
static struct timerequest tr;

ULONG time_ms(void)
{
    struct timeval tv;
    GetSysTime(&tv);
    return tv.tv_secs * 1000 + tv.tv_micro / 1000;
}

void pic_fit(ULONG sw, ULONG sh, BOOL tall, WORD w, WORD h, BOOL whole, ULONG *pdw, ULONG *pdh)
{
    ULONG sxe, sye, ew, eh, kw, kh, k, dw, dh;
    sxe = (tall && sw <= 384) ? 2 : 1;
    sye = sw * 2 >= sh * 5 ? 2 : 1;
    if (sxe == 2 && sye == 2)
        sxe = sye = 1;
    ew = sw * sxe;
    eh = sh * sye;
    kw = (ULONG)w / ew;
    kh = (ULONG)h / eh;
    k = kw < kh ? kw : kh;
    if (whole && k >= 1) {
        dw = ew * k;
        dh = eh * k;
    } else {
        dw = w;
        dh = (eh * w) / ew;
        if (dh > (ULONG)h) {
            dh = h;
            dw = (ew * h) / eh;
        }
    }
    *pdw = dw ? dw : 1;
    *pdh = dh ? dh : 1;
}

int main(int argc, char **argv)
{
    int i, runs;
    if (argc < 4)
        return 5;
    runs = argc > 4 ? atoi(argv[4]) : 3;
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)&tr, 0))
        return 20;
    TimerBase = tr.tr_node.io_Device;
    for (i = 0; i < runs; i++) {
        struct PicInfo pi;
        ULONG t0 = time_ms(), t1;
        struct Thumb *t = ilbm_thumb_quick(argv[1], atoi(argv[2]), atoi(argv[3]), FALSE, TRUE,
                                           THUMB_DEEP, &pi);
        t1 = time_ms();
        printf("%s at %s x %s: %s %ld x %ld, %lu ms\n", argv[1], argv[2], argv[3],
               t ? (t->argb ? "true colour" : "colours") : "none", t ? (long)t->w : 0L,
               t ? (long)t->h : 0L, (unsigned long)(t1 - t0));
        if (t)
            thumb_free(t);
    }
    CloseDevice((struct IORequest *)&tr);
    return 0;
}
