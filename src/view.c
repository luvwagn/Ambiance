/*
 * Ambiance - the full-screen picture viewer
 * Copyright (c) 2026 Brian King
 *
 * Pictures are shown on Ambiance's own screen, so a monitor never sees a
 * mode change. On a screen with a colour table (native, 8-bit RTG) the
 * picture gets that table while it is shown:
 *
 *   direct: a picture with no more colours than the screen (ILBM, GIF,
 *           most PNG) is shown in its own colours, register for register,
 *           not remapped at all: exactly as drawn;
 *   own:    a deeper one (JPEG, true-colour PNG, HAM on a non-HAM screen)
 *           is made the size it is shown and given the best colours of
 *           its own for every register but 0, which stays black for the
 *           border (thumb.c: shrunk first, so far quicker than having the
 *           datatype remap it at full size);
 *   remap:  if that cannot be done (memory), the datatype remaps it into
 *           every pen but pen 0.
 *
 * The info bar then uses the picture's own darkest and lightest colours,
 * so it takes none away from it. Pictures fade in and out through black,
 * and the UI's colours come back when the viewer closes. On true-colour
 * screens nothing needs sharing: pictures are drawn in their colours and
 * the bar in the UI's.
 *
 * Pixels keep their shape: a picture's pixel aspect (its ILBM display mode,
 * or square for other formats) against the screen's sets a whole scale,
 * like 2 x 1 for lowres on a 640 x 256 screen, as large as fits; one too
 * big for that is shrunk to fit.
 */
#include "amb.h"
#include "zz9k.h"
#include "lhost.h"
#include "copper.h"

#include <string.h>
#include <stdio.h>
#include <graphics/modeid.h>
#include <graphics/gfxbase.h>
#include <datatypes/datatypes.h>
#include <datatypes/datatypesclass.h>
#include <datatypes/pictureclass.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/datatypes.h>
#include <clib/alib_protos.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/cybergraphics.h>

extern struct GfxBase *GfxBase;
extern struct Library *DataTypesBase;
extern struct Library *CyberGfxBase;

int view_transition = VT_FADE;

#define FADE_STEPS 8

static BOOL clut;               /* the screen has a colour table we take over */
static BOOL bar_cop;            /* a layout's controls in a copper band of their own colours
                                 * (AGA: registers VW_BAR_PEN0.. theirs from the bar down) */


static LONG bar_nprev;          /* ...the list up's writes (bar_prev), 0: none */
#define PRESS_MS 300            /* a button pressed by its key: shown so long */
static UWORD bar_pressed;       /* the layout's buttons pressed by their keys (LNB_BIT()s) */
static ULONG bar_press_until;   /* ...till then (0: from when it is next drawn: the bar not
                                 * up yet, or a new picture's on its way) */
static int bar_press_vb = -1;   /* ...which (VB_*), for the classic bar */
static char bar_title[128], bar_detail[160], bar_hint[80];  /* the bar as last drawn (drawn
                                 * again pressed, or not) */
static BOOL bar_keep;           /* ...kept up while the picture under them changes: what is
                                 * drawn under the bar goes into what it keeps (bar_bm) */
static UWORD ncolors;           /* its size */
static ULONG *saved;            /* the UI's colours: LoadRGB32 table */
static ULONG *shown;            /* the colours on screen now (count*3) */
static ULONG *work;             /* LoadRGB32 table for fades */
static Object *obj;             /* remapped picture: holds its pens */
static BOOL pen0_held, black_held;
static LONG black_pen = -1;     /* true colour: a black pen for the border */
static UWORD *blank;            /* an empty mouse pointer (chip RAM) */
static BOOL ptr_shown;          /* the mouse moved: the pointer shown till the bar goes */
static BOOL btns, btn_playing;  /* the bar's buttons (the mouse's), the slideshow running */
static int btn_full;            /* full screen's: 0 not shown, 1 to it, 2 back from it */
static int btn_n;               /* buttons shown */
static WORD btn_x[VB_COUNT], btn_cw;   /* each button's left, and width */
static UBYTE pen_bg, pen_fg, pen_dim, pen_border;
static BOOL has_pic;            /* a picture is up */
static WORD pic_x, pic_y, pic_w, pic_h;     /* where (true colour: what a transition leaves) */
static BOOL kept;               /* the last one left up, for the transition to the next */
BOOL view_screen16;             /* the viewer's screen is 15 or 16-bit (view_begin): the card's
                                 * pictures read back as RGB565, half the bytes */
/* The pictures' own RGB in fast RAM (true colour, a reader's picture made
 * to fit): the cross-fade blends from these, not from what it would read
 * back off the card (two Zorro III reads of the area before each fade) */
static UBYTE *last_rgb;         /* the one up now: pic_w x pic_h, 3 bytes a pixel */
static UWORD last_w, last_h;
static UBYTE *new_rgb;          /* the one coming (view_show) */
static UWORD new_w, new_h;
static struct BitMap *bar_bm;   /* what the bar covers */
static WORD bar_y, bar_h;
static WORD spin_x = -1;            /* the bar's spinner: its centre (-1: none) */
static BOOL bar_lv;                 /* the bar is the layout's (its controls, LControls) */
static struct LControls vc;         /*   as drawn: where its buttons are */
static struct BitMap *lv_bm;        /*   drawn into, then put on the screen */
static WORD lv_bm_w, lv_bm_h;
static struct BitMap *spin_bm;      /* what the corner spinner covers */
static WORD spin_cx, spin_cy, spin_s;

/* ---- colours */
static void load_table(struct Gfx *g, const ULONG *rgb, ULONG scale)
{
    UWORD i;
    work[0] = ((ULONG)ncolors << 16) | 0;
    for (i = 0; i < ncolors * 3; i++) {
        ULONG v = ((rgb[i] >> 24) * scale) >> 3;     /* scale 0..8 */
        work[1 + i] = v * 0x01010101UL;
    }
    if (saved && ncolors > POINTER_PEN0 + 2)       /* (the pointer's own, always: no fade, no picture's) */
        for (i = POINTER_PEN0 * 3; i < (POINTER_PEN0 + 3) * 3; i++)
            work[1 + i] = saved[1 + i];
    work[1 + ncolors * 3] = 0;
    LoadRGB32(&g->scr->ViewPort, work);
}

static void fade(struct Gfx *g, const ULONG *rgb, BOOL in)
{
    ULONG s;
    if (view_transition == VT_CUT) {        /* (at once) */
        load_table(g, rgb, in ? FADE_STEPS : 0);
        return;
    }
    for (s = 1; s <= FADE_STEPS; s++) {
        WaitTOF();
        load_table(g, rgb, in ? s : FADE_STEPS - s);
    }
}

static void all_black(struct Gfx *g)
{
    memset(shown, 0, ncolors * 3 * sizeof(ULONG));
    load_table(g, shown, 0);
}

static ULONG luma(const ULONG *rgb)
{
    return (rgb[0] >> 24) * 299 + (rgb[1] >> 24) * 587 + (rgb[2] >> 24) * 114;
}

/* The bar's pens, from the given pens of the picture: its darkest colour
 * behind the text, its lightest for the name, and one in between (if it
 * stands out enough) for the rest. */
static void pick_bar_pens(const UBYTE *pens, LONG n)
{
    LONG i;
    ULONG lo = ~0UL, hi = 0, want, best = ~0UL;
    pen_bg = pen_fg = pen_dim = 0;
    for (i = 0; i < n; i++) {
        ULONG l = luma(shown + pens[i] * 3);
        if (l < lo) {
            lo = l;
            pen_bg = pens[i];
        }
        if (l >= hi) {
            hi = l;
            pen_fg = pens[i];
        }
    }
    pen_dim = pen_fg;
    want = lo + (hi - lo) * 2 / 3;
    for (i = 0; i < n; i++) {
        ULONG l = luma(shown + pens[i] * 3), d = l > want ? l - want : want - l;
        if (l >= lo + (hi - lo) / 2 && d < best) {
            best = d;
            pen_dim = pens[i];
        }
    }
}

/* How many colours a picture may have here (the loader's read-ahead too):
 * the screen's but the border's (the controls' band has its own) */
LONG view_pic_colours(const struct Gfx *g)
{
    LONG n = 1L << (g->depth > 8 ? 8 : g->depth);
    return !g->truecolor && n > POINTER_PEN0 + 3 ? n - 4 : n - 1;  /* (the pointer's three not a picture's) */
}

/* ---- pens */
static void pens_release(struct Gfx *g)
{
    struct ColorMap *cm = g->scr->ViewPort.ColorMap;
    int i;
    if (!g->pens_shared)
        return;
    for (i = 0; i < NUM_UI_PENS; i++)
        ReleasePen(cm, i);              /* (the pointer's kept: its colours its own) */
}

static void pens_reclaim(struct Gfx *g)
{
    struct ColorMap *cm = g->scr->ViewPort.ColorMap;
    int i;
    if (!g->pens_shared)
        return;
    for (i = 0; i < NUM_UI_PENS; i++)
        ObtainPen(cm, i, 0, 0, 0, PEN_EXCLUSIVE | PEN_NO_SETCOLOR);
}

/* (pen is a real one: the picture's, or black obtained) */
static void fill(struct Gfx *g, UBYTE pen)
{
    gfx_dirty();
    SetWriteMask(g->rp, 0xFF);
    SetAPen(g->rp, pen);
    RectFill(g->rp, 0, 0, g->w - 1, g->h - 1);
}

/* The whole screen one pen, but a bar kept up: above it, and what it
 * keeps under it */
static void fill_pic(struct Gfx *g, UBYTE pen)
{
    struct RastPort rp;
    if (!bar_keep || !bar_bm) {
        fill(g, pen);
        return;
    }
    gfx_dirty();
    SetWriteMask(g->rp, 0xFF);
    SetAPen(g->rp, pen);
    if (bar_y > 0)
        RectFill(g->rp, 0, 0, g->w - 1, bar_y - 1);
    InitRastPort(&rp);
    rp.BitMap = bar_bm;
    SetAPen(&rp, pen);
    RectFill(&rp, 0, 0, g->w - 1, bar_h - 1);
}

