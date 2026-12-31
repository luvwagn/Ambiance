/*
 * aarplay: AAC through ambaudio.elf on the ZZ9000's ARM (aarplay.h).
 *
 * One track a session: the playback process loads the app (about 0.3 s on
 * an A3000), serves its file reads with AAR's own MIT serving loop
 * (extras/aar), sends OPEN for the path, then reads the PCM ring the app
 * fills (the protocol: extras/ambaudio/ambaudio.h): 16-bit, at the track's
 * rate divided by 1, 2 or 4 on the ARM (a half-band filter), mono if asked.
 * The ring route only: the card's own audio route (the ZZ9000AX) is not
 * used here. A ZZ9000 without an AX grants that route and plays nothing
 * (BlitterStudio/zz9000-firmware#596), so it waits for an AX check.
 *
 * Copyright (c) 2026 Brian King, MIT
 */
#include "amb.h"
#include "aarplay.h"
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/aar.h>
#include <libraries/aar_serve.h>
#include <string.h>
#include <stdio.h>

#include "../extras/ambaudio/ambaudio.h"

struct Library *AARBase;

/* PROGDIR:Libs/ambaudio.elf, made absolute when probed (the playback
 * process has no PROGDIR: of its own) */
static char elf_path[300];

/* AAR's API: 0.6 or later minor (what ambaudio.elf is built for) */
#define AAC_API_MINOR 6

/* The app kept for the next track (aac_keep), the playback process's */
static struct AacPlay *kept;

struct AacPlay {
    AARHandle *h;
    aar_serve *s;
    struct AARSharedMap ctl, ring;
    BOOL have_ctl, have_ring, opened, ended, gone;
    ULONG gran, ring_bytes, r, final, fb, start;
    LONG status;
    ULONG extra;
    void (*idle)(ULONG got);
    volatile BOOL *quit;
    ULONG last_move;            /* when PCM last came (ms) */
    struct AacInfo info;
    ULONG proto;                /* HELLO's protocol version */
    /* push mode (protocol 5) */
    const struct AacFeed *feed; /* NULL: the app reads the file itself */
    ULONG in_w;                 /* our input write count */
    ULONG seg, seg_start;       /* the segment we fetch, the count it began at */
    BOOL seg_done;              /* PUSH_END sent for it */
    BOOL need;                  /* NEED came: need_seg from need_off */
    ULONG need_seg, need_off;
    ULONG needs;                /* (statistics) */
};

static ULONG getw(const AARMessage *m, int i)
{
    ULONG v;
    memcpy(&v, m->bytes + 4 * i, 4);    /* big-endian on the wire: native here */
    return v;
}

static LONG send_msg(AARHandle *h, ULONG type, ULONG w1, ULONG w2, ULONG w3, ULONG w4, ULONG w5)
{
    AARMessage m;
    ULONG w[8];
    memset(w, 0, sizeof(w));
    w[0] = type;
    w[1] = w1;
    w[2] = w2;
    w[3] = w3;
    w[4] = w4;
    w[5] = w5;
    memcpy(m.bytes, w, 32);
    return AARSendMessage(h, &m);
}

BOOL aac_probe(char *why, LONG max)
{
    AARInfo info;
    AARImageInfo im;
    BPTR dir = GetProgramDir();
    LONG rc;
    BOOL ok = FALSE;
    elf_path[0] = 0;
    if (!dir || !NameFromLock(dir, (STRPTR)elf_path, sizeof(elf_path) - 24) ||
        !AddPart((STRPTR)elf_path, (CONST_STRPTR)"Libs/ambaudio.elf", sizeof(elf_path))) {
        amb_strlcpy(why, "no program drawer", max);
        elf_path[0] = 0;
        return FALSE;
    }
    if (!(AARBase = OpenLibrary((CONST_STRPTR)AAR_LIB_NAME, AAR_LIB_VERSION))) {
        amb_strlcpy(why, "no aar.library (ZZ9000 firmware and drivers 3.0)", max);
        return FALSE;
    }
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if ((rc = AARQuery(&info)) != AAR_OK) {
        snprintf(why, max, "aar.library %ld.%ld: no platform (%ld)", (long)AARBase->lib_Version,
                 (long)AARBase->lib_Revision, (long)rc);
    } else if (info.api_minor < AAC_API_MINOR) {
        snprintf(why, max, "aar.library %ld.%ld speaks AAR 0.%lu, 0.%ld or later wanted",
                 (long)AARBase->lib_Version, (long)AARBase->lib_Revision, (unsigned long)info.api_minor,
                 (long)AAC_API_MINOR);
    } else {
        memset(&im, 0, sizeof(im));
        im.size = sizeof(im);
        if ((rc = AARProbeFile(elf_path, &im)) != AAR_OK)
            snprintf(why, max, "%s: not an app aar.library runs (%ld)", elf_path, (long)rc);
        else {
            snprintf(why, max, "by ambaudio.elf on the card's ARM (aar.library %ld.%ld, AAR 0.%lu)",
                     (long)AARBase->lib_Version, (long)AARBase->lib_Revision,
                     (unsigned long)info.api_minor);
            ok = TRUE;
        }
    }
    CloseLibrary(AARBase);
    AARBase = NULL;
    return ok;
}

