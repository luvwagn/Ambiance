/*
 * Ambiance - Pictures: folders of picture files
 * Copyright (c) 2026 Brian King
 *
 * A Pictures list holds folders (IT_DIR), picture files (IT_PIC) and IFF
 * ANIMs (IT_ANIM; MPEG files and DVD images, .iso, too, tagged "MPEG" and
 * "DVD", an image with a disc beside it, as a drive's DVD has). Videos
 * lists are these lists too (vids), animations and folders only: a folder of no animations (pictures alone) greyed,
 * folders first, each part sorted by name. Once sorted, an entry's sortkey
 * holds the tag shown at the right of its row: a picture's format ("GIF"),
 * or a playable folder's picture count. A folder with pictures and no
 * folders inside is playable (MARK_PLAY: Fire runs its slideshow, Right
 * opens it); one with folders inside opens either way (MARK_ARROW); one
 * with neither is greyed out. Letter folders (A-Z, as Media:Images sorts
 * its game art) are not shown: their pictures are in their parent's list,
 * among its own, as AGS's letter menus are merged in Games.
 */
#include "amb.h"

#include <string.h>
#include <stdio.h>
#include <proto/exec.h>
#include <dos/dosextens.h>
#include <proto/dos.h>

static const struct { const char *ext, *tag; } exts[] = {
    { "iff", "ILBM" }, { "ilbm", "ILBM" }, { "lbm", "ILBM" }, { "ham", "ILBM" },
    { "gif", "GIF" }, { "png", "PNG" }, { "jpg", "JPEG" }, { "jpeg", "JPEG" },
    { "jpe", "JPEG" }, { "bmp", "BMP" }, { "pcx", "PCX" }, { "tga", "TGA" },
    { "anim", "ANIM" }, { "anm", "ANIM" },
    { "mpg", "MPEG" }, { "mpeg", "MPEG" }, { "vob", "MPEG" },   /* (played by a ZZ9000) */
    { "ts", "MPEG" }, { "m2t", "MPEG" }, { "m2ts", "MPEG" }, { "mts", "MPEG" },  /* (transport streams) */
    { "iso", "DVD" },                       /* (a DVD's image: not looked in here, dvdplay.c) */
};

/* Played, not shown as a picture: an IFF ANIM, an MPEG file, a DVD's image. */
static BOOL moving(const char *f)
{
    return f && (!strcmp(f, "ANIM") || !strcmp(f, "MPEG") || !strcmp(f, "DVD"));
}

/* The format a picture file's name says it is, NULL if none. */
const char *pics_format(const char *name)
{
    const char *dot = strrchr(name, '.');
    LONG i;
    if (!dot || dot == name)
        return NULL;
    for (i = 0; i < (LONG)(sizeof(exts) / sizeof(exts[0])); i++)
        if (amb_stricmp(dot + 1, exts[i].ext) == 0)
            return exts[i].tag;
    return NULL;
}

/* A name with no dot (cut short by an old file system, or never given
 * one): look at its first bytes. */
static const char *sniff(const char *path)
{
    UBYTE b[12];
    LONG n;
    BPTR fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (!fh)
        return NULL;
    n = Read(fh, b, sizeof(b));
    Close(fh);
    if (n < 12)
        return NULL;
    if (!memcmp(b, "FORM", 4) && (!memcmp(b + 8, "ILBM", 4) || !memcmp(b + 8, "PBM ", 4)))
        return "ILBM";
    if (!memcmp(b, "FORM", 4) && !memcmp(b + 8, "ANIM", 4))
        return "ANIM";
    if (!memcmp(b, "GIF8", 4))
        return "GIF";
    if (b[0] == 0x89 && !memcmp(b + 1, "PNG", 3))
        return "PNG";
    if (b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF)
        return "JPEG";
    return NULL;
}