BOOL view_begin(struct Gfx *g)
{
    struct ColorMap *cm = g->scr->ViewPort.ColorMap;
    clut = !g->truecolor;
    view_screen16 = g->truecolor && g->depth <= 16;
    ncolors = clut ? 1 << (g->depth > 8 ? 8 : g->depth) : 0;
    bar_nprev = 0;
    bar_keep = FALSE;
    if (bar_pressed)
        bar_press_until = 0;                /* (the new picture's bar: pressed from when it shows) */
    lv_controls_fresh();                    /* (the controls' colours chosen again, once) */
    gfx_picture_free(g);                    /* the preview's pens go */
    has_pic = FALSE;
    obj = NULL;
    bar_bm = NULL;
    if ((blank = AllocMem(6 * sizeof(UWORD), MEMF_CHIP | MEMF_CLEAR)))
        SetPointer(g->win, blank, 1, 16, 0, 0);
    ptr_shown = FALSE;
    btns = FALSE;
    if (clut) {
        LONG n = ncolors * 3;
        saved = AllocVec((n + 2) * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR);
        shown = AllocVec(n * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR);
        work = AllocVec((n + 2) * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR);
        if (!saved || !shown || !work) {
            FreeVec(saved);
            FreeVec(shown);
            FreeVec(work);
            saved = shown = work = NULL;
            if (blank) {
                ClearPointer(g->win);
                FreeMem(blank, 6 * sizeof(UWORD));
                blank = NULL;
            }
            return FALSE;
        }
        saved[0] = (ULONG)ncolors << 16;
        GetRGB32(cm, 0, ncolors, saved + 1);
        saved[1 + n] = 0;
        fade(g, saved + 1, FALSE);
        all_black(g);
        pens_release(g);
        pen0_held = ObtainPen(cm, 0, 0, 0, 0, PEN_EXCLUSIVE) == 0;
        fill(g, 0);
    } else {
        black_pen = ObtainBestPen(cm, 0, 0, 0, OBP_Precision, PRECISION_EXACT, TAG_END);
        fill(g, black_pen >= 0 ? black_pen : GPEN(PEN_BG));
    }
    return TRUE;
}

/* ---- the bar */
BOOL view_bar_shown(void)
{
    return bar_bm != NULL;
}

void view_bar_hide(struct Gfx *g)
{
    spin_x = -1;
    if (bar_cop) {
        cop_off(g->scr);                    /* (the band's colours: the picture's again) */
        bar_cop = FALSE;
    }
    bar_nprev = 0;
    if (!bar_bm)
        return;
    gfx_dirty();
    BltBitMapRastPort(bar_bm, 0, 0, g->rp, 0, bar_y, g->w, bar_h, 0xC0);
    WaitBlit();
    FreeBitMap(bar_bm);
    bar_bm = NULL;
    bar_lv = FALSE;
}

/* Copper moves a scanline, for the band's gap (Ambiance/BarCopper: a
 * measured figure; else a cautious guess) */
static BOOL env_on(const char *name, BOOL dflt)
{
    char b[4];
    if (GetVar((CONST_STRPTR)name, (STRPTR)b, sizeof(b), GVF_GLOBAL_ONLY) > 0)
        return b[0] == '1';
    return dflt;
}

static LONG cop_per_line(void)
{
    char b[8];
    if (GetVar((CONST_STRPTR)"Ambiance/BarCopper", (STRPTR)b, sizeof(b), GVF_GLOBAL_ONLY) > 0 && b[0] >= '1' &&
        b[0] <= '9')
        return (b[1] >= '0' && b[1] <= '9') ? (b[0] - '0') * 10 + b[1] - '0' : b[0] - '0';
    return 20;                      /* (measured on Amiberry, an 8-plane laced screen: clean to 30) */
}

/* An AGA screen's controls in a copper band of their own colours: the
 * layout's controls drawn in registers VW_BAR_PEN0.. (lv_bm: gap rows,
 * then the layout's), which the copper makes theirs from the bar down; the
 * picture above keeps every register. Nothing on screen has its register
 * changed while it shows (a colour's two writes, high then low, showed half
 * made at a line's left end):
 *
 *   - the band's first scanline is the border's pen (never changed): the
 *     picture's last line and the bar's first colours never meet;
 *   - the background's gradient takes two registers in turn (A, B: a step
 *     each): one is made the next step's colour while the other shows;
 *   - every other colour is made at least a scanline before the first row
 *     that uses it (all of them, those this draw does not use last: drawn
 *     again with other words, the list still serves).
 *
 * The writes are given scanlines earliest-due first, so many a scanline
 * (cop_per_line). If the bar's first rows want more than the scanlines over
 * them leave room for, gap rows go over it (the first the border's, the
 * rest its background): how many is returned (more than gap: drawn again
 * with them); -1: no copper to be had. A list up that still serves is
 * left: drawn again (a picture stepped to under it), nothing is made. */
#define BAR_LINES 160
#define BAR_SEGS 64
struct BarItem {
    UBYTE pen;
    WORD key;                   /* a pen's index (0..), or 100 + a gradient step's */
    ULONG rgb;
    WORD lo, hi, line;          /* the scanlines it may be made on; the one it is */
};
static struct BarItem bar_it[VW_BAR_PENS + BAR_SEGS], bar_prev[VW_BAR_PENS + BAR_SEGS];
static LONG bar_nit;
static WORD bar_seg_s[BAR_SEGS];    /* each gradient step's first scanline (the first: 1) */
static LONG bar_nseg;

static ULONG bar_moved(ULONG a, ULONG b)
{
    LONG dr = (LONG)((a >> 16) & 255) - (LONG)((b >> 16) & 255), dg = (LONG)((a >> 8) & 255) - (LONG)((b >> 8) & 255),
         db = (LONG)(a & 255) - (LONG)(b & 255), d;
    d = dr < 0 ? -dr : dr;
    if ((dg < 0 ? -dg : dg) > d)
        d = dg < 0 ? -dg : dg;
    if ((db < 0 ? -db : db) > d)
        d = db < 0 ? -db : db;
    return (ULONG)d;
}

/* The writes for gap rows over the bar, and whether they fit */
static BOOL bar_sched(LONG gap, LONG step, LONG mpl, const ULONG *rows, WORD nrows, WORD dom, UBYTE alt,
                      const ULONG *rgb, const WORD *first, LONG ncol)
{
    LONG nl = (gap + (nrows > 0 ? nrows : 1) + step - 1) / step, s, i, k;
    ULONG was = 0;
    if (nl > BAR_LINES)
        nl = BAR_LINES;
    bar_nit = 0;
    bar_nseg = 0;
    /* the gradient's steps, from scanline 1 (0: the border's) */
    for (s = 1; s < nl; s++) {
        LONG r = s * step - gap;
        ULONG c = nrows ? rows[r < 0 ? 0 : r >= nrows ? nrows - 1 : r] : rgb[dom];
        if (!bar_nseg || (bar_moved(c, was) >= 3 && bar_nseg < BAR_SEGS)) {
            struct BarItem *it = &bar_it[bar_nit++];
            bar_seg_s[bar_nseg] = (WORD)s;
            it->pen = (UBYTE)(bar_nseg & 1 ? alt : VW_BAR_PEN0 + dom);
            it->key = (WORD)(100 + bar_nseg);
            it->rgb = c;
            /* its register shows the step before the last until that one ends */
            it->lo = (WORD)(bar_nseg >= 2 ? bar_seg_s[bar_nseg - 1] : 0);
            it->hi = (WORD)(s - 1);
            bar_nseg++;
            was = c;
        }
    }
    for (i = 0; i < ncol; i++)
        if (i != dom) {
            struct BarItem *it = &bar_it[bar_nit++];
            LONG row = gap + (first[i] >= 0 ? first[i] : (nrows > 0 ? nrows - 1 : 0));
            it->pen = (UBYTE)(VW_BAR_PEN0 + i);
            it->key = (WORD)i;
            it->rgb = rgb[i];
            it->lo = 0;
            it->hi = (WORD)(row / step - 1);
        }
    for (i = 0; i < bar_nit; i++)
        bar_it[i].line = -1;
    /* earliest due first, a scanline at a time */
    for (s = 0; s < nl; s++) {
        LONG room = mpl - 2;            /* (the run's two BPLCON3s) */
        while (room >= 2) {
            LONG best = -1;
            for (i = 0; i < bar_nit; i++)
                if (bar_it[i].line < 0 && bar_it[i].lo <= s && (best < 0 || bar_it[i].hi < bar_it[best].hi))
                    best = i;
            if (best < 0)
                break;
            bar_it[best].line = (WORD)s;
            room -= 2;
        }
        for (i = 0; i < bar_nit; i++)
            if (bar_it[i].line < 0 && bar_it[i].hi <= s)
                return FALSE;           /* (due by now, not made) */
    }
    for (k = 0; k < bar_nit; k++)
        if (bar_it[k].line < 0)
            return FALSE;
    return TRUE;
}

/* The bar's rows as the band wants them: the first scanline's the
 * border's pen, the gradient's odd steps' background in register B */
static void bar_rows(struct Gfx *g, WORD gap, LONG step, WORD dom, UBYTE alt)
{
    struct RastPort rp, trp;
    struct BitMap *tb;
    UBYTE *row;
    LONG y, x, k, w = ((g->w + 15) & ~15);
    InitRastPort(&rp);
    rp.BitMap = lv_bm;
    if (gap > 0) {
        SetAPen(&rp, (UBYTE)(VW_BAR_PEN0 + dom));
        RectFill(&rp, 0, 0, g->w - 1, gap - 1);
    }
    SetAPen(&rp, pen_border);
    RectFill(&rp, 0, 0, g->w - 1, (step < lv_bm_h ? step : lv_bm_h) - 1);
    if (bar_nseg < 2 || !(tb = AllocBitMap(w, 1, g->depth, 0, lv_bm)))
        return;
    if ((row = AllocVec(w, MEMF_ANY))) {
        InitRastPort(&trp);
        trp.BitMap = tb;
        for (k = 1; k < bar_nseg; k += 2) {     /* (the odd steps: B) */
            LONG y0 = bar_seg_s[k] * step, y1 = k + 1 < bar_nseg ? bar_seg_s[k + 1] * step : lv_bm_h;
            for (y = y0; y < y1 && y < lv_bm_h; y++) {
                ReadPixelLine8(&rp, 0, y, w, row, &trp);
                for (x = 0; x < w; x++)
                    if (row[x] == VW_BAR_PEN0 + dom)
                        row[x] = alt;
                WritePixelLine8(&rp, 0, y, w, row, &trp);
            }
        }
        FreeVec(row);
    }
    WaitBlit();
    FreeBitMap(tb);
}

