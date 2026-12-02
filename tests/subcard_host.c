/* subcard.c on the host: Program Stream packs made here, as a DVD has
 * them (a pack header, a video packet with its time, subpicture units of
 * two streams split across packets), tapped as they would go to the card:
 * whole units out with their 33-bit times; the other stream not followed;
 * the film's times jumping start a new run; a new stream drops what was
 * gathered; a full queue lets its oldest go.
 * MIT, (c) 2026 Brian King */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "exec/types.h"
#include "../src/subcard.h"

static int bad;
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static UBYTE packs[64 * 2048];
static ULONG npacks;
static UBYTE *cur;
static ULONG at;

static void pack_start(void)
{
    cur = packs + npacks++ * 2048;
    memset(cur, 0, 2048);
    cur[2] = 1; cur[3] = 0xBA; cur[4] = 0x44; cur[13] = 0xF8;   /* (no stuffing) */
    at = 14;
}

static void pts_put(UBYTE *p, unsigned long long t)
{
    p[0] = (UBYTE)(0x21 | ((t >> 29) & 0x0E));
    p[1] = (UBYTE)(t >> 22);
    p[2] = (UBYTE)(((t >> 14) & 0xFE) | 1);
    p[3] = (UBYTE)(t >> 7);
    p[4] = (UBYTE)((t << 1) | 1);
}

/* a PES packet: id, a time if has, sub (0x100: no substream byte), payload */
static void pes(UBYTE id, int has, unsigned long long t, int sub, const UBYTE *d, ULONG n)
{
    ULONG hl = has ? 5 : 0, len = 3 + hl + (sub < 0x100) + n;
    UBYTE *p = cur + at;
    p[2] = 1; p[3] = id; p[4] = (UBYTE)(len >> 8); p[5] = (UBYTE)len;
    p[6] = 0x81; p[7] = has ? 0x80 : 0; p[8] = (UBYTE)hl;
    if (has)
        pts_put(p + 9, t);
    if (sub < 0x100)
        p[9 + hl] = (UBYTE)sub;
    memcpy(p + 9 + hl + (sub < 0x100), d, n);
    at += 6 + len;
}

static void pad(void)                       /* the pack's rest: padding */
{
    ULONG len = 2048 - at - 6;
    UBYTE *p = cur + at;
    p[2] = 1; p[3] = 0xBE; p[4] = (UBYTE)(len >> 8); p[5] = (UBYTE)len;
    memset(p + 6, 0xFF, len);
    at = 2048;
}

/* a unit of n bytes (its size word first), marked with tag */
static void unit(UBYTE *u, ULONG n, UBYTE tag)
{
    ULONG i;
    u[0] = (UBYTE)(n >> 8); u[1] = (UBYTE)n;
    for (i = 2; i < n; i++)
        u[i] = (UBYTE)(tag + i);
}

static UBYTE vid[16];

/* a pack with a picture's time and, if n, part of a subpicture unit */
static void pack_with(unsigned long long vt, int has_v, int sub, int has, unsigned long long t,
                      const UBYTE *d, ULONG n)
{
    pack_start();
    if (has_v)
        pes(0xE0, 1, vt, 0x100, vid, sizeof(vid));
    if (n)
        pes(0xBD, has, t, sub, d, n);
    pad();
}

