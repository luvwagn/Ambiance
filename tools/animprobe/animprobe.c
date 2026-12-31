/*
 * animprobe - times what an IFF ANIM's preview reads: its frames counted
 * a frame at a time (12 bytes read, the rest passed by with Seek, as
 * ilbm.c's count_frames), and the same count from 32 KB blocks read in
 * turn. A test tool, not shipped.
 *
 *   animprobe <file> [<file> ...]
 *
 * Copyright (c) 2026 Brian King, MIT
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <stdio.h>

struct Device *TimerBase;
static struct timerequest tr;

static ULONG ms_now(void)
{
    struct timeval tv;
    GetSysTime(&tv);
    return tv.tv_secs * 1000 + tv.tv_micro / 1000;
}

static ULONG be32(const UBYTE *p)
{
    return (ULONG)p[0] << 24 | (ULONG)p[1] << 16 | (ULONG)p[2] << 8 | p[3];
}

#define ID(a, b, c, d) ((ULONG)(a) << 24 | (ULONG)(b) << 16 | (ULONG)(c) << 8 | (d))

static void by_seek(const char *path)
{
    BPTR fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    UBYTE h[52];
    ULONG frames = 0, reads = 0, seeks = 0, t0 = ms_now();
    if (!fh)
        return;
    Read(fh, h, 12);
    while (frames < 20000 && Read(fh, h, 12) == 12 && be32(h) == ID('F', 'O', 'R', 'M')) {
        LONG len = be32(h + 4) - 4, got = 0;
        reads++;
        if (len < 0)
            break;
        if (be32(h + 8) == ID('I', 'L', 'B', 'M')) {
            frames++;
            got = Read(fh, h, len < (LONG)sizeof(h) ? len : (LONG)sizeof(h));
            reads++;
            if (got < 0)
                break;
        }
        seeks++;
        if (Seek(fh, len - got + (len & 1), OFFSET_CURRENT) < 0)
            break;
    }
    Close(fh);
    printf("  seek: %lu frames, %lu reads, %lu seeks: %lu ms\n", frames, reads, seeks, ms_now() - t0);
}

#define BLK 32768

static void by_blocks(const char *path)
{
    BPTR fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    UBYTE *b = AllocVec(BLK, MEMF_ANY);
    ULONG frames = 0, reads = 0, t0 = ms_now(), base = 0, pos = 12, have = 0, bytes = 0;
    if (!fh || !b) {
        if (fh)
            Close(fh);
        FreeVec(b);
        return;
    }
    for (;;) {
        ULONG len;
        if (pos + 12 > base + have) {
            /* the next header not all here: read on from it (or seek far
             * past what was read, then read) */
            LONG n;
            if (pos > base + have && pos - (base + have) > BLK)
                Seek(fh, pos, OFFSET_BEGINNING);
            else if (pos > base + have) {
                /* near: read through */
                while (base + have < pos) {
                    n = Read(fh, b, BLK);
                    reads++;
                    if (n <= 0)
                        goto done;
                    bytes += n;
                    base += have;
                    have = n;
                }
                if (pos + 12 <= base + have)
                    goto parse;
                Seek(fh, pos, OFFSET_BEGINNING);
            } else
                Seek(fh, pos, OFFSET_BEGINNING);
            n = Read(fh, b, BLK);
            reads++;
            if (n < 12)
                break;
            bytes += n;
            base = pos;
            have = n;
        }
parse:
        if (be32(b + pos - base) != ID('F', 'O', 'R', 'M'))
            break;
        len = be32(b + pos - base + 4);
        if (be32(b + pos - base + 8) == ID('I', 'L', 'B', 'M'))
            frames++;
        pos += 8 + len + (len & 1);
    }
done:
    Close(fh);
    FreeVec(b);
    printf("  blocks: %lu frames, %lu reads (%lu KB): %lu ms\n", frames, reads, bytes >> 10,
           ms_now() - t0);
}

int main(int argc, char **argv)
{
    int i;
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)&tr, 0))
        return 20;
    TimerBase = tr.tr_node.io_Device;
    for (i = 1; i < argc; i++) {
        printf("%s\n", argv[i]);
        by_seek(argv[i]);
        by_blocks(argv[i]);
        by_seek(argv[i]);
    }
    CloseDevice((struct IORequest *)&tr);
    return 0;
}