static WORD bar_band(struct Gfx *g, WORD gap)
{
    struct CopPlan *p;
    const ULONG *rgb = lv_controls_rgb(), *rows;
    const WORD *first = lv_controls_first();
    WORD dom, nrows;
    LONG i, j, step = (g->scr->ViewPort.Modes & LACE) ? 2 : 1, mpl = cop_per_line(), need,
         ncol = lv_controls_ncol();
    UBYTE alt;
    BOOL serves;
    rows = lv_controls_rows(&dom, &nrows);
    if (!env_on("Ambiance/BarGradient", TRUE))
        nrows = 0;                          /* (the background one colour) */
    if (ncol > VW_BAR_PENS - 1)
        ncol = VW_BAR_PENS - 1;
    if (dom < 0 || dom >= ncol)
        dom = 0;
    alt = (UBYTE)(VW_BAR_PEN0 + ncol);      /* (B: the register after the bar's own) */
    for (need = step; need <= 64; need += step)
        if (bar_sched(need, step, mpl, rows, nrows, dom, alt, rgb, first, ncol))
            break;
    if (need > gap)
        return need;                        /* (drawn again with that gap) */
    bar_sched(gap, step, mpl, rows, nrows, dom, alt, rgb, first, ncol);
    bar_rows(g, gap, step, dom, alt);
    /* the list up still serves: each write as it is there, made in its window */
    serves = bar_cop && bar_nprev > 0;
    for (i = 0; i < bar_nit && serves; i++) {
        for (j = 0; j < bar_nprev && (bar_prev[j].key != bar_it[i].key || bar_prev[j].pen != bar_it[i].pen); j++)
            ;
        if (j == bar_nprev || bar_prev[j].rgb != bar_it[i].rgb || bar_prev[j].line < bar_it[i].lo ||
            bar_prev[j].line > bar_it[i].hi)
            serves = FALSE;
    }
    if (serves)
        return need;
    if (!(p = cop_plan(g->scr, bar_nit)))   /* (made in place of the one up, at once) */
        return -1;
    for (i = 0; i < bar_nit; i++)
        cop_color(p, bar_y + bar_it[i].line * step, bar_it[i].pen, bar_it[i].rgb);
    bar_cop = cop_commit(p);
    cop_plan_free(p);
    bar_nprev = 0;
    if (bar_cop) {
        CopyMem(bar_it, bar_prev, (ULONG)bar_nit * sizeof(bar_it[0]));
        bar_nprev = bar_nit;
    }
    return bar_cop ? need : -1;
}

/* The layout's controls as the bar (a graphics card's screen, a layout
 * chosen): what is shown, its details, previous, play or pause, next,
 * full screen (from a window, or back); the mouse's and the keys' alike.
 * FALSE: not (the bar as ever). */
static BOOL bar_layout(struct Gfx *g, const char *title, const char *detail)
{
    static WORD bar_gap = 2;        /* (AGA: the gap the copper's writes needed last) */
    WORD h, need;
    WORD gap = 0;
    if ((clut && (ncolors < VW_BAR_PEN0 + VW_BAR_PENS || !lv_controls_keep())) || !lv_controls_ok() ||
        (h = lv_controls_h(FALSE)) <= 0 || h > g->h / 3)
        return FALSE;
    if (clut)
        gap = bar_gap;
    h += gap;
    if (bar_bm && (!bar_lv || bar_h != h))
        view_bar_hide(g);           /* (the other bar, or another height: put back first) */
    bar_h = h;
    bar_y = g->h - bar_h;
    if (lv_bm && (lv_bm_w != g->w || lv_bm_h != h)) {
        WaitBlit();
        FreeBitMap(lv_bm);
        lv_bm = NULL;
    }
    if (!lv_bm) {
        if (!(lv_bm = AllocBitMap(g->w, h, g->depth, BMF_MINPLANES, g->rp->BitMap)))
            return FALSE;
        lv_bm_w = g->w;
        lv_bm_h = h;
    }
    if (!bar_bm) {
        if (!(bar_bm = AllocBitMap(g->w, bar_h, g->depth, 0, g->rp->BitMap)))
            return FALSE;
        BltBitMap(g->rp->BitMap, 0, bar_y, bar_bm, 0, 0, g->w, bar_h, 0xC0, 0xFF, NULL);
    }
    memset(&vc, 0, sizeof(vc));
    vc.x = 0;
    vc.y = bar_y + gap;             /* (under the band's gap) */
    vc.w = g->w;
    vc.h = bar_h - gap;
    vc.title = title;
    vc.detail = detail;
    vc.btn[vc.n++] = LNB_PREV;
    vc.btn[vc.n++] = LNB_PLAY;
    vc.btn[vc.n++] = LNB_NEXT;
    if (btn_full) {
        vc.btn[vc.n++] = LNB_FULL;
        if (btn_full == 2)
            vc.on |= LNB_BIT(LNB_FULL);
    }
    vc.paused = !btn_playing;
    vc.focus = vc.hover = -1;
    if (bar_pressed) {
        if (!bar_press_until)
            bar_press_until = time_ms() + PRESS_MS;     /* (seen from now) */
        if ((LONG)(time_ms() - bar_press_until) < 0)
            vc.pressed = bar_pressed;
    }
    if (title != bar_title)
        amb_strlcpy(bar_title, title ? title : "", sizeof(bar_title));
    if (detail != bar_detail)
        amb_strlcpy(bar_detail, detail ? detail : "", sizeof(bar_detail));
    vc.title = bar_title;
    vc.detail = bar_detail[0] ? bar_detail : NULL;
    if (!lv_controls_draw(&vc, 0, lv_bm)) {
        view_bar_hide(g);
        return FALSE;
    }
    if (clut) {
        if ((need = bar_band(g, gap)) < 0) {
            view_bar_hide(g);
            return FALSE;
        }
        if (need != bar_gap) {
            char m[60];
            sprintf(m, "the controls' copper band: a gap of %ld lines", (long)need);
            amb_log("viewer", m);
        }
        bar_gap = need;
        if (need > gap) {           /* (the first rows needed more time: drawn again over a gap) */
            view_bar_hide(g);
            return bar_layout(g, title, detail);
        }
    }
    gfx_dirty();
    BltBitMapRastPort(lv_bm, 0, 0, g->rp, 0, bar_y, g->w, bar_h, 0xC0);
    bar_lv = TRUE;
    btn_n = 0;
    spin_x = -1;                    /* (a spinner: in the corner over it) */
    return TRUE;
}

static void bar_buttons(struct Gfx *g, WORD x0, UBYTE fg);
void view_bar(struct Gfx *g, const char *title, const char *detail, const char *hint);

/* A key pressed one of the layout's buttons (VB_*): drawn pressed a moment
 * (a yellow glow), through a picture changed under it; view_bar_tick puts
 * it back */
void view_bar_press(struct Gfx *g, int vb)
{
    static const UBYTE lnb[] = { LNB_PREV, LNB_PLAY, LNB_NEXT, LNB_FULL };
    if (vb < 0 || vb >= VB_COUNT)
        return;
    bar_pressed = (UWORD)LNB_BIT(lnb[vb]);
    bar_press_vb = vb;
    bar_press_until = 0;                    /* (its moment from when it is drawn) */
    if (bar_bm)
        view_bar(g, bar_title, bar_detail, bar_hint);
}

void view_bar_tick(struct Gfx *g)
{
    if (bar_pressed && bar_press_until && (LONG)(time_ms() - bar_press_until) >= 0) {
        bar_pressed = 0;
        bar_press_vb = -1;
        if (bar_bm)
            view_bar(g, bar_title, bar_detail, bar_hint);   /* (raised again) */
    }
}