/* The app's messages taken */
static void on_message(struct AacPlay *p, const AARMessage *m)
{
    LONG rc;
    switch (getw(m, 0)) {
    case AMB_A_NEED:
        p->need = TRUE;         /* answered by push_service, outside the message loop */
        p->need_seg = getw(m, 1);
        p->need_off = getw(m, 2);
        break;
    case AMB_A_HELLO:
        p->proto = getw(m, 1);
        p->gran = getw(m, 4);
        p->ring_bytes = getw(m, 6);
        memset(&p->ctl, 0, sizeof(p->ctl));
        p->ctl.size = sizeof(p->ctl);
        if ((rc = AARSharedMap(p->h, getw(m, 2), getw(m, 3), 0, &p->ctl)) == AAR_OK) {
            p->have_ctl = TRUE;
            memset(&p->ring, 0, sizeof(p->ring));
            p->ring.size = sizeof(p->ring);
            if (AARSharedMap(p->h, getw(m, 5), getw(m, 6), 0, &p->ring) == AAR_OK)
                p->have_ring = TRUE;
        }
        break;
    case AMB_A_OPENED:
        p->status = (LONG)getw(m, 1);
        p->opened = TRUE;
        if (p->status) {
            p->ended = TRUE;
            p->final = p->r;
            break;
        }
        p->info.rate = getw(m, 2);
        p->info.src_channels = AMB_OPENED_SRC_CHANNELS(getw(m, 3));
        p->info.src_rate = AMB_OPENED_SRC_RATE(getw(m, 3));
        p->info.len_ms = getw(m, 4);
        p->info.bitrate = getw(m, 5);
        p->start = getw(m, 7);
        {
            volatile ULONG *rd = (volatile ULONG *)((UBYTE *)p->ctl.base + AMB_CTL_READ(p->gran));
            p->r = p->start;
            *rd = p->r;
            AARSharedPublish(p->h, &p->ctl, AMB_CTL_READ(p->gran), 4);
        }
        break;
    case AMB_A_END:
        p->final = getw(m, 2);
        p->ended = TRUE;
        if (getw(m, 1))
            p->status = (LONG)getw(m, 1);
        break;
    default:
        break;
    }
}

/* ---- push mode: the file's bytes into the app's input ring ---- */

static ULONG ctl_get(struct AacPlay *p, ULONG off)
{
    AARSharedAcquire(p->h, &p->ctl, off, 4);
    return *(volatile ULONG *)((UBYTE *)p->ctl.base + off);
}

static void ctl_put(struct AacPlay *p, ULONG off, ULONG v)
{
    *(volatile ULONG *)((UBYTE *)p->ctl.base + off) = v;
    AARSharedPublish(p->h, &p->ctl, off, 4);
}

/* Room in the input ring: from the app's read count, or the segment's start
 * until it has taken PUSH_AT (ambaudio.h) */
static ULONG in_room(struct AacPlay *p)
{
    ULONG r = ctl_get(p, AMB_CTL_IN_R(p->gran)), used;
    if ((LONG)(r - p->seg_start) < 0)
        r = p->seg_start;
    used = p->in_w - r;
    return used >= AMB_IN_BYTES ? 0 : AMB_IN_BYTES - used;
}

/* A NEED answered (the file again from there), then what has come moved
 * into the input ring, as far as it has room. TRUE if bytes are wanted from
 * the connection (room, and the fetch not ended). */