int main(void)
{
    struct SubCard *sc = sc_new();
    static UBYTE u1[3000], u2[100], u3[200];
    const struct ScUnit *u;
    ULONG units, dropped, nb;
    ScPts cp;
    const unsigned long long t0 = 0x1FFFF0000ULL;   /* (near the 33-bit wrap) */
    CHECK(sc != NULL, "sc_new");
    sc_stream(sc, 1);
    CHECK(sc_changed(sc) && !sc_changed(sc), "the stream's change said once");
    unit(u1, sizeof(u1), 7);
    unit(u2, sizeof(u2), 9);
    unit(u3, sizeof(u3), 11);
    /* unit 1 of stream 1 across two packs; stream 0's unit not followed */
    pack_with(t0, 1, 0x21, 1, t0 + 100, u1, 1900);
    pack_with(t0 + 3600, 1, 0x20, 1, t0 + 50, u2, sizeof(u2));
    pack_with(t0 + 7200, 1, 0x21, 0, 0, u1 + 1900, sizeof(u1) - 1900);
    sc_tap(sc, packs, npacks * 2048);
    u = sc_peek(sc);
    CHECK(u && u->len == sizeof(u1) && !memcmp(u->data, u1, sizeof(u1)), "unit 1 whole");
    CHECK(u && u->has_pts && u->pts == t0 + 100 && u->seg == 0, "unit 1's time %llx", u ? u->pts : 0);
    CHECK(sc_chunk_pts(sc, &cp) && cp == t0, "the chunk's first picture time");
    sc_pop(sc);
    CHECK(!sc_peek(sc), "stream 0 not followed");
    /* the clock wraps (no jump), then jumps back by an hour: a new run */
    npacks = 0;
    pack_with((t0 + 0x20000) & 0x1FFFFFFFFULL, 1, 0, 0, 0, NULL, 0);
    pack_with(1000, 1, 0x21, 1, 1100, u3, sizeof(u3));
    sc_tap(sc, packs, npacks * 2048);
    CHECK(sc_segment(sc) == 1, "one jump, %lu", (unsigned long)sc_segment(sc));
    u = sc_peek(sc);
    CHECK(u && u->seg == 1 && u->pts == 1100 && u->len == sizeof(u3), "unit 3 in run 1");
    /* two units in one packet: the second without a time of its own */
    {
        static UBYTE two[300];
        memcpy(two, u2, sizeof(u2));
        memcpy(two + sizeof(u2), u3, sizeof(u3));
        npacks = 0;
        pack_with(4600, 1, 0x21, 1, 5000, two, sizeof(two));
        sc_tap(sc, packs, npacks * 2048);
        sc_pop(sc);
        u = sc_peek(sc);
        CHECK(u && u->pts == 5000 && u->has_pts && u->len == sizeof(u2), "the first of two");
        sc_pop(sc);
        u = sc_peek(sc);
        CHECK(u && !u->has_pts && u->len == sizeof(u3), "the second, untimed");
        sc_pop(sc);
    }
    /* a full queue lets its oldest go */
    {
        int i;
        npacks = 0;
        for (i = 0; i < SC_QUEUE + 2; i++)
            pack_with(8200 + i * 3600, 1, 0x21, 1, 9000 + i, u2, sizeof(u2));
        sc_tap(sc, packs, npacks * 2048);
        sc_counts(sc, &units, &dropped, &nb);
        CHECK(dropped == 2, "dropped %lu", (unsigned long)dropped);
        u = sc_peek(sc);
        CHECK(u && u->pts == 9002, "the oldest kept");
    }
    /* another stream: all of it dropped, said once; a part of a unit
     * gathered is dropped too */
    npacks = 0;
    pack_with(50000, 1, 0x21, 1, 50000, u1, 1000);
    sc_tap(sc, packs, npacks * 2048);
    sc_stream(sc, 2);
    CHECK(!sc_peek(sc) && sc_changed(sc), "a new stream");
    npacks = 0;
    pack_with(53600, 1, 0x21, 0, 0, u1 + 1000, 1000);
    pack_with(55000, 1, 0x21, 0, 0, u1 + 2000, sizeof(u1) - 2000);
    pack_with(57200, 1, 0x22, 1, 57300, u2, sizeof(u2));
    sc_tap(sc, packs, npacks * 2048);
    u = sc_peek(sc);
    CHECK(u && u->pts == 57300 && u->len == sizeof(u2) && !sc_peek(sc)->data[0], "stream 2's only");
    /* not a unit: a size below 6 */
    {
        UBYTE junk[4] = { 0, 3, 1, 2 };
        sc_pop(sc);
        npacks = 0;
        pack_with(60800, 1, 0x22, 1, 60800, junk, sizeof(junk));
        sc_tap(sc, packs, npacks * 2048);
        sc_counts(sc, &units, &dropped, &nb);
        CHECK(nb == 1 && !sc_peek(sc), "a bad size word");
    }
    /* none followed: nothing gathered, the times still followed */
    sc_stream(sc, -1);
    npacks = 0;
    pack_with(900000, 1, 0x22, 1, 900000, u2, sizeof(u2));
    sc_tap(sc, packs, npacks * 2048);
    CHECK(!sc_peek(sc) && sc_segment(sc) == 2, "no stream");
    sc_free(sc);
    if (bad)
        printf("%d failed\n", bad);
    return bad != 0;
}