void view_bar(struct Gfx *g, const char *title, const char *detail, const char *hint)
{
    UBYTE bg = clut ? pen_bg : PEN_BAR, fg = clut ? pen_fg : PEN_WHITE,
          dim = clut ? pen_dim : PEN_TEXT;
    WORD x = GU(g, 6), ty, tw, hw = 0;
    BOOL press = FALSE, show_btns;
    if (clut && !has_pic) {                 /* nothing up: the "loading" pens */
        bg = 0;
        fg = dim = ncolors - 1;
    }
    if (title != bar_title)
        amb_strlcpy(bar_title, title ? title : "", sizeof(bar_title));
    if (detail != bar_detail)
        amb_strlcpy(bar_detail, detail ? detail : "", sizeof(bar_detail));
    if (hint != bar_hint)
        amb_strlcpy(bar_hint, hint ? hint : "", sizeof(bar_hint));
    title = bar_title;
    detail = bar_detail;
    hint = bar_hint;
    if (bar_layout(g, title, detail))
        return;
    /* the classic's: a button pressed (its key, or clicked) shows framed a
     * moment, the buttons shown for it with the keys too */
    if (bar_pressed && bar_press_vb >= 0) {
        if (!bar_press_until)
            bar_press_until = time_ms() + PRESS_MS;
        press = (LONG)(time_ms() - bar_press_until) < 0;
    }
    show_btns = btns || press;
    if (bar_lv)
        view_bar_hide(g);                   /* (the layout's was up: put back first) */
    bar_h = g->font_h + GU(g, 5);
    bar_y = g->h - bar_h;
    if (!bar_bm) {
        bar_bm = AllocBitMap(g->w, bar_h, g->depth, 0, g->rp->BitMap);
        if (bar_bm)
            BltBitMap(g->rp->BitMap, 0, bar_y, bar_bm, 0, 0, g->w, bar_h, 0xC0, 0xFF, NULL);
    }
    gfx_dirty();
    SetWriteMask(g->rp, 0xFF);
    SetAPen(g->rp, GPEN(bg));
    RectFill(g->rp, 0, bar_y, g->w - 1, g->h - 1);
    if (!clut) {
        SetAPen(g->rp, GPEN(PEN_RULE));
        RectFill(g->rp, 0, bar_y, g->w - 1, bar_y + GU(g, 1) - 1);
    }
    ty = bar_y + (bar_h - g->font_h + GU(g, 1)) / 2;
    tw = gfx_textlen(g, title, TS_BOLD);
    if (show_btns) {
        /* the mouse's: previous, play or pause, next at the right end,
         * where the keys' hint would be */
        WORD b0;
        btn_cw = bar_h + GU(g, 4);
        btn_n = btn_full ? VB_COUNT : VB_FULL;
        b0 = g->w - GU(g, 4) - btn_n * btn_cw;
        bar_buttons(g, b0, fg);
        if (press && bar_press_vb < btn_n) {
            /* the pressed one framed: yellow where the UI's colours are, else
             * the picture's lightest (its own colours are all there are) */
            WORD fx = btn_x[bar_press_vb], fy = bar_y + GU(g, 1) + 1, k;
            SetAPen(g->rp, GPEN(clut ? fg : PEN_YELLOW));
            for (k = 0; k < (GU(g, 1) > 1 ? 2 : 1); k++) {
                Move(g->rp, fx + 1 + k, fy + k);
                Draw(g->rp, fx + btn_cw - 2 - k, fy + k);
                Draw(g->rp, fx + btn_cw - 2 - k, g->h - 2 - k);
                Draw(g->rp, fx + 1 + k, g->h - 2 - k);
                Draw(g->rp, fx + 1 + k, fy + k);
            }
        }
        hw = g->w - b0;                     /* (what the text keeps clear of) */
        hint = NULL;
    } else if (hint && hint[0])
        hw = gfx_textlen(g, hint, TS_SMALL);
    gfx_text(g, x, ty, title, fg, bg, g->w - x - (show_btns ? hw + GU(g, 6) : x), TS_BOLD);
    x += tw + GU(g, 10);
    if (detail && detail[0] && x < g->w - GU(g, 6) - (show_btns ? hw : 0)) {
        WORD dw = gfx_textlen(g, detail, TS_SMALL);
        gfx_text(g, x, ty, detail, dim, bg, g->w - GU(g, 6) - (show_btns ? hw : 0) - x, TS_SMALL);
        x += dw + GU(g, 12);
    }
    if (hint && hw && x + hw <= g->w - GU(g, 6))
        gfx_text(g, g->w - GU(g, 6) - hw, ty, hint, dim, bg, 0, TS_SMALL);
    /* the spinner's place, if one turns: left of the hint (or the
     * buttons), after the text */
    spin_x = g->w - (show_btns ? hw : GU(g, 6) + (hw ? hw + GU(g, 10) : 0)) - bar_h / 2;
    if (spin_x - bar_h / 2 < x)
        spin_x = -1;
}

/* The buttons from x0: previous, play (the slideshow paused) or pause,
 * next, in pen fg, drawn as video's are. */
static void bar_buttons(struct Gfx *g, WORD x0, UBYTE fg)
{
    WORD s = bar_h - GU(g, 7), cy = bar_y + (bar_h + GU(g, 1)) / 2, t = s > 14 ? 2 : 1, i, j;
    if (s < 6)
        s = 6;
    SetAPen(g->rp, GPEN(fg));
    for (i = 0; i < btn_n; i++) {
        WORD ix = x0 + i * btn_cw + (btn_cw - s) / 2, iy = cy - s / 2;
        btn_x[i] = x0 + i * btn_cw;
        switch (i) {
        case VB_PREV:                       /* a bar, then a triangle pointing left */
            RectFill(g->rp, ix + s / 5, iy + s / 6, ix + s / 5 + t, iy + s - s / 6);
            for (j = 0; j <= s / 3; j++) {  /* (its base at the right, its tip at the bar) */
                Move(g->rp, ix + s - s / 5 - j, cy - (s / 3 - j));
                Draw(g->rp, ix + s - s / 5 - j, cy + (s / 3 - j));
            }
            break;
        case VB_PLAY:
            if (!btn_playing)               /* paused: play */
                for (j = 0; j <= s / 3; j++) {
                    Move(g->rp, ix + s / 3 + j, iy + s / 6 + j);
                    Draw(g->rp, ix + s / 3 + j, iy + s - s / 6 - j);
                }
            else {
                RectFill(g->rp, ix + s / 4, iy + s / 6, ix + s / 4 + t, iy + s - s / 6);
                RectFill(g->rp, ix + s - s / 4 - t, iy + s / 6, ix + s - s / 4, iy + s - s / 6);
            }
            break;
        case VB_NEXT:                       /* a triangle pointing right, then a bar */
            for (j = 0; j <= s / 3; j++) {
                Move(g->rp, ix + s / 5 + j, cy - (s / 3 - j));
                Draw(g->rp, ix + s / 5 + j, cy + (s / 3 - j));
            }
            RectFill(g->rp, ix + s - s / 5 - t, iy + s / 6, ix + s - s / 5, iy + s - s / 6);
            break;
        case VB_FULL: {                     /* four corners, as video's: out, or in to come back */
            WORD a = s / 5, L = s / 4, c, ccx = ix + s / 2, ccy = iy + s / 2, gap = s / 8 + t;
            for (c = 0; c < 4; c++) {
                WORD dx = c & 1 ? -1 : 1, dy = c & 2 ? -1 : 1, px, py;
                if (btn_full == 1) {
                    px = dx > 0 ? ix + a : ix + s - 1 - a;
                    py = dy > 0 ? iy + a : iy + s - 1 - a;
                } else {
                    px = ccx - dx * gap;
                    py = ccy - dy * gap;
                    dx = -dx;
                    dy = -dy;
                }
                RectFill(g->rp, dx > 0 ? px : px - L + 1, dy > 0 ? py : py - t + 1,
                         dx > 0 ? px + L - 1 : px, dy > 0 ? py + t - 1 : py);
                RectFill(g->rp, dx > 0 ? px : px - t + 1, dy > 0 ? py : py - L + 1,
                         dx > 0 ? px + t - 1 : px, dy > 0 ? py + L - 1 : py);
            }
            break;
        }
        }
    }
}

void view_bar_buttons(BOOL on, BOOL playing, int full)
{
    btns = on;
    btn_playing = playing;
    btn_full = full;
}

BOOL view_bar_has_buttons(void)
{
    return bar_bm && btns;
}

int view_bar_hit(struct Gfx *g, WORD x, WORD y)
{
    int i;
    if (bar_bm && bar_lv && y >= bar_y) {
        static const int vb[] = { VB_PREV, VB_PLAY, VB_NEXT, VB_FULL };
        for (i = 0; i < vc.n && i < 4; i++)
            if (x >= vc.at[i].x && x < vc.at[i].x + vc.at[i].w && y >= vc.at[i].y &&
                y < vc.at[i].y + vc.at[i].h)
                return vb[i];
        return -1;
    }
    if (!bar_bm || !btns || y < bar_y || y >= g->h)
        return -1;
    for (i = 0; i < btn_n; i++)
        if (x >= btn_x[i] && x < btn_x[i] + btn_cw)
            return i;
    return -1;
}

BOOL view_bar_at(struct Gfx *g, WORD y)
{
    (void)g;
    return bar_bm && y >= bar_y;
}

/* The pointer while the mouse is in use (it moved), hidden again with the
 * bar. */
void view_pointer(struct Gfx *g, BOOL on)
{
    if (on == ptr_shown || !blank)
        return;
    if (on)
        ClearPointer(g->win);
    else
        SetPointer(g->win, blank, 1, 16, 0, 0);
    ptr_shown = on;
}

BOOL view_pointer_shown(void)
{
    return ptr_shown;
}

/* Eight dots round (cx, cy), radius r, the one at phase lit and larger. */
static void spin_dots(struct Gfx *g, WORD cx, WORD cy, WORD r, UWORD phase, UBYTE fg, UBYTE dim)
{
    static const BYTE dx[8] = { 0, 70, 100, 70, 0, -70, -100, -70 };
    static const BYTE dy[8] = { -100, -70, 0, 70, 100, 70, 0, -70 };
    WORD d = r / 4 > 1 ? r / 4 : 1, i;
    for (i = 0; i < 8; i++) {
        WORD x = cx + dx[i] * r / 100, y = cy + dy[i] * r / 100;
        BOOL lit = i == (phase & 7);
        WORD h = lit ? d : (d > 1 ? d - 1 : 0);
        SetAPen(g->rp, GPEN(lit ? fg : dim));
        RectFill(g->rp, x - h, y - h, x + h, y + h);
    }
}

static void bar_pens(UBYTE *bg, UBYTE *fg, UBYTE *dim)
{
    *bg = clut ? pen_bg : PEN_BAR;
    *fg = clut ? pen_fg : PEN_WHITE;
    *dim = clut ? pen_dim : PEN_TEXT;
    if (clut && !has_pic) {
        *bg = 0;
        *fg = *dim = ncolors - 1;
    }
}

/* A turning spinner while the next picture comes: in the bar when it is
 * up, else small in the bottom right corner, over the picture shown (put
 * back by view_spin_hide), so a slideshow's picture stays in view. */
void view_spin(struct Gfx *g, UWORD phase)
{
    UBYTE bg, fg, dim;
    bar_pens(&bg, &fg, &dim);
    gfx_dirty();
    SetWriteMask(g->rp, 0xFF);
    if (!bar_lv && (bar_bm || (!has_pic && spin_x >= 0 && bar_h))) {
        WORD r = bar_h / 3;
        if (spin_x < 0)
            return;
        SetAPen(g->rp, GPEN(bg));
        RectFill(g->rp, spin_x - r - 2, bar_y + 2, spin_x + r + 2, bar_y + bar_h - 1);
        spin_dots(g, spin_x, bar_y + bar_h / 2, r, phase, fg, dim);
        return;
    }
    if (!spin_bm) {
        spin_s = g->font_h + GU(g, 4);
        spin_cx = g->w - GU(g, 6) - spin_s / 2;
        spin_cy = (bar_lv && bar_bm ? bar_y : g->h) - GU(g, 4) - spin_s / 2;   /* (over the layout's bar) */
        if (!(spin_bm = AllocBitMap(spin_s, spin_s, g->depth, 0, g->rp->BitMap)))
            return;
        BltBitMap(g->rp->BitMap, spin_cx - spin_s / 2, spin_cy - spin_s / 2, spin_bm, 0, 0,
                  spin_s, spin_s, 0xC0, 0xFF, NULL);
    }
    SetAPen(g->rp, GPEN(bg));
    RectFill(g->rp, spin_cx - spin_s / 2, spin_cy - spin_s / 2, spin_cx - spin_s / 2 + spin_s - 1,
             spin_cy - spin_s / 2 + spin_s - 1);
    spin_dots(g, spin_cx, spin_cy, spin_s * 3 / 8, phase, fg, dim);
}