static BOOL push_service(struct AacPlay *p)
{
    const struct AacFeed *f = p->feed;
    UBYTE *ring;
    ULONG room;
    if (!f || !p->have_ctl)
        return FALSE;
    if (p->need) {
        BOOL ok;
        p->need = FALSE;
        p->needs++;
        ok = f->from(p->need_off);
        p->seg = p->need_seg;
        p->seg_start = p->in_w;
        p->seg_done = FALSE;
        send_msg(p->h, AMB_C_PUSH_AT, p->seg, p->need_off, p->in_w, 0, 0);
        if (!ok) {
            send_msg(p->h, AMB_C_PUSH_END, p->seg, p->in_w, (ULONG)AAR_E_IO, 0, 0);
            p->seg_done = TRUE;
        }
    }
    if (p->seg_done)
        return FALSE;
    ring = (UBYTE *)p->ctl.base + AMB_CTL_IN_RING(p->gran);
    while ((room = in_room(p)) > 0) {
        ULONG pos = p->in_w & (AMB_IN_BYTES - 1), n = AMB_IN_BYTES - pos;
        LONG got, status = 0;
        if (n > room)
            n = room;
        got = f->take(ring + pos, n, &status);
        if (got == 0)
            return TRUE;                /* nothing more yet */
        if (got < 0) {
            send_msg(p->h, AMB_C_PUSH_END, p->seg, p->in_w, (ULONG)status, 0, 0);
            p->seg_done = TRUE;
            return FALSE;
        }
        AARSharedPublish(p->h, &p->ctl, AMB_CTL_IN_RING(p->gran) + pos, (ULONG)got);
        p->in_w += (ULONG)got;
        p->last_move = time_ms();       /* the server's bytes coming: not stalled */
        ctl_put(p, AMB_CTL_IN_W(p->gran), p->in_w);
    }
    return FALSE;                       /* full: the app reads first */
}

/* One wait: the serve stepped, the app's messages taken, idle given the
 * caller's signals; in push mode the connection's bytes passed on too.
 * FALSE: the app has gone. */
static BOOL step(struct AacPlay *p)
{
    AARMessage m;
    ULONG mask = aar_serve_sigmask(p->s), got;
    LONG rc;
    BOOL bytes = push_service(p);
    if (p->feed)
        got = p->feed->wait(mask | p->extra | SIGBREAKF_CTRL_C, bytes);
    else
        got = Wait(mask | p->extra | SIGBREAKF_CTRL_C);
    if ((got & p->extra) && p->idle)
        p->idle(got & p->extra);
    rc = aar_serve_step(p->s, got & mask);
    while (AARGetMessage(p->h, &m) == AAR_OK)
        on_message(p, &m);
    push_service(p);
    if (rc != AAR_SERVE_CONTINUE) {
        p->gone = TRUE;
        return FALSE;
    }
    return TRUE;
}

static void why_status(LONG st, char *err, LONG max)
{
    if (st == AMB_E_FORMAT)
        amb_strlcpy(err, "Not AAC that the ARM decodes (MP4/M4A or ADTS)", max);
    else if (st == AMB_E_CORRUPT)
        amb_strlcpy(err, "The AAC file is damaged", max);
    else if (st == AMB_E_DECODE)
        amb_strlcpy(err, "The ARM could not decode this AAC", max);
    else if (st == AAR_E_NOENT)
        amb_strlcpy(err, "The ARM could not find the file", max);
    else if (st == AAR_E_IO)
        amb_strlcpy(err, "The server stopped sending the file", max);
    else
        snprintf(err, max, "The ARM could not open the file (%ld)", (long)st);
}

static struct AacPlay *open_any(const char *path, const struct AacFeed *feed, ULONG size,
                                ULONG start_ms, ULONG div, BOOL mono, struct AacInfo *info,
                                ULONG extra, void (*idle)(ULONG got), volatile BOOL *quit,
                                char *err, LONG errmax);

struct AacPlay *aac_open(const char *path, ULONG start_ms, ULONG div, BOOL mono, struct AacInfo *info,
                         ULONG extra, void (*idle)(ULONG got), volatile BOOL *quit, char *err,
                         LONG errmax)
{
    return open_any(path, NULL, 0, start_ms, div, mono, info, extra, idle, quit, err, errmax);
}

struct AacPlay *aac_open_push(const struct AacFeed *feed, ULONG size, ULONG start_ms, ULONG div,
                              BOOL mono, struct AacInfo *info, ULONG extra, void (*idle)(ULONG got),
                              volatile BOOL *quit, char *err, LONG errmax)
{
    return open_any(NULL, feed, size, start_ms, div, mono, info, extra, idle, quit, err, errmax);
}