/* The format of a directory entry, NULL if it is not a picture. An IFF
 * file's name (.iff) may be a picture's or an animation's: in Videos it
 * is looked inside (few files there; Pictures' thousands of .iff game
 * pictures are not opened one by one: an ANIM there is found when it is
 * opened, pics_is_anim). */
static const char *entry_format(const char *dir, const char *name, BOOL vids)
{
    char path[300];
    const char *f = strchr(name, '.') ? pics_format(name) : NULL;
    if (f && !(vids && !strcmp(f, "ILBM")))
        return f;
    amb_join_path(path, sizeof(path), dir, name);
    if (f) {
        const char *s = sniff(path);
        return s && !strcmp(s, "ANIM") ? s : f;
    }
    return strchr(name, '.') ? NULL : sniff(path);
}

/* What an IFF file holds: its FORM's type ("ILBM", "ANIM", "8SVX"..),
 * NULL if not IFF or not to be read. */
const char *pics_iff_kind(const char *path)
{
    static char kind[5];            /* (the UI's alone) */
    UBYTE b[12];
    LONG n = 0;
    BPTR fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (fh) {
        n = Read(fh, b, sizeof(b));
        Close(fh);
    }
    if (n < 12 || memcmp(b, "FORM", 4))
        return NULL;
    memcpy(kind, b + 8, 4);
    kind[4] = 0;
    return kind;
}

BOOL pics_is_anim(const char *path)
{
    const char *s = sniff(path);
    return s && !strcmp(s, "ANIM");
}

/* No "Please insert volume" requesters while looking (Media: missing). */
static APTR req_off(void)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    me->pr_WindowPtr = (APTR)-1;
    return old;
}

static void req_on(APTR old)
{
    ((struct Process *)FindTask(NULL))->pr_WindowPtr = old;
}

/* An index folder ("A".."Z", a digit, "0-9" or "#"): its pictures are
 * shown in its parent's list, as AGS's letter menus are in Games. */
static BOOL letter_dir(const char *name)
{
    UBYTE c = (UBYTE)name[0];
    if (!c)
        return FALSE;
    if (!name[1])
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == '#';
    return amb_stricmp(name, "0-9") == 0;
}

/* Count dir's pictures (with those of its letter folders) and its other
 * folders; *first: the path of its first picture by name. */
struct scan_ctx {
    const char *dir;
    LONG *ndirs, npics, nanims, firstmax;
    char *first;
    BOOL top, vids;
};

static LONG scan(const char *dir, LONG *ndirs, char *first, LONG firstmax, BOOL top,
                 LONG *nanims, BOOL vids);

static void scan_cb(void *ctx, const char *name, BOOL isdir)
{
    struct scan_ctx *c = ctx;
    char path[300];
    const char *f;
    if (isdir) {
        if (c->top && letter_dir(name)) {
            LONG n;
            LONG na = 0;
            amb_join_path(path, sizeof(path), c->dir, name);
            n = scan(path, c->ndirs, c->first, c->firstmax, FALSE, &na, c->vids);
            if (n > 0)
                c->npics += n;
            c->nanims += na;
        } else if (c->ndirs) {
            (*c->ndirs)++;
        }
    } else if ((f = entry_format(c->dir, name, c->vids)) && moving(f)) {
        c->nanims++;                        /* played, not shown: not a slideshow's */
        if (c->first && c->firstmax && !c->first[0] && !c->npics)
            amb_join_path(c->first, c->firstmax, c->dir, name);
    } else if (f) {
        c->npics++;
        if (c->first && c->firstmax &&
            (!c->first[0] || amb_stricmp(name, (const char *)FilePart((STRPTR)c->first)) < 0))
            amb_join_path(c->first, c->firstmax, c->dir, name);
    }
}