/* The corner spinner gone, what it covered put back. */
void view_spin_hide(struct Gfx *g)
{
    if (!spin_bm)
        return;
    gfx_dirty();
    BltBitMapRastPort(spin_bm, 0, 0, g->rp, spin_cx - spin_s / 2, spin_cy - spin_s / 2, spin_s,
                      spin_s, 0xC0);
    WaitBlit();
    FreeBitMap(spin_bm);
    spin_bm = NULL;
}

/* ---- scale */
/* Pixel shape in units where a lowres PAL pixel is 4 x 4: width 4 lowres,
 * 2 hires, 1 superhires; height 4 non-laced, 2 laced. */
static void src_units(const struct PicInfo *pi, ULONG *wu, ULONG *hu)
{
    BOOL ilbm = amb_stricmp(pi->fmt, "ILBM") == 0;
    ULONG m = pi->mode;
    *wu = 4;
    *hu = 4;
    if (ilbm) {
        if ((m & SUPER_KEY) == SUPER_KEY || pi->w >= 1280)
            *wu = 1;
        else if ((m & HIRES_KEY) || pi->w >= 640)
            *wu = 2;
        if ((m & LORESLACE_KEY) || pi->h >= 400)
            *hu = 2;
    }
    /* AGS-style grabs: 2.5:1 or wider is every other line of a screen */
    if ((ULONG)pi->w * *hu * 2 >= (ULONG)pi->h * *wu * 5)
        *hu *= 2;
}

static ULONG gcd(ULONG a, ULONG b)
{
    while (b) {
        ULONG t = a % b;
        a = b;
        b = t;
    }
    return a ? a : 1;
}

void view_fit(UWORD gw, UWORD gh, BOOL tall, const struct PicInfo *pi, ULONG *dw, ULONG *dh,
              char *scale, LONG max)
{
    ULONG wu, hu, swu = 1, shu = tall ? 2 : 1, bx, by, c, k, ew, eh;
    char t[24];
    src_units(pi, &wu, &hu);
    bx = wu * shu;
    by = hu * swu;
    c = gcd(bx, by);
    bx /= c;
    by /= c;
    ew = (ULONG)pi->w * bx;
    eh = (ULONG)pi->h * by;
    k = gw / ew;
    if (gh / eh < k)
        k = gh / eh;
    if (k >= 1) {
        *dw = ew * k;
        *dh = eh * k;
        if (bx == by)
            sprintf(t, "%lux", k);
        else
            sprintf(t, "%lu x %lu", bx * k, by * k);
    } else {
        *dw = gw;
        *dh = eh * gw / ew;
        if (*dh > gh) {
            *dh = gh;
            *dw = ew * gh / eh;
        }
        sprintf(t, "%lu%%", *dw * 100 / (ULONG)pi->w);
    }
    if (!*dw)
        *dw = 1;
    if (!*dh)
        *dh = 1;
    if (scale)
        amb_strlcpy(scale, t, max);
}

static void fit(struct Gfx *g, const struct PicInfo *pi, ULONG *dw, ULONG *dh, char *scale, LONG max)
{
    view_fit(g->w, g->h, gfx_mode_tall(g->mode), pi, dw, dh, scale, max);
}

/* ---- Ambiance's own readers first, the datatypes for the rest (PNG, GIF,
 * a progressive JPEG, a HAM or deep IFF, a format the user added): the
 * same picture, quicker, and a PBM, which no datatype here reads. A big
 * JPEG is decoded at 1/2, 1/4 or 1/8 straight away (the datatype made all
 * of it first). */
BOOL view_jpeg_card, view_last_own, view_own_off;

struct Thumb *view_own_read(const char *path, UWORD gw, UWORD gh, BOOL tall, BOOL truecol, LONG maxcol,
                            struct PicInfo *pi)
{
    struct Thumb *t;
    if (view_own_off)
        return NULL;
    if ((t = ilbm_thumb(path, 0, 0, FALSE, TRUE, 256, pi))) {
        t->raw = 1;                         /* its own size and colours: shown as they fit */
        return t;
    }
    if ((t = zz_view_jpeg(path, gw, gh, tall, truecol ? THUMB_DEEP : maxcol, pi, view_screen16)))
        return t;                           /* decoded on the card, at the size shown */
    if (view_jpeg_card && !zz_view_on)
        return NULL;                        /* (the card's datatype: quicker than the 68k) */
    return jpeg_view_read(path, gw, gh, tall, truecol ? THUMB_DEEP : maxcol, pi);
}

/* ---- showing a picture */
static void fill_pic(struct Gfx *g, UBYTE pen);
static void rgb_forget(void);
static void drop_picture(struct Gfx *g)
{
    if (!bar_keep)
        view_bar_hide(g);
    if (clut && has_pic)
        fade(g, shown, FALSE);
    if (obj) {
        DisposeDTObject(obj);
        obj = NULL;
    }
    has_pic = FALSE;
    rgb_forget();
    if (clut) {
        all_black(g);
        fill_pic(g, 0);
    } else {
        fill(g, black_pen >= 0 ? black_pen : GPEN(PEN_BG));
    }
}

/* The picture's own pixels as a bitmap the screen can take, for the direct
 * route: the datatype's planar bitmap on a native screen, else its pixels
 * read as colour numbers and written into a bitmap like the screen's. */
static struct BitMap *direct_bitmap(struct Gfx *g, Object *o, ULONG sw, ULONG sh, BOOL *ours)
{
    struct BitMap *src = NULL, *bm;
    UBYTE *buf;
    struct RastPort trp;
    struct pdtBlitPixelArray pbpa;
    *ours = FALSE;
    GetDTAttrs(o, PDTA_BitMap, (ULONG)&src, TAG_END);
    if (src && g->planar)
        return src;
    bm = AllocBitMap(sw, sh, g->depth, BMF_CLEAR, g->rp->BitMap);
    if (!bm)
        return NULL;
    if (src) {                              /* planar source on a chunky screen */
        BltBitMap(src, 0, 0, bm, 0, 0, sw, sh, 0xC0, 0xFF, NULL);
        WaitBlit();
        *ours = TRUE;
        return bm;
    }
    if (GfxBase->LibNode.lib_Version < 40 || !(buf = AllocVec(sw * sh, MEMF_ANY))) {
        FreeBitMap(bm);
        return NULL;
    }
    pbpa.MethodID = PDTM_READPIXELARRAY;
    pbpa.pbpa_PixelData = buf;
    pbpa.pbpa_PixelFormat = PBPAFMT_LUT8;
    pbpa.pbpa_PixelArrayMod = sw;
    pbpa.pbpa_Left = 0;
    pbpa.pbpa_Top = 0;
    pbpa.pbpa_Width = sw;
    pbpa.pbpa_Height = sh;
    if (!DoMethodA(o, (Msg)&pbpa)) {       /* not DoDTMethodA: see gfx.c own_remap */
        FreeVec(buf);
        FreeBitMap(bm);
        return NULL;
    }
    InitRastPort(&trp);
    trp.BitMap = bm;
    WriteChunkyPixels(&trp, 0, 0, sw - 1, sh - 1, buf, sw);
    FreeVec(buf);
    *ours = TRUE;
    return bm;
}

static void show_message(struct Gfx *g, const char *s)
{
    if (kept) {                             /* (the one left up for a transition) */
        kept = FALSE;
        fill(g, black_pen >= 0 ? black_pen : GPEN(PEN_BG));
    }
    if (clut) {
        ULONG grey = 0xAAAAAAAAUL;
        SetRGB32(&g->scr->ViewPort, ncolors - 1, grey, grey, grey);
        shown[(ncolors - 1) * 3] = shown[(ncolors - 1) * 3 + 1] = shown[(ncolors - 1) * 3 + 2] = grey;
    }
    view_bar(g, s, "", "");
    if (bar_bm && !bar_keep) {              /* nothing under it worth keeping (kept up: the
                                             * new picture's part goes there) */
        FreeBitMap(bar_bm);
        bar_bm = NULL;
    }
}

/* What the spinners cover: worth nothing once a new picture comes. */
static void spin_forget(void)
{
    if (spin_bm) {
        WaitBlit();
        FreeBitMap(spin_bm);
        spin_bm = NULL;
    }
}

/* ---- transitions (true colour): from what is on the screen in u (the
 * last picture, or black) to nb, the next one as u is to look. Tiles: nb
 * copied a tile at a time, at random or swept across, over TR_TILES_MS.
 * Fades: the pixels mixed by the CPU, as many steps as fit in TR_FADE_MS
 * (a slow Amiga: few); one that takes too long goes on in tiles. */
#define TR_TILES_MS 600
#define TR_FADE_MS 800
#define TR_SLOW_MS 300          /* a fade's step longer than this: tiles instead */

/* A transition's step shown: a window's buffer copied in, a double
 * buffered screen flipped (at the vertical blank: TRUE, the step paced) */
static BOOL tr_show(struct Gfx *g, WORD x, WORD y, WORD w, WORD h)
{
    gfx_dirty();
    if (g->wb) {
        gfx_window_show_rect(g, x, y, x + w - 1, y + h - 1);   /* (a window: its buffer, copied in) */
        return FALSE;
    }
    return gfx_dbuf_active() && gfx_present(g);
}