static struct AacPlay *open_any(const char *path, const struct AacFeed *feed, ULONG size,
                                ULONG start_ms, ULONG div, BOOL mono, struct AacInfo *info,
                                ULONG extra, void (*idle)(ULONG got), volatile BOOL *quit,
                                char *err, LONG errmax)
{
    static const char *argv[1] = { "ambaudio" };
    struct AacPlay *p;
    aar_serve_config cfg;
    ULONG reason = 0, t0, len, fmt = mono ? AMB_FMT_MONO : 0;
    LONG rc;
    err[0] = 0;
    if (!elf_path[0]) {
        amb_strlcpy(err, "AAC needs ambaudio.elf in Ambiance's Libs drawer", errmax);
        return NULL;
    }
    if ((p = kept) && !p->gone) {
        /* the app still loaded from the track before (gapless): this one
         * opened in it, its ring's count going on */
        kept = NULL;
        p->opened = p->ended = FALSE;
        p->status = 0;
        p->final = p->start = 0;
        memset(&p->info, 0, sizeof(p->info));
        p->feed = NULL;
        p->need = p->seg_done = FALSE;
        p->needs = 0;
        p->extra = extra;
        p->idle = idle;
        p->quit = quit;
        p->fb = AMB_FMT_FRAME_BYTES(fmt);
        goto loaded;
    }
    aac_release();                          /* (one gone: given back) */
    if (!(p = AllocVec(sizeof(*p), MEMF_ANY | MEMF_CLEAR))) {
        amb_strlcpy(err, "Not enough memory for AAC", errmax);
        return NULL;
    }
    p->extra = extra;
    p->idle = idle;
    p->quit = quit;
    p->fb = AMB_FMT_FRAME_BYTES(fmt);
    if (!(AARBase = OpenLibrary((CONST_STRPTR)AAR_LIB_NAME, AAR_LIB_VERSION))) {
        amb_strlcpy(err, "AAC needs aar.library (ZZ9000 firmware and drivers 3.0)", errmax);
        goto bad;
    }
    if ((rc = AAROpen(&p->h, NULL, &reason)) != AAR_OK) {
        snprintf(err, errmax, "The card's ARM is busy (%ld, %lu)", (long)rc, (unsigned long)reason);
        p->h = NULL;
        goto bad;
    }
    if ((rc = AARLoadFile(p->h, elf_path)) != AAR_OK || (rc = AARStart(p->h, argv, 1)) != AAR_OK) {
        snprintf(err, errmax, "ambaudio.elf would not start on the card (%ld)", (long)rc);
        goto bad;
    }
    aar_serve_config_default(&cfg);
    cfg.flags = AAR_SERVEF_USE_SIGNAL | AAR_SERVEF_NO_INPUT_WINDOW | AAR_SERVEF_KEEP_MESSAGES |
                AAR_SERVEF_ABS_PATHS;
    cfg.groups = AAR_GROUP_SERVICES;    /* files only: no display, input or sound served */
    cfg.poll_us = 10000UL;
    cfg.screen_title = (CONST_STRPTR)"Ambiance";
    if ((rc = aar_serve_create(p->h, &cfg, &p->s)) != AAR_OK) {
        snprintf(err, errmax, "Could not serve ambaudio.elf (%ld)", (long)rc);
        p->s = NULL;
        AARStop(p->h);
        goto bad;
    }
    /* its HELLO: the shared blocks */
    t0 = time_ms();
    while (!p->have_ring) {
        if (*quit || time_ms() - t0 > 5000 || !step(p)) {
            if (!*quit)
                amb_strlcpy(err, "ambaudio.elf did not answer", errmax);
            goto bad;
        }
    }
loaded:
    if (feed) {
        AARMessage m;
        ULONG w[8];
        if (p->proto < 5) {
            amb_strlcpy(err, "A server's AAC needs ambaudio.elf 0.5 or later", errmax);
            goto bad;
        }
        /* the input count goes on from where the app's read count is */
        p->feed = feed;
        p->in_w = ctl_get(p, AMB_CTL_IN_R(p->gran));
        p->seg = 0;
        p->seg_start = p->in_w;
        p->seg_done = FALSE;
        ctl_put(p, AMB_CTL_IN_W(p->gran), p->in_w);
        memset(w, 0, sizeof(w));
        w[0] = AMB_C_OPEN;
        w[2] = start_ms;
        w[3] = AMB_OPEN_FORMAT | AMB_OPEN_PUSH;
        w[4] = div;
        w[5] = fmt;
        w[6] = p->in_w;
        w[7] = size;
        memcpy(m.bytes, w, 32);
        AARSendMessage(p->h, &m);
    } else {
        len = strlen(path);
        if (len >= AMB_REQ_BYTES) {
            amb_strlcpy(err, "The file's name is too long for the ARM", errmax);
            goto bad;
        }
        CopyMem((APTR)path, (UBYTE *)p->ctl.base + AMB_CTL_REQ(p->gran), len + 1);
        AARSharedPublish(p->h, &p->ctl, AMB_CTL_REQ(p->gran), AMB_REQ_BYTES);
        send_msg(p->h, AMB_C_OPEN, len, start_ms, AMB_OPEN_FORMAT, div, fmt);
    }
    t0 = time_ms();
    while (!p->opened) {
        /* (a server's file: its index may be at its end, fetched first) */
        if (*quit || time_ms() - t0 > (feed ? 30000UL : 15000UL) || !step(p)) {
            if (!*quit)
                amb_strlcpy(err, "ambaudio.elf did not open the file", errmax);
            goto bad;
        }
    }
    if (p->status) {
        why_status(p->status, err, errmax);
        goto bad;
    }
    p->info.channels = mono ? 1 : 2;
    *info = p->info;
    p->last_move = time_ms();
    return p;
bad:
    aac_close(p);
    return NULL;
}