static LONG scan(const char *dir, LONG *ndirs, char *first, LONG firstmax, BOOL top,
                 LONG *nanims, BOOL vids)
{
    struct scan_ctx c;
    LONG r;
    c.vids = vids;
    c.dir = dir;
    c.ndirs = ndirs;
    c.npics = 0;
    c.nanims = 0;
    c.first = first;
    c.firstmax = firstmax;
    c.top = top;
    r = dir_scan(dir, scan_cb, &c) < 0 ? -1 : c.npics;
    if (nanims)
        *nanims = c.nanims;
    return r;
}

LONG pics_scan(const char *dir, LONG *ndirs, char *first, LONG firstmax)
{
    APTR old = req_off();
    LONG n;
    if (ndirs)
        *ndirs = 0;
    if (first && firstmax)
        first[0] = 0;
    n = scan(dir, ndirs, first, firstmax, TRUE, NULL, FALSE);
    req_on(old);
    return n;
}

/* A folder's picture, for its tile: its first picture by name; else its
 * first animation or video (a frame of it, as the loader makes one); else,
 * down to two folders more, that of the first of its folders by name that
 * has one (Amiga Artwork: only folders in it; Media:Videos: only videos). */
#define FA_SUBS 8
struct fa_ctx {
    char name[FA_SUBS][108];        /* its first folders by name, sorted */
    int n;
};

static void fa_cb(void *ctx, const char *name, BOOL isdir)
{
    struct fa_ctx *c = ctx;
    int i, j;
    if (!isdir)
        return;
    for (i = c->n; i > 0 && amb_stricmp(name, c->name[i - 1]) < 0; i--)
        ;
    if (i >= FA_SUBS)
        return;
    for (j = c->n < FA_SUBS ? c->n : FA_SUBS - 1; j > i; j--)
        memcpy(c->name[j], c->name[j - 1], sizeof(c->name[0]));
    amb_strlcpy(c->name[i], name, sizeof(c->name[0]));
    if (c->n < FA_SUBS)
        c->n++;
}

static BOOL folder_art(const char *dir, char *out, LONG max, int depth)
{
    struct fa_ctx *c;
    char path[300];
    LONG nd = 0;
    int i;
    out[0] = 0;
    if (scan(dir, &nd, out, max, TRUE, NULL, TRUE) < 0)
        return FALSE;
    if (out[0])
        return TRUE;
    if (depth <= 0 || nd <= 0 || !(c = AllocVec(sizeof(*c), MEMF_ANY | MEMF_CLEAR)))
        return FALSE;               /* (on the heap: the loader's stack, recursed) */
    dir_scan(dir, fa_cb, c);
    for (i = 0; i < c->n && !out[0]; i++) {
        amb_join_path(path, sizeof(path), dir, c->name[i]);
        folder_art(path, out, max, depth - 1);
    }
    FreeVec(c);
    return out[0] != 0;
}

BOOL pics_folder_art(const char *dir, char *out, LONG max)
{
    APTR old = req_off();
    BOOL r = max > 0 && folder_art(dir, out, max, 2);
    req_on(old);
    return r;
}

/* An animation anywhere in dir, down to depth folders more (Videos: a
 * folder with none in it is not listed). */
struct anim_ctx {
    const char *dir;
    int depth;
    BOOL found;
};

static BOOL any_anim(const char *dir, int depth);

static void any_cb(void *ctx, const char *name, BOOL isdir)
{
    struct anim_ctx *c = ctx;
    const char *f;
    char path[300];
    if (c->found)
        return;
    if (isdir) {
        if (c->depth > 0) {
            amb_join_path(path, sizeof(path), c->dir, name);
            c->found = any_anim(path, c->depth - 1);
        }
    } else if ((f = entry_format(c->dir, name, TRUE)) && moving(f))
        c->found = TRUE;
}

static BOOL any_anim(const char *dir, int depth)
{
    struct anim_ctx c;
    c.dir = dir;
    c.depth = depth;
    c.found = FALSE;
    dir_scan(dir, any_cb, &c);
    return c.found;
}

/* Add dir's folders and pictures to out, unsorted; a letter folder's
 * entries instead of the folder itself. */