static void tr_tiles(struct Gfx *g, struct BitMap *nb, WORD ux, WORD uy, WORD uw, WORD uh,
                     BOOL sweep, ULONG ms)
{
    WORD t = g->h >= 480 ? 32 : 16, nx = (uw + t - 1) / t, ny = (uh + t - 1) / t;
    LONG n = (LONG)nx * ny, i, done = 0;
    UWORD *order = AllocVec(n * sizeof(UWORD), MEMF_ANY);
    ULONG t0 = time_ms(), seed = t0 | 1;
    if (!order) {
        BltBitMapRastPort(nb, 0, 0, g->rp, ux, uy, uw, uh, 0xC0);
        tr_show(g, ux, uy, uw, uh);
        return;
    }
    if (sweep) {
        /* by diagonals, top left to bottom right */
        LONG d, k = 0;
        for (d = 0; d < nx + ny - 1; d++)
            for (i = 0; i < nx; i++)
                if (d - i >= 0 && d - i < ny)
                    order[k++] = (UWORD)((d - i) * nx + i);
    } else {
        for (i = 0; i < n; i++)
            order[i] = (UWORD)i;
        for (i = n - 1; i > 0; i--) {       /* shuffled */
            LONG j;
            UWORD x;
            seed = seed * 1103515245UL + 12345;
            j = (LONG)((seed >> 8) % (ULONG)(i + 1));
            x = order[i];
            order[i] = order[j];
            order[j] = x;
        }
    }
    while (done < n) {
        ULONG el = time_ms() - t0;
        LONG upto = el >= ms ? n : (LONG)(n * el / ms) + 1;
        if (upto > n)
            upto = n;
        for (; done < upto; done++) {
            WORD tx = order[done] % nx, ty = order[done] / nx, w = t, h = t;
            if (tx * t + w > uw)
                w = uw - tx * t;
            if (ty * t + h > uh)
                h = uh - ty * t;
            BltBitMapRastPort(nb, tx * t, ty * t, g->rp, ux + tx * t, uy + ty * t, w, h, 0xC0);
        }
        if (!tr_show(g, ux, uy, uw, uh))
            WaitTOF();
    }
    FreeVec(order);
}

static void rgb_forget(void)
{
    FreeVec(last_rgb);
    FreeVec(new_rgb);
    last_rgb = new_rgb = NULL;
}

/* A thumb's pixels as RGB, 3 bytes each (NULL: no memory) */
/* Kept only with room to spare (4 MB in one piece besides): a fade does
 * without (it reads the screen back, as before), a decode does not */
#define RGB_SPARE (4UL << 20)
static UBYTE *thumb_rgb(const struct Thumb *t)
{
    ULONG n = (ULONG)t->w * t->h * 3, x, y, v;
    UBYTE *b = AvailMem(MEMF_ANY | MEMF_LARGEST) >= n + RGB_SPARE ? AllocVec(n, MEMF_ANY) : NULL, *d = b;
    if (!b)
        return NULL;
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++) {
            v = t->argb ? t->argb[y * t->mod + x] : t->pal[t->px[y * t->mod + x]];
            *d++ = (UBYTE)(v >> 16);
            *d++ = (UBYTE)(v >> 8);
            *d++ = (UBYTE)v;
        }
    return b;
}

/* An area (uw x uh RGB at buf) as the screen has it: the background, and
 * rgb (w x h) at x, y in it */
static void rgb_area(UBYTE *buf, WORD uw, WORD uh, ULONG bg, const UBYTE *rgb, WORD x, WORD y, WORD w,
                     WORD h)
{
    ULONG i, n = (ULONG)uw * uh;
    WORD r;
    UBYTE br = (UBYTE)(bg >> 16), bgg = (UBYTE)(bg >> 8), bb = (UBYTE)bg;
    if (!br && !bgg && !bb)
        memset(buf, 0, n * 3);
    else
        for (i = 0; i < n; i++) {
            buf[i * 3] = br;
            buf[i * 3 + 1] = bgg;
            buf[i * 3 + 2] = bb;
        }
    if (rgb)
        for (r = 0; r < h; r++)
            CopyMem((APTR)(rgb + (ULONG)r * w * 3), buf + ((ULONG)(y + r) * uw + x) * 3, (ULONG)w * 3);
}

/* the colour the viewer clears to (fill()'s pen), as 0xRRGGBB */
static ULONG bg_rgb(struct Gfx *g)
{
    ULONG c[3];
    if (black_pen >= 0)
        return 0;
    GetRGB32(g->scr->ViewPort.ColorMap, GPEN(PEN_BG), 1, c);
    return (c[0] >> 24) << 16 | (c[1] >> 24) << 8 | (c[2] >> 24);
}

/* FALSE: no memory (or no cybergraphics), nothing done. The new picture
 * is at nx, ny (dw x dh) in nb. */
static BOOL tr_fade(struct Gfx *g, struct BitMap *nb, WORD ux, WORD uy, WORD uw, WORD uh,
                    BOOL through, WORD nx, WORD ny, WORD dw, WORD dh)
{
    ULONG n = (ULONG)uw * uh * 3, t0, i;
    UBYTE *o, *nw, *out, ta[256], tb[256];
    struct RastPort nrp;
    char m[160];
    int steps = 0, kept_old = 0, kept_new = 0;
    ULONG tr;
    if (!CyberGfxBase || !(o = AllocVec(n * 3, MEMF_ANY)))
        return FALSE;
    nw = o + n;
    out = nw + n;
    InitRastPort(&nrp);
    nrp.BitMap = nb;
    tr = time_ms();
    /* the old: as it is on screen (the background, and the last picture
     * where it is, from fast RAM); else read back off the screen */
    if (!kept || (last_rgb && last_w == pic_w && last_h == pic_h && pic_x >= ux && pic_y >= uy &&
                  pic_x + pic_w <= ux + uw && pic_y + pic_h <= uy + uh)) {
        rgb_area(o, uw, uh, bg_rgb(g), kept ? last_rgb : NULL, pic_x - ux, pic_y - uy, pic_w, pic_h);
        kept_old = 1;
    } else
        ReadPixelArray(o, 0, 0, uw * 3, g->rp, ux, uy, uw, uh, RECTFMT_RGB);
    /* the new: black, and it at nx, ny (nb was cleared, then it drawn in) */
    if (new_rgb && new_w == dw && new_h == dh) {
        rgb_area(nw, uw, uh, 0, new_rgb, nx, ny, dw, dh);
        kept_new = 1;
    } else
        ReadPixelArray(nw, 0, 0, uw * 3, &nrp, 0, 0, uw, uh, RECTFMT_RGB);
    tr = time_ms() - tr;
    t0 = time_ms();
    for (;;) {
        ULONG el = time_ms() - t0, k, ts = time_ms();
        if (el >= TR_FADE_MS)
            break;
        k = el * 256 / TR_FADE_MS;          /* 0..255: how far */
        if (through) {
            /* the old to black, then black to the new */
            ULONG a = k < 128 ? 255 - k * 2 : 0, b = k < 128 ? 0 : (k - 128) * 2;
            for (i = 0; i < 256; i++) {
                ta[i] = (UBYTE)(i * a >> 8);
                tb[i] = (UBYTE)(i * b >> 8);
            }
        } else {
            for (i = 0; i < 256; i++) {
                ta[i] = (UBYTE)(i * (256 - k) >> 8);
                tb[i] = (UBYTE)(i * k >> 8);
            }
        }
        for (i = 0; i < n; i++)
            out[i] = (UBYTE)(ta[o[i]] + tb[nw[i]]);
        WritePixelArray(out, 0, 0, uw * 3, g->rp, ux, uy, uw, uh, RECTFMT_RGB);
        tr_show(g, ux, uy, uw, uh);
        steps++;
        if (time_ms() - ts > TR_SLOW_MS) {
            /* too slow here for a fade worth the name: the rest in tiles */
            sprintf(m, "a fade's step took %lu ms (%ld x %ld): the rest in tiles",
                    (unsigned long)(time_ms() - ts), (long)uw, (long)uh);
            amb_log("viewer", m);
            FreeVec(o);
            tr_tiles(g, nb, ux, uy, uw, uh, FALSE, TR_TILES_MS / 2);
            return TRUE;
        }
    }
    FreeVec(o);
    BltBitMapRastPort(nb, 0, 0, g->rp, ux, uy, uw, uh, 0xC0);   /* the last step: the new one */
    tr_show(g, ux, uy, uw, uh);
    sprintf(m, "%s: %ld steps in %lu ms (%ld x %ld); the two pictures %s in %lu ms",
            through ? "fade" : "cross-fade", (long)steps, (unsigned long)(time_ms() - t0), (long)uw,
            (long)uh, kept_old && kept_new ? "from fast RAM" : kept_old || kept_new ? "one read back"
            : "read back", (unsigned long)tr);
    amb_log("viewer", m);
    return TRUE;
}

/* The new picture (tmp, dw x dh) shown at its place by the transition
 * chosen, from what is on screen; FALSE if it could not be (no memory):
 * the caller draws it at once. */
static BOOL transition(struct Gfx *g, struct BitMap *tmp, WORD dw, WORD dh)
{
    WORD nx = (g->w - dw) / 2, ny = (g->h - dh) / 2, ux = nx, uy = ny, ux1 = nx + dw,
         uy1 = ny + dh, uw, uh;
    struct BitMap *nb;
    if (view_transition == VT_CUT || clut)
        return FALSE;
    if (kept) {                             /* the old picture's place too */
        if (pic_x < ux)
            ux = pic_x;
        if (pic_y < uy)
            uy = pic_y;
        if (pic_x + pic_w > ux1)
            ux1 = pic_x + pic_w;
        if (pic_y + pic_h > uy1)
            uy1 = pic_y + pic_h;
    }
    uw = ux1 - ux;
    uh = uy1 - uy;
    if (!(nb = AllocBitMap(uw, uh, g->depth, BMF_CLEAR, g->rp->BitMap)))
        return FALSE;
    /* (around it black: a cleared bitmap is black in true colour) */
    BltBitMap(tmp, 0, 0, nb, nx - ux, ny - uy, dw, dh, 0xC0, 0xFF, NULL);
    WaitBlit();
    if (view_transition == VT_TILES || view_transition == VT_WIPE ||
        !tr_fade(g, nb, ux, uy, uw, uh, view_transition == VT_FADE, nx - ux, ny - uy, dw, dh))
        tr_tiles(g, nb, ux, uy, uw, uh, view_transition == VT_WIPE, TR_TILES_MS);
    WaitBlit();
    FreeBitMap(nb);
    return TRUE;
}

