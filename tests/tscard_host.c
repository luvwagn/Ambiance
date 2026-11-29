/*
 * The card's own reading of a transport stream, or tspack's (tsp_card_why,
 * src/tspack.c), on the host: first its rules on their own; then, given
 * files (tests/tscard_test.sh makes them with ffmpeg), each probed by
 * vprobe.c as Ambiance probes it, its sound chosen as st_start_video
 * chooses it, and the answer checked.
 *
 *   tscard_host                       the rules
 *   tscard_host FILE card|repack ...  files, and what each should be
 *
 * Copyright (c) 2026 Brian King, MIT licence
 */
#include <stdio.h>
#include <string.h>
#define AMB_H                   /* (vprobe.c needs nothing of amb.h's) */
#include "vprobe.c"
#include "tspack.h"

static int bad, n;

static void rule(const char *what, UWORD vpid, UWORD apid, BOOL ac3, UWORD cvpid, UWORD capid,
                 BOOL card)
{
    const char *why = tsp_card_why(vpid, apid, ac3, cvpid, capid);
    n++;
    if ((why == NULL) != card) {
        printf("  FAILED %s: %s\n", what, why ? why : "the card's");
        bad++;
    } else
        printf("  %s: %s\n", what, why ? why : "the card's");
}

int main(int argc, char **argv)
{
    int i;
    if (argc < 2) {
        rule("MPEG-2 and its MP2", 0x100, 0x101, FALSE, 0x100, 0x101, TRUE);
        rule("video alone", 0x100, 0x1FFF, FALSE, 0x100, 0x1FFF, TRUE);
        rule("its sound not played (AAC)", 0x100, 0x1FFF, FALSE, 0x100, 0x1FFF, TRUE);
        rule("its MPEG audio not played", 0x100, 0x1FFF, FALSE, 0x100, 0x101, TRUE);
        rule("AC3", 0x100, 0x102, TRUE, 0x100, 0x1FFF, FALSE);
        rule("AC3 before its MP2", 0x100, 0x102, TRUE, 0x100, 0x101, FALSE);
        rule("its second MPEG audio", 0x100, 0x103, FALSE, 0x100, 0x101, FALSE);
        rule("MPEG audio in a private stream (06)", 0x100, 0x104, FALSE, 0x100, 0x1FFF, FALSE);
        rule("another video", 0x110, 0x101, FALSE, 0x100, 0x101, FALSE);
        rule("H.264 (no MPEG video)", 0x100, 0x101, FALSE, 0x1FFF, 0x101, FALSE);
        rule("no video", 0x1FFF, 0x101, FALSE, 0x1FFF, 0x101, FALSE);
    }
    for (i = 1; i + 1 < argc; i += 2) {
        struct VProbe v;
        BOOL want = !strcmp(argv[i + 1], "card"), ac3, mp2;
        UWORD apid;
        const char *why;
        n++;
        if (!vprobe(argv[i], &v, 0) && !v.h264) {
            printf("  FAILED %s: not probed\n", argv[i]);
            bad++;
            continue;
        }
        /* (st_start_video's) */
        ac3 = v.ac3 && v.ts && v.ts_apid != 0x1FFF;
        mp2 = ac3 || (v.mp2 && v.ts && v.ts_apid != 0x1FFF);
        apid = mp2 ? v.ts_apid : 0x1FFF;
        why = !v.ts ? "not a transport stream"
                    : tsp_card_why(v.ts_vpid, apid, ac3, v.ts_cvpid, v.ts_capid);
        printf("  %s%s: %ld-byte packets, video %ld (type %02lx), sound %ld (type %02lx), the card's "
               "%ld and %ld: %s\n", (why == NULL) != want ? "FAILED " : "", argv[i], (long)v.ts,
               (long)v.ts_vpid, (unsigned long)v.ts_vtype, (long)(apid == 0x1FFF ? -1 : apid),
               (unsigned long)v.ts_atype, (long)(v.ts_cvpid == 0x1FFF ? -1 : v.ts_cvpid),
               (long)(v.ts_capid == 0x1FFF ? -1 : v.ts_capid), why ? why : "the card's");
        if ((why == NULL) != want)
            bad++;
    }
    printf("%d of %d %s\n", n - bad, n, bad ? "right: tscard tests FAILED" : "right: tscard tests passed");
    return bad ? 1 : 0;
}