struct collect_ctx {
    const char *dir;
    struct ItemList *out;
    BOOL top, vids;
};

static void collect(const char *dir, struct ItemList *out, BOOL top, BOOL vids);

static void collect_cb(void *ctx, const char *name, BOOL isdir)
{
    struct collect_ctx *c = ctx;
    char path[300], key[140];
    const char *f = isdir ? NULL : entry_format(c->dir, name, c->vids);
    if (!isdir && (!f || (c->vids && !moving(f))))
        return;                             /* (Videos: animations only, no pictures) */
    amb_join_path(path, sizeof(path), c->dir, name);
    if (isdir && c->top && letter_dir(name)) {
        collect(path, c->out, FALSE, c->vids);
        return;
    }
    key[0] = isdir ? '0' : '1';             /* folders first */
    amb_strlcpy(key + 1, name, sizeof(key) - 1);
    list_add(c->out, name, path, key, isdir ? IT_DIR : moving(f) ? IT_ANIM : IT_PIC);
}

static void collect(const char *dir, struct ItemList *out, BOOL top, BOOL vids)
{
    struct collect_ctx c;
    c.vids = vids;
    c.dir = dir;
    c.out = out;
    c.top = top;
    dir_scan(dir, collect_cb, &c);
}

static LONG read_dir(const char *dir, struct ItemList *out, BOOL vids)
{
    BPTR lock = Lock((CONST_STRPTR)dir, SHARED_LOCK);
    LONG i;
    if (!lock)
        return -1;
    UnLock(lock);
    collect(dir, out, TRUE, vids);
    list_sort(out);

    /* now the tags (and what each folder holds) */
    for (i = 0; i < out->count; i++) {
        struct Item *it = &out->items[i];
        if (it->kind == IT_PIC || it->kind == IT_ANIM) {
            const char *n = pics_format(it->label);
            const char *f = it->kind == IT_ANIM ? (n && (!strcmp(n, "MPEG") || !strcmp(n, "DVD"))
                                                   ? n : "ANIM") :
                            strchr(it->label, '.') ? n : sniff(it->path);
            it->sortkey = (char *)(f ? f : "");
            if (f && !strcmp(f, "DVD"))
                it->mark = MARK_DISC;           /* a DVD's image: a disc beside it, as a drive's */
        } else {
            LONG nd = 0, na = 0, np = scan(it->path, &nd, NULL, 0, TRUE, &na, vids);
            if (vids) {
                np = 0;                         /* Videos: its pictures are not shown, */
                if (!na && !(nd && any_anim(it->path, 3))) {
                    it->flags |= ITEM_HIDDEN;   /* ...nor a folder with no animation in it */
                    continue;
                }
            }
            it->sortkey = (char *)"";
            if (na > 0 && np <= 0 && nd == 0) {
                char num[12];                   /* animations: opened, one played at a time */
                sprintf(num, "%ld", (long)na);
                it->sortkey = list_strdup(out, num);
                if (!it->sortkey)
                    it->sortkey = (char *)"";
            } else if (np > 0 && nd == 0) {
                char num[12];
                it->mark = MARK_PLAY;
                sprintf(num, "%ld", (long)np);
                it->sortkey = list_strdup(out, num);
                if (!it->sortkey)
                    it->sortkey = (char *)"";
            } else if (np <= 0 && nd == 0) {
                it->flags |= ITEM_DISABLED;     /* nothing in it to show */
            }
        }
    }
    if (vids) {                                 /* the hidden ones out */
        LONG k = 0;
        for (i = 0; i < out->count; i++)
            if (!(out->items[i].flags & ITEM_HIDDEN))
                out->items[k++] = out->items[i];
        out->count = k;
    }
    return out->count;
}

LONG pics_read_dir(const char *dir, struct ItemList *out, BOOL vids)
{
    APTR old = req_off();
    LONG n = read_dir(dir, out, vids);
    req_on(old);
    return n;
}