void aac_wake_on(struct AacPlay *p, ULONG extra)
{
    if (p && p->idle)
        p->extra = extra;
}

LONG aac_read(struct AacPlay *p, UBYTE *dst, ULONG max, char *err, LONG errmax)
{
    for (;;) {
        volatile ULONG *wp = (volatile ULONG *)((UBYTE *)p->ctl.base + AMB_CTL_WRITE(p->gran));
        volatile ULONG *rp = (volatile ULONG *)((UBYTE *)p->ctl.base + AMB_CTL_READ(p->gran));
        ULONG w, avail, n, pos, first;
        if (*p->quit)
            return 0;
        AARSharedAcquire(p->h, &p->ctl, AMB_CTL_WRITE(p->gran), 4);
        w = *wp;
        avail = w - p->r;
        if (p->ended && p->r + avail > p->final)
            avail = p->final - p->r;
        n = max < avail ? max : avail;
        n -= n % p->fb;
        if (n) {
            pos = p->r & (p->ring_bytes - 1);
            first = p->ring_bytes - pos;
            if (first > n)
                first = n;
            AARSharedAcquire(p->h, &p->ring, pos, first);
            CopyMem((UBYTE *)p->ring.base + pos, dst, first);
            if (n > first) {
                AARSharedAcquire(p->h, &p->ring, 0, n - first);
                CopyMem(p->ring.base, dst + first, n - first);
            }
            p->r += n;
            *rp = p->r;
            AARSharedPublish(p->h, &p->ctl, AMB_CTL_READ(p->gran), 4);
            p->last_move = time_ms();
            return (LONG)n;
        }
        if (p->ended) {
            if (p->status && p->status != AMB_OK) {
                why_status(p->status, err, errmax);
                return -1;
            }
            return 0;
        }
        if (p->gone) {
            amb_strlcpy(err, "ambaudio.elf stopped", errmax);
            return -1;
        }
        if (time_ms() - p->last_move > 10000) {
            amb_strlcpy(err, p->feed ? "The server stopped sending the file"
                                     : "The card's ARM stopped sending sound", errmax);
            return -1;
        }
        step(p);
    }
}

void aac_close(struct AacPlay *p)
{
    if (!p)
        return;
    if (p->h && p->s && !p->gone) {
        ULONG t0 = time_ms();
        volatile BOOL never = FALSE;
        volatile BOOL *q = p->quit;
        p->quit = &never;               /* (idle still called: the output served meanwhile) */
        p->feed = NULL;                 /* no more fetching while it quits */
        send_msg(p->h, AMB_C_QUIT, 0, 0, 0, 0, 0);
        while (!p->gone && time_ms() - t0 < 2000)
            step(p);
        if (!p->gone)
            aar_serve_stop(p->s);
        t0 = time_ms();
        while (!p->gone && time_ms() - t0 < 1000)
            step(p);
        p->quit = q;
    }
    if (p->s)
        aar_serve_destroy(p->s);
    if (p->h) {
        if (p->have_ring)
            AARSharedUnmap(p->h, &p->ring);
        if (p->have_ctl)
            AARSharedUnmap(p->h, &p->ctl);
        AARClose(p->h);
    }
    if (AARBase)
        CloseLibrary(AARBase);
    AARBase = NULL;
    FreeVec(p);
}

/* Gapless: the app kept loaded after a track played to its end, for the
 * next track of a list (the same playback process), which opens in it
 * without loading it again (about 0.3 s on an A3000). */
void aac_keep(struct AacPlay *p)
{
    if (kept && kept != p)
        aac_close(kept);
    kept = p;
}

/* The app kept (if any) quit and given back: the playback process's end,
 * or a track that is not AAC on the ARM. */
void aac_release(void)
{
    struct AacPlay *p = kept;
    kept = NULL;
    if (p)
        aac_close(p);
}