BOOL view_show(struct Gfx *g, const char *path, const char *label, struct PicInfo *pi,
               char *scale, LONG scalemax, APTR pre, BOOL pre_remapped,
               struct Thumb *pre_thumb, const struct PicInfo *pre_info)
{
    struct BitMapHeader *bmh = NULL;
    struct BitMap *src = NULL, *tmp;
    struct BitScaleArgs bsa;
    struct ColorMap *cm = g->scr->ViewPort.ColorMap;
    BOOL direct = FALSE, own_src = FALSE, made = FALSE, own = FALSE;
    Object *deep = NULL;                    /* decoded, for the own route */
    struct PicInfo own_pi;
    ULONG *target = NULL, sw, sh, dw, dh;
    UBYTE pens[256];
    LONG npens = 0, i;
    Object *o = NULL;
    char msg[160];

    if (has_pic && !clut && view_transition != VT_CUT) {
        /* the bar and the spinner off it first, and seen to be: a window
         * shows only the picture's part during the transition, which
         * drew into a bar still showing beside it */
        view_spin_hide(g);
        view_bar_hide(g);
        gfx_present(g);
    }
    spin_forget();
    FreeVec(new_rgb);                       /* (one left by a picture that failed) */
    new_rgb = NULL;
    /* AGA: a layout's controls up stay up through the change (their colours
     * the copper's: neither the fade nor the new colours reach them) */
    bar_keep = clut && bar_cop && bar_lv && bar_bm;
    if (has_pic && !clut && view_transition != VT_CUT) {
        /* left up, for the transition to this one */
        if (obj) {
            DisposeDTObject(obj);
            obj = NULL;
        }
        has_pic = FALSE;
        kept = TRUE;
    } else {
        kept = FALSE;
        drop_picture(g);
    }
    if (!DataTypesBase) {
        pic_dispose(pre);
        return FALSE;
    }
    if (!pre && !pre_thumb && !kept) {
        sprintf(msg, _("Loading %.80s"), label);
        show_message(g, msg);
    }
    /* Ambiance's own readers first (not read ahead: read now) */
    if (!pre && !pre_thumb &&
        (pre_thumb = view_own_read(path, g->w, g->h, gfx_mode_tall(g->mode), !clut, view_pic_colours(g),
                                   &own_pi)))
        pre_info = &own_pi;
    view_last_own = pre_thumb && (pre_thumb->raw || !strcmp(pre_info->cls, "jdec"));

    /* an own reader's, at its own size: its colours register for register
     * where they fit (as the datatype's, the direct route below), else made
     * to fit and its colours cut down (the own route) */
    if (clut && pre_thumb && pre_thumb->raw) {
        struct Thumb *t = pre_thumb;
        ULONG nreg = 1UL << (pre_info->depth <= 8 ? pre_info->depth : 8);
        pre_thumb = NULL;
        if (nreg <= ncolors && (nreg <= POINTER_PEN0 || ncolors <= POINTER_PEN0 + 3) &&
            (target = AllocVec(ncolors * 3 * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR)) &&
            (src = AllocBitMap(t->w, t->h, g->depth, BMF_CLEAR, g->rp->BitMap))) {
            gfx_chunky(g, src, t->px, t->w, t->h, t->mod);
            own_src = TRUE;
            sw = t->w;
            sh = t->h;
            *pi = *pre_info;
            for (i = 0; i < (LONG)nreg; i++) {
                ULONG c = t->pal[i];
                target[i * 3] = ((c >> 16) & 255) * 0x01010101UL;
                target[i * 3 + 1] = ((c >> 8) & 255) * 0x01010101UL;
                target[i * 3 + 2] = (c & 255) * 0x01010101UL;
                pens[npens++] = (UBYTE)i;
            }
            if (nreg < ncolors) {
                pen_border = ncolors - 1;
            } else {
                ULONG lo = ~0UL;
                for (i = 0; i < npens; i++)
                    if (luma(target + pens[i] * 3) < lo) {
                        lo = luma(target + pens[i] * 3);
                        pen_border = pens[i];
                    }
            }
            direct = TRUE;
        } else {
            ULONG fw, fh;
            struct Thumb *f;
            FreeVec(target);
            target = NULL;
            fit(g, pre_info, &fw, &fh, scale, scalemax);
            f = thumb_pick(t, fw, fh);
            if (f && !thumb_reduce(f, view_pic_colours(g))) {
                thumb_free(f);
                f = NULL;
            }
            pre_thumb = f;                  /* (the own route's, as one the loader made) */
        }
        thumb_free(t);
    }
    /* a true-colour screen: an own reader's pixels into a bitmap like it */
    if (!clut && pre_thumb) {
        struct Thumb *t = pre_thumb;
        pre_thumb = NULL;
        if (CyberGfxBase && (src = AllocBitMap(t->w, t->h, g->depth, BMF_MINPLANES, g->rp->BitMap))) {
            struct RastPort rp;
            ULONG *row = NULL, x, y;
            InitRastPort(&rp);
            rp.BitMap = src;
            if (t->argb) {
                WritePixelArray(t->argb, 0, 0, (UWORD)(t->w * 4), &rp, 0, 0, t->w, t->h, RECTFMT_ARGB);
            } else if ((row = AllocVec((ULONG)t->w * 4, MEMF_ANY))) {
                for (y = 0; y < t->h; y++) {
                    const UBYTE *p = t->px + y * t->mod;
                    for (x = 0; x < t->w; x++)
                        row[x] = t->pal[p[x]];
                    WritePixelArray(row, 0, 0, (UWORD)(t->w * 4), &rp, 0, (UWORD)y, t->w, 1, RECTFMT_ARGB);
                }
                FreeVec(row);
            } else {
                FreeBitMap(src);
                src = NULL;
            }
            if (src) {
                WaitBlit();
                own = own_src = TRUE;
                sw = t->w;
                sh = t->h;
                *pi = *pre_info;
                fit(g, pi, &dw, &dh, scale, scalemax);
                if (!t->raw) {
                    made = TRUE;            /* made to fit already (averaged, by jdec's reader) */
                    dw = t->w;
                    dh = t->h;
                    if (view_transition == VT_XFADE || view_transition == VT_FADE) {
                        FreeVec(new_rgb);   /* its RGB kept for the fades */
                        if ((new_rgb = thumb_rgb(t))) {
                            new_w = t->w;
                            new_h = t->h;
                        }
                    }
                }
            }
        }
        thumb_free(t);
    }

    /* direct: a picture that fits the colour table, not remapped (pre: one
     * the loader decoded ahead, unremapped on a colour-table screen) */
    if (clut && !direct && !pre_thumb && (!pre || !pre_remapped)) {
        if (pre) {
            o = pre;
            pre = NULL;
        } else {
            o = NewDTObject((APTR)path, DTA_GroupID, GID_PICTURE, PDTA_Remap, FALSE,
                            PDTA_DestMode, PMODE_V43, TAG_END);
            if (o)
                DoDTMethod(o, NULL, NULL, DTM_PROCLAYOUT, NULL, (ULONG)TRUE);
        }
        if (o) {
            ULONG mode = 0, ncol = 0, *cregs = NULL;
            GetDTAttrs(o, PDTA_BitMapHeader, (ULONG)&bmh, PDTA_ModeID, (ULONG)&mode,
                       PDTA_CRegs, (ULONG)&cregs, PDTA_NumColors, (ULONG)&ncol, TAG_END);
            if (mode == (ULONG)INVALID_ID)
                mode = 0;
            if (bmh && bmh->bmh_Width && bmh->bmh_Height && cregs && ncol &&
                bmh->bmh_Depth <= 8 && (1UL << bmh->bmh_Depth) <= ncolors && !(mode & HAM_KEY) &&
                ((1UL << bmh->bmh_Depth) <= POINTER_PEN0 || ncolors <= POINTER_PEN0 + 3)) {
                /* (more colours: the own route, its registers round the pointer's) */
                sw = bmh->bmh_Width;
                sh = bmh->bmh_Height;
                src = direct_bitmap(g, o, sw, sh, &own_src);
                if (src) {
                    LONG n = 1L << bmh->bmh_Depth;
                    pic_info(o, bmh, pi);
                    target = AllocVec(ncolors * 3 * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR);
                    if (target) {
                        if (ncol > (ULONG)n)
                            ncol = n;
                        CopyMem(cregs, target, ncol * 3 * sizeof(ULONG));
                        if ((mode & EXTRAHALFBRITE_KEY) && n == 64 && ncol <= 32)
                            for (i = 0; i < 32 * 3; i++)
                                target[32 * 3 + i] = (target[i] >> 1) & 0x7F7F7F7FUL;
                        for (i = 0; i < (ncol > 32 || n <= 32 ? (LONG)ncol : n); i++)
                            pens[npens++] = i;
                        /* the border: a spare register set to black, or
                         * the picture's own darkest colour */
                        if (n < ncolors) {
                            pen_border = ncolors - 1;
                        } else {
                            ULONG lo = ~0UL;
                            for (i = 0; i < npens; i++)
                                if (luma(target + pens[i] * 3) < lo) {
                                    lo = luma(target + pens[i] * 3);
                                    pen_border = pens[i];
                                }
                        }
                        direct = TRUE;
                    }
                }
            }
            if (!direct) {
                if (src && own_src)
                    FreeBitMap(src);
                src = NULL;
                own_src = FALSE;
                deep = o;                   /* for the own route */
                o = NULL;
            }
        }
    }

    /* own: its own colours at the size it is shown */
    if (!direct && (deep || pre_thumb)) {
        struct Thumb *t = NULL;
        bmh = NULL;
        if (deep)
            GetDTAttrs(deep, PDTA_BitMapHeader, (ULONG)&bmh, TAG_END);
        if (pre_thumb || (bmh && bmh->bmh_Width && bmh->bmh_Height)) {
            if (pre_thumb) {
                *pi = *pre_info;
                fit(g, pi, &dw, &dh, scale, scalemax);
                t = pre_thumb;              /* made ahead, by the loader */
                pre_thumb = NULL;
                dw = t->w;
                dh = t->h;
            } else {
                pic_info(deep, bmh, pi);
                fit(g, pi, &dw, &dh, scale, scalemax);
                t = thumb_make(deep, dw, dh, view_pic_colours(g));
            }
            if (t &&
                (target = AllocVec(ncolors * 3 * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR)) &&
                (src = AllocBitMap(dw, dh, g->depth, BMF_CLEAR, g->rp->BitMap))) {
                ULONG n = (ULONG)t->mod * t->h;
                UBYTE map[256];
                for (i = 0; i < t->ncol && i < 256; i++) {
                    ULONG c = t->pal[i];
                    LONG pn = i + 1;        /* register 0 is the border's; the pointer's skipped */
                    if (ncolors > POINTER_PEN0 + 3 && pn >= POINTER_PEN0)
                        pn += 3;
                    if (pn >= ncolors)
                        pn = ncolors - 1;
                    map[i] = (UBYTE)pn;
                    target[pn * 3] = ((c >> 16) & 255) * 0x01010101UL;
                    target[pn * 3 + 1] = ((c >> 8) & 255) * 0x01010101UL;
                    target[pn * 3 + 2] = (c & 255) * 0x01010101UL;
                    pens[npens++] = (UBYTE)pn;
                }
                for (i = 0; i < (LONG)n; i++)
                    t->px[i] = map[t->px[i]];
                gfx_chunky(g, src, t->px, dw, dh, t->mod);
                own_src = TRUE;
                pen_border = 0;
                sw = dw;
                sh = dh;
                direct = made = TRUE;
            } else {
                FreeVec(target);
                target = NULL;
            }
            thumb_free(t);
        }
        if (deep)
            DisposeDTObject(deep);
        deep = NULL;
    }
    thumb_free(pre_thumb);                  /* not used (cannot be) */

    /* remap: into the screen's free pens (or its true colour) */
    if (!direct && !own) {
        bmh = NULL;
        if (pre && pre_remapped && !clut) {
            o = pre;                        /* decoded ahead into true colour */
            pre = NULL;
        } else {
            pic_dispose(pre);
            pre = NULL;
            o = NewDTObject((APTR)path, DTA_GroupID, GID_PICTURE, PDTA_Screen, (ULONG)g->scr,
                            PDTA_Remap, TRUE, PDTA_DestMode, PMODE_V43,
                            OBP_Precision, PRECISION_IMAGE, PDTA_FreeSourceBitMap, TRUE, TAG_END);
            if (o && !DoDTMethod(o, NULL, NULL, DTM_PROCLAYOUT, NULL, (ULONG)TRUE)) {
                DisposeDTObject(o);
                o = NULL;
            }
        }
        if (!o && !clut && (src = jpeg_bitmap(path, g->w, g->h, g->rp->BitMap, &sw, &sh, pi))) {
            /* no datatype took it (a camera's Exif JPEG, say): read by
             * Ambiance itself, in true colour */
            own_src = TRUE;
            amb_log("viewer", "no datatype took it: the JPEG read by Ambiance (jdec)");
        } else {
            if (!o) {
                sprintf(msg, _("Could not show %.80s"), label);
                show_message(g, msg);
                return FALSE;
            }
            GetDTAttrs(o, PDTA_BitMapHeader, (ULONG)&bmh, PDTA_DestBitMap, (ULONG)&src, TAG_END);
            if (!src)
                GetDTAttrs(o, PDTA_BitMap, (ULONG)&src, TAG_END);
            if (!src || !bmh || !bmh->bmh_Width || !bmh->bmh_Height) {
                DisposeDTObject(o);
                sprintf(msg, _("Could not show %.80s"), label);
                show_message(g, msg);
                return FALSE;
            }
            sw = bmh->bmh_Width;
            sh = bmh->bmh_Height;
            pic_info(o, bmh, pi);
        }
        if (clut) {
            UBYTE *alloc = NULL;
            ULONG na = 0;
            target = AllocVec(ncolors * 3 * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR);
            if (target)
                GetRGB32(cm, 0, ncolors, target);
            GetDTAttrs(o, PDTA_NumAlloc, (ULONG)&na, PDTA_Allocated, (ULONG)&alloc, TAG_END);
            for (i = 0; alloc && i < (LONG)na && npens < 256; i++)
                pens[npens++] = alloc[i];
            if (target) {
                target[0] = target[1] = target[2] = 0;      /* pen 0: the border */
                if (!npens)
                    for (i = 1; i < ncolors; i++)
                        pens[npens++] = i;
            }
            pen_border = 0;
        }
    }

    if (!made)
        fit(g, pi, &dw, &dh, scale, scalemax);
    tmp = made ? src : AllocBitMap(dw, dh, g->depth, BMF_CLEAR, g->rp->BitMap);
    if (!tmp) {
        if (own_src)
            FreeBitMap(src);
        if (o)
            DisposeDTObject(o);
        FreeVec(target);
        sprintf(msg, _("Not enough memory for %.70s"), label);
        show_message(g, msg);
        return FALSE;
    }
    memset(&bsa, 0, sizeof(bsa));
    bsa.bsa_DestWidth = dw;
    bsa.bsa_DestHeight = dh;
    bsa.bsa_SrcWidth = sw;
    bsa.bsa_SrcHeight = sh;
    bsa.bsa_XSrcFactor = sw;
    bsa.bsa_YSrcFactor = sh;
    bsa.bsa_XDestFactor = dw;
    bsa.bsa_YDestFactor = dh;
    bsa.bsa_SrcBitMap = src;
    bsa.bsa_DestBitMap = tmp;
    if (made)
        own_src = FALSE;                    /* already its size: tmp is it */
    else
        BitMapScale(&bsa);

    if (clut) {
        all_black(g);                       /* drawn unseen, then faded in */
        fill_pic(g, pen_border);
        if (direct) {
            CopyMem(target, shown, ncolors * 3 * sizeof(ULONG));
            if (pen_border == ncolors - 1 && (1UL << pi->depth) < ncolors)
                shown[pen_border * 3] = shown[pen_border * 3 + 1] = shown[pen_border * 3 + 2] = 0;
        } else if (target) {
            CopyMem(target, shown, ncolors * 3 * sizeof(ULONG));
        }
        pick_bar_pens(pens, npens);
    } else if (!kept && view_transition != VT_CUT) {
        fill(g, black_pen >= 0 ? black_pen : GPEN(PEN_BG));    /* (faded in from black) */
    } else if (view_transition == VT_CUT) {
        fill(g, black_pen >= 0 ? black_pen : GPEN(PEN_BG));
    }
    gfx_dirty();
    if (!transition(g, tmp, (WORD)bsa.bsa_DestWidth, (WORD)bsa.bsa_DestHeight)) {
        WORD bx = (WORD)((g->w - bsa.bsa_DestWidth) / 2), by = (WORD)((g->h - bsa.bsa_DestHeight) / 2),
             bw = (WORD)bsa.bsa_DestWidth, bh = (WORD)bsa.bsa_DestHeight;
        if (kept)
            fill(g, black_pen >= 0 ? black_pen : GPEN(PEN_BG));
        if (bar_keep && bar_bm && by + bh > bar_y) {
            /* the part under the bar into what the bar keeps, the rest on screen */
            WORD under = by < bar_y ? bar_y : by;
            BltBitMap(tmp, 0, under - by, bar_bm, bx, under - bar_y, bw, by + bh - under, 0xC0, 0xFF, NULL);
            if (under > by)
                BltBitMapRastPort(tmp, 0, 0, g->rp, bx, by, bw, under - by, 0xC0);
        } else {
            BltBitMapRastPort(tmp, 0, 0, g->rp, bx, by, bw, bh, 0xC0);
        }
    }
    bar_keep = FALSE;
    kept = FALSE;
    pic_x = (WORD)((g->w - bsa.bsa_DestWidth) / 2);
    pic_y = (WORD)((g->h - bsa.bsa_DestHeight) / 2);
    pic_w = (WORD)bsa.bsa_DestWidth;
    pic_h = (WORD)bsa.bsa_DestHeight;
    FreeVec(last_rgb);                      /* what is up now, in fast RAM, if it is */
    last_rgb = new_rgb && new_w == pic_w && new_h == pic_h ? new_rgb : NULL;
    if (!last_rgb)
        FreeVec(new_rgb);
    last_w = new_w;
    last_h = new_h;
    new_rgb = NULL;
    WaitBlit();
    FreeBitMap(tmp);
    if (own_src)
        FreeBitMap(src);
    FreeVec(target);
    if (direct && o) {
        DisposeDTObject(o);                 /* its colours are in ours now */
        o = NULL;
    }
    obj = o;
    has_pic = TRUE;
    if (clut)
        fade(g, shown, TRUE);
    return TRUE;
}

void view_end(struct Gfx *g)
{
    struct ColorMap *cm = g->scr->ViewPort.ColorMap;
    view_spin_hide(g);
    view_bar_hide(g);
    if (lv_bm) {
        WaitBlit();
        FreeBitMap(lv_bm);
        lv_bm = NULL;
    }
    if (clut && has_pic)
        fade(g, shown, FALSE);
    if (obj) {
        DisposeDTObject(obj);
        obj = NULL;
    }
    has_pic = FALSE;
    rgb_forget();
    if (clut) {
        all_black(g);
        if (pen0_held)
            ReleasePen(cm, 0);
        pen0_held = FALSE;

        pens_reclaim(g);
    } else if (black_pen >= 0) {
        ReleasePen(cm, black_pen);
        black_pen = -1;
    }
    (void)black_held;
    if (blank) {
        ClearPointer(g->win);
        FreeMem(blank, 6 * sizeof(UWORD));
        blank = NULL;
    }
}

/* The UI's colours back at once, no fade (a layout comes back over a
 * cleared screen and loads its own: faded in after it, these went over
 * the layout's pens - the slideshow left Home in stripes) */
void view_restore_now(struct Gfx *g)
{
    if (clut && saved)
        LoadRGB32(&g->scr->ViewPort, saved);
    FreeVec(saved);
    FreeVec(shown);
    FreeVec(work);
    saved = shown = work = NULL;
}

void view_restore(struct Gfx *g)
{
    if (clut && saved) {
        fade(g, saved + 1, TRUE);
        LoadRGB32(&g->scr->ViewPort, saved);
    }
    FreeVec(saved);
    FreeVec(shown);
    FreeVec(work);
    saved = shown = work = NULL;
}
