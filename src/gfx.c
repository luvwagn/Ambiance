/*
 * Ambiance - screen, palette, font and drawing primitives
 * Copyright (c) 2026 Brian King
 *
 * Sizes are design units (a 256-line layout) times the screen's scale,
 * GU(g, v); see amb.h. The pixel style enlarges its artwork and font by
 * whole pixels; the smooth style draws pre-rendered anti-aliased art
 * (smooth.c).
 */
#include "amb.h"
#include "video.h"

#include <string.h>
#include <graphics/modeid.h>
#include <graphics/gfxbase.h>
#include <graphics/view.h>
#include <datatypes/datatypes.h>
#include <datatypes/datatypesclass.h>
#include <datatypes/pictureclass.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/diskfont.h>
#include <proto/datatypes.h>
#include <clib/alib_protos.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/cybergraphics.h>
#include <proto/layers.h>
#include <proto/lowlevel.h>
#include <proto/gadtools.h>
#include <libraries/gadtools.h>
#include <workbench/workbench.h>
#include <proto/wb.h>
#include <dos/notify.h>
#include <stdio.h>

/* A layout draws the screen (lhost.c, layout.h): the classic drawing is
 * not done, only counted (gfx_off_hits), so the layout knows the screen
 * would have changed and draws it again. Every drawing call here that
 * reaches the screen starts with OFF_VOID or OFF_RET. */
BOOL gfx_off;
ULONG gfx_off_hits;
#define OFF_VOID do { if (gfx_off) { gfx_off_hit(__builtin_return_address(0)); return; } } while (0)
#define OFF_RET(v) do { if (gfx_off) { gfx_off_hit(__builtin_return_address(0)); return (v); } } while (0)

/* Who still draws the classic screen under a layout (Debug's log): each
 * drawing call that returned unseen, by the place that called it, so what
 * does the classic's work for nothing can be found and stopped */
#define OFFH_N 16
static struct { const void *at; ULONG n; } offh[OFFH_N];
static ULONG offh_more;
void gfx_off_hit(const void *at)
{
    int i;
    gfx_off_hits++;
    for (i = 0; i < OFFH_N; i++) {
        if (offh[i].at == at) {
            offh[i].n++;
            return;
        }
        if (!offh[i].at) {
            offh[i].at = at;
            offh[i].n = 1;
            return;
        }
    }
    offh_more++;
}

/* The busiest callers since the last call, as offsets from base (a known
 * function's address: the map file gives the rest), into out */
void gfx_off_report(char *out, LONG max, const void *base)
{
    int i, j, k;
    out[0] = 0;
    for (k = 0; k < 8; k++) {
        ULONG best = 0;
        int bi = -1;
        char one[40];
        for (i = 0; i < OFFH_N; i++)
            if (offh[i].at && offh[i].n > best) {
                best = offh[i].n;
                bi = i;
            }
        if (bi < 0)
            break;
        {
            /* (libnix's sprintf has no "+" flag: the sign by hand) */
            long d = (long)((const char *)offh[bi].at - (const char *)base);
            sprintf(one, "%s%s%ld x%lu", out[0] ? ", " : "", d < 0 ? "-" : "+", d < 0 ? -d : d,
                    (unsigned long)offh[bi].n);
        }
        if ((LONG)(strlen(out) + strlen(one)) < max - 1)
            strcat(out, one);
        offh[bi].n = 0;
    }
    for (j = 0; j < OFFH_N; j++)
        offh[j].at = NULL, offh[j].n = 0;
    if (offh_more) {
        char one[30];
        sprintf(one, " (%lu more)", (unsigned long)offh_more);
        if ((LONG)(strlen(out) + strlen(one)) < max - 1)
            strcat(out, one);
        offh_more = 0;
    }
}

extern struct GfxBase *GfxBase;
extern struct Library *DiskfontBase, *DataTypesBase, *LayersBase, *LowLevelBase;
struct Library *CyberGfxBase;   /* true-colour screens: thumbnails (WriteLUTPixelArray) */
static BOOL dirty;              /* drawn since the last gfx_present (double buffering) */
static BOOL win_plain;          /* a window: the pixel font chosen had no room, Pixelify 12 */

static Object *pic_obj;         /* datatype object of the picture on screen */

static void cache_art(struct Gfx *g);
static void letters_free(void);

/* Main menu labels, set by gfx_menu_labels(): the menu column is made just
 * wide enough for the longest one. */
static const char *const *menu_labels;
static int menu_nlabels;

void gfx_menu_labels(const char *const *labels, int n)
{
    menu_labels = labels;
    menu_nlabels = n;
}

static void set_menu_w(struct Gfx *g, UWORD w)
{
    g->menu_w = w;
    g->pane_x = w + GU(g, 6);
    g->pane_w = g->w - g->pane_x - GU(g, 4);
}

static void layout_metrics(struct Gfx *g)
{
    set_menu_w(g, GU(g, 76));               /* until the font is open */
    g->top = GU(g, 26);
    g->row_h = GU(g, 18);
    g->list_top = GU(g, 44);
    g->list_row_h = GU(g, 14);
    g->footer_y = g->h - GU(g, 12);
}

/* Icon at 3, label at 23, then a margin of 6 after the longest label,
 * measured in the menu's own face. */
static UWORD menu_wide_w;       /* the column with its labels */
static BOOL menu_narrow;        /* icons alone (gfx_menu_narrow) */

static void fit_menu(struct Gfx *g)
{
    WORD longest = 0, w;
    int i;
    for (i = 0; i < menu_nlabels; i++)
        if ((w = gfx_textlen(g, _(menu_labels[i]), TS_BOLD)) > longest)
            longest = w;
    if (longest)
        menu_wide_w = GU(g, 23) + longest + GU(g, 6);
    else
        menu_wide_w = g->menu_w;
    set_menu_w(g, menu_narrow ? GU(g, 22) : menu_wide_w);
}

/* The menu column fitted again (its labels' language changed). */
void gfx_menu_refit(struct Gfx *g)
{
    fit_menu(g);
}

/* The menu column as icons alone (narrow), or with its labels: TRUE if
 * that changed it (the caller lays out and draws everything again). */
BOOL gfx_menu_narrow(struct Gfx *g, BOOL narrow)
{
    if (narrow == menu_narrow || !menu_wide_w)
        return FALSE;
    menu_narrow = narrow;
    set_menu_w(g, narrow ? GU(g, 22) : menu_wide_w);
    return TRUE;
}

/* The menu column's width as icons alone (narrow) or with its labels, and
 * which it is now: for sliding from one to the other. */
UWORD gfx_menu_width(struct Gfx *g, BOOL narrow)
{
    return narrow || !menu_wide_w ? GU(g, 22) : menu_wide_w;
}

BOOL gfx_menu_is_narrow(void)
{
    return menu_narrow;
}

/* The pane's width with the menu's labels shown: text is wrapped to it,
 * so it still fits when the column widens again. */
WORD gfx_pane_w_wide(struct Gfx *g)
{
    return menu_wide_w ? g->w - (menu_wide_w + GU(g, 6)) - GU(g, 4) : g->pane_w;
}

static BOOL laced(const struct Gfx *g);

/* The pixel style's scale (amb.h): RTG a whole factor of its lines/256;
 * the laced screens (640 x 400/512) the size of the font chosen for them
 * (Settings > Style), whose line height over 12 sets the layout. Pixelify
 * Sans is only clean at its own size and whole multiples (24: the artwork
 * doubled too); Galmuri is a pixel font drawn at each of its sizes, so it
 * is clean at 16 and 21 lines, between them. */
const struct LacedFont gfx_laced_fonts[LFONT_COUNT] = {
    { "Pixelify Sans 12", "amb-pixel.font", 12, 1 },
    { "Pixelify Sans 24", "amb-pixel.font", 24, 2 },
    { "Galmuri11", "amb-galmuri11.font", 16, 1 },
    { "Galmuri11 Bold", "amb-galmuri11b.font", 16, 1 },
    { "Galmuri14", "amb-galmuri14.font", 21, 1 },
    { "Galmuri14 Bold", "amb-galmuri14b.font", 21, 1 },
};
int gfx_laced_font = LFONT_DEFAULT;
int gfx_rtg_font = -1;              /* RTG, pixel style: -1 Pixelify at its whole factor */

static BOOL rtg_kind(const struct Gfx *g);

/* The layout with font i is 256 design lines at its ysize/12: room for it. */
BOOL gfx_font_fits(int i, WORD lines)
{
    return i >= 0 && i < LFONT_COUNT && 256L * gfx_laced_fonts[i].ysize / 12 <= lines;
}

/* The one an RTG screen of these lines uses in the pixel style: the one
 * chosen if it fits, else Pixelify Sans at the whole factor (12 or 24). */
int gfx_rtg_font_shown(WORD lines)
{
    if (gfx_font_fits(gfx_rtg_font, lines))
        return gfx_rtg_font;
    return lines / RTG_LINES >= 2 ? 1 : 0;
}

/* The pixel style's font where the screen has a choice (laced, RTG). */
static const struct LacedFont *chosen_font(const struct Gfx *g)
{
    if (g->wb)                              /* a window: the font is its size */
        return g->style == STYLE_PIXEL && gfx_rtg_font >= 0 && !win_plain
                   ? &gfx_laced_fonts[gfx_rtg_font] : NULL;
    if (laced(g))
        return &gfx_laced_fonts[gfx_laced_font];
    if (rtg_kind(g) && g->style == STYLE_PIXEL && gfx_rtg_font >= 0 &&
        gfx_font_fits(gfx_rtg_font, g->h))
        return &gfx_laced_fonts[gfx_rtg_font];
    return NULL;
}

static void pixel_scale(struct Gfx *g)
{
    const struct LacedFont *f = chosen_font(g);
    if (g->wb) {
        g->kint = 1;                        /* Pixelify Sans 12 unless another is chosen */
    } else if (rtg_kind(g)) {
        /* the whole factor again (a font chosen before may have set it) */
        g->kint = g->h / RTG_LINES;
        if (g->kint < 1)
            g->kint = 1;
        if (g->kint > 3)
            g->kint = 3;
    }
    if (f) {
        g->kint = f->kint;
        g->k = (UWORD)(((ULONG)f->ysize << 8) / 12);
    } else {
        g->k = (UWORD)g->kint << 8;
    }
}

static void open_font(struct Gfx *g)
{
    struct TextAttr ta;
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR oldwin = me->pr_WindowPtr;

    g->font = NULL;
    g->font_is_ours = FALSE;
    if (DiskfontBase) {
        ta.ta_Style = FS_NORMAL;
        ta.ta_Flags = FPF_DESIGNED;         /* never a size blown up by diskfont */
        me->pr_WindowPtr = (APTR)-1;
        if (chosen_font(g)) {
            const struct LacedFont *f = chosen_font(g);
            char name[64];
            amb_strlcpy(name, "PROGDIR:Fonts/", sizeof(name));
            amb_strlcat(name, f->file, sizeof(name));
            ta.ta_Name = (STRPTR)name;
            ta.ta_YSize = f->ysize;
            if (!(g->font = OpenDiskFont(&ta)) && g->k != 256) {
                g->k = 256;                 /* not in the Fonts drawer: the 12 at 1x */
                g->kint = 1;
                layout_metrics(g);
            }
            if (g->font)
                amb_log(laced(g) ? "laced font" : "rtg font", f->name);
        }
        if (!g->font) {
            ta.ta_Name = (STRPTR)"PROGDIR:Fonts/amb-pixel.font";
            ta.ta_YSize = 12 * g->kint;     /* 12, 24 or 36: whole-pixel sizes */
            g->font = OpenDiskFont(&ta);
        }
        me->pr_WindowPtr = oldwin;
        g->font_is_ours = g->font != NULL;
    }
    if (!g->font) {
        ta.ta_Name = (STRPTR)"topaz.font";
        ta.ta_YSize = 8;
        ta.ta_Style = FS_NORMAL;
        ta.ta_Flags = FPF_ROMFONT;
        g->font = OpenFont(&ta);
    }
    if (g->font) {
        SetFont(g->rp, g->font);
        g->baseline = g->font->tf_Baseline;
        g->font_h = g->font->tf_YSize;
    }
}

/* ------------------------------------------------------------ modes */
enum { K_LORES, K_HIRES, K_LACED, K_RTG };
#define laced_kind(sm) (modes[sm].kind == K_LACED)

static char wb_label[32];               /* "1280 x 800  RTG" (gfx_wb_mode_set) */
static ULONG wb_mode_id = INVALID_ID;
static UWORD wb_mode_depth;
static BOOL wb_mode_failed;             /* it would not open (card memory): Automatic
                                         * takes a listed size meanwhile */

static struct {
    const char *key, *label;
    UWORD w, h;
    UBYTE kind, pal;
} modes[SM_COUNT] = {
    { "auto",       "Automatic",                 0,   0,   0,       0 },
    /* Workbench's own mode, size and depth on the graphics card: switching
     * between Workbench and Ambiance changes nothing on the monitor. Its
     * size and label are filled in by gfx_wb_mode_set. */
    { "workbench",  wb_label,                    0,   0,   K_RTG,   0 },
    { "ntsc-lores", "320 x 200  NTSC",           320, 200, K_LORES, 0 },
    { "pal-lores",  "320 x 256  PAL",            320, 256, K_LORES, 1 },
    { "ntsc-hires", "640 x 200  NTSC hires",     640, 200, K_HIRES, 0 },
    { "pal-hires",  "640 x 256  PAL hires",      640, 256, K_HIRES, 1 },
    { "ntsc-laced", "640 x 400  NTSC hires laced", 640, 400, K_LACED, 0 },
    { "pal-laced",  "640 x 512  PAL hires laced",  640, 512, K_LACED, 1 },
    { "rtg-640",    "640 x 480  RTG",            640, 480, K_RTG,   0 },
    { "rtg-800",    "800 x 600  RTG",            800, 600, K_RTG,   0 },
    { "rtg-1024",   "1024 x 768  RTG",           1024, 768, K_RTG,  0 },
    /* the large ones: listed where the card has them */
    { "rtg-1280x720",  "1280 x 720  RTG",        1280, 720, K_RTG,  0 },
    { "rtg-1280",      "1280 x 1024  RTG",       1280, 1024, K_RTG, 0 },
    { "rtg-1920x1080", "1920 x 1080  RTG",       1920, 1080, K_RTG, 0 },
    { "rtg-1920",      "1920 x 1200  RTG",       1920, 1200, K_RTG, 0 },
};

static BOOL laced(const struct Gfx *g)
{
    return g->mode >= 0 && g->mode < SM_COUNT && laced_kind(g->mode);
}

static BOOL rtg_kind(const struct Gfx *g)
{
    return g->mode >= 0 && g->mode < SM_COUNT && modes[g->mode].kind == K_RTG;
}

/* The screen's bits a pixel as shown to the user: a 32-bit mode that its
 * driver calls depth 24 (the ZZ9000's BGRA, 4 bytes a pixel) says 32 */
UWORD gfx_bits(const struct Gfx *g)
{
    struct BitMap *bm = g->wb ? (g->rp ? g->rp->BitMap : NULL) : g->scr ? g->scr->RastPort.BitMap : NULL;
    if (g->truecolor && g->depth == 24 && CyberGfxBase && bm &&
        GetCyberMapAttr(bm, CYBRMATTR_ISCYBERGFX) && GetCyberMapAttr(bm, CYBRMATTR_BPPIX) == 4)
        return 32;
    return g->depth;
}

BOOL gfx_laced(int sm)
{
    return sm >= 0 && sm < SM_COUNT && laced_kind(sm);
}

const char *gfx_mode_key(int sm) { return modes[sm].key; }
BOOL gfx_mode_is_rtg(int sm) { return modes[sm].kind == K_RTG; }
BOOL gfx_mode_tall(int sm) { return modes[sm].kind == K_HIRES; }

/* SM_WB as the Workbench screen is now (caps_wb_read: at the start, and
 * when Workbench comes back, perhaps in another mode) */
void gfx_wb_mode_set(const struct Caps *c)
{
    BOOL on = c->rtg && c->wb_rtg && c->wb_id != (ULONG)INVALID_ID;
    if (!on || c->wb_id != wb_mode_id || c->wb_w != modes[SM_WB].w || c->wb_h != modes[SM_WB].h)
        wb_mode_failed = FALSE;         /* another mode: worth trying */
    modes[SM_WB].w = on ? c->wb_w : 0;
    modes[SM_WB].h = on ? c->wb_h : 0;
    wb_mode_id = on ? c->wb_id : (ULONG)INVALID_ID;
    wb_mode_depth = on ? c->wb_depth : 0;
    /* labelled as the other sizes: Settings notes it is Workbench's mode */
    sprintf(wb_label, "%lu x %lu  RTG", (unsigned long)c->wb_w, (unsigned long)c->wb_h);
}

UWORD gfx_mode_depth(int sm)
{
    UWORD d = 0;
    if (sm == SM_WB)
        return wb_mode_depth;
    if (modes[sm].kind == K_RTG)
        caps_find_rtg_mode(modes[sm].w, modes[sm].h, &d);
    return d;
}
const char *gfx_mode_label(int sm) { return modes[sm].label; }

/* Two modes of the same size (a listed one and Workbench's) */
BOOL gfx_mode_same_size(int a, int b)
{
    return modes[a].w && modes[a].w == modes[b].w && modes[a].h == modes[b].h;
}

int gfx_mode_from_key(const char *key)
{
    int i;
    for (i = 0; i < SM_COUNT; i++)
        if (amb_stricmp(key, modes[i].key) == 0)
            return i;
    return -1;
}

static ULONG mode_id(int sm)
{
    ULONG mon = modes[sm].pal ? PAL_MONITOR_ID : NTSC_MONITOR_ID;
    if (sm == SM_WB)
        return wb_mode_id;
    switch (modes[sm].kind) {
    case K_LORES: return mon | LORES_KEY;
    case K_HIRES: return mon | HIRES_KEY;
    case K_LACED: return mon | HIRESLACE_KEY;
    default:      return caps_find_rtg_mode(modes[sm].w, modes[sm].h, NULL);
    }
}

/* Why a mode cannot be used here, or NULL when it can. Hires modes need
 * AGA: the UI and logo use 32 pens, more than ECS hires can show. */
const char *gfx_mode_problem(const struct Caps *c, int sm)
{
    ULONG id;
    if (sm == SM_AUTO)
        return NULL;
    if (modes[sm].kind == K_RTG && !c->rtg)
        return _("needs a graphics card");
    if (sm == SM_WB && (!c->wb_rtg || !modes[SM_WB].w))
        return _("not available");      /* Workbench on the chipset: not listed */
    if ((modes[sm].kind == K_HIRES || modes[sm].kind == K_LACED) && !c->aga)
        return _("needs AGA");
    id = mode_id(sm);
    if (id == (ULONG)INVALID_ID || ModeNotAvailable(id))
        return _("not available");
    return NULL;
}

/* What "Automatic" means. Workbench on the graphics card: Workbench's own
 * mode (SM_WB), so the monitor does not change mode between them; if that
 * will not do, the largest of Ambiance's RTG sizes up to 1024 x 768 that
 * fits the Workbench's screen, 640 x 480 if it is smaller than all of
 * them - no switch between the card and the chipset on start and exit.
 * Otherwise hires on AGA, lowres before it, in the machine's own video
 * standard, falling back to the other standard. */
int gfx_mode_auto(const struct Caps *c)
{
    if (c->wb_rtg && c->rtg && !wb_mode_failed && !gfx_mode_problem(c, SM_WB))
        return SM_WB;
    if (c->wb_rtg && c->rtg) {
        int m, best = -1;
        for (m = SM_RTG_640; m <= SM_RTG_1024; m++)
            if (!gfx_mode_problem(c, m) && (best < 0 ||
                (modes[m].w <= c->wb_w && modes[m].h <= c->wb_h)))
                best = m;
        if (best >= 0)
            return best;
    }
    int first = c->aga ? (c->pal ? SM_PAL_HIRES : SM_NTSC_HIRES)
                       : (c->pal ? SM_PAL_LORES : SM_NTSC_LORES);
    int other = c->aga ? (c->pal ? SM_NTSC_HIRES : SM_PAL_HIRES)
                       : (c->pal ? SM_NTSC_LORES : SM_PAL_LORES);
    if (!gfx_mode_problem(c, first))
        return first;
    if (!gfx_mode_problem(c, other))
        return other;
    return first;
}

/* The smooth style's files, one a screen height (tools/mksmooth.py),
 * tallest first. A screen of another height (Workbench's: 1280 x 800) uses
 * the tallest at or below it, at its scale; the layout flows into the rest,
 * as in a window. */
static const UWORD sm_heights[] = { 1200, 1080, 1024, 768, 720, 600, 480, 384 };

static BOOL sm_file_there(UWORD lines)
{
    char path[48];
    BPTR l;
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR oldwin = me->pr_WindowPtr;
    sprintf(path, "PROGDIR:Fonts/amb-smooth/%lu", (unsigned long)lines);
    me->pr_WindowPtr = (APTR)-1;
    l = Lock((CONST_STRPTR)path, SHARED_LOCK);
    me->pr_WindowPtr = oldwin;
    if (l)
        UnLock(l);
    return l != 0;
}

/* The smooth file for a screen this tall: 0 none */
static UWORD sm_lines_for(UWORD h)
{
    int i;
    for (i = 0; i < (int)(sizeof(sm_heights) / sizeof(sm_heights[0])); i++)
        if (sm_heights[i] <= h && sm_file_there(sm_heights[i]))
            return sm_heights[i];
    return 0;
}

/* Can this screen mode show this style? Smooth needs a 15-bit or deeper
 * RTG mode and a pre-rendered file for its height or under. */
BOOL gfx_style_possible(const struct Caps *c, int smode, int style)
{
    if (style == STYLE_PIXEL)
        return TRUE;
    if (smode == SM_AUTO || gfx_mode_problem(c, smode))
        smode = gfx_mode_auto(c);
    if (modes[smode].kind != K_RTG || gfx_mode_depth(smode) < 8)
        return FALSE;
    return sm_lines_for(modes[smode].h) != 0;
}

static void blk_reserve(struct Gfx *g);

/* ------------------------------------------------------------ window
 * A window on the Workbench screen (claude/workbench-window.md, step 1):
 * a fixed size, the Medium text size (the 480 smooth set; the pixel style
 * at 1x, as on a 640 x 480 screen), 640 x 480 inside if the Workbench has
 * room. Only on a 15-bit or deeper Workbench on the graphics card:
 * pictures, thumbnails and video go to it as RGB, needing no pens, and
 * Ambiance's 16 colours are pens obtained from Workbench (gfx_penmap)
 * rather than its own 0-15, which are Workbench's there. Everything is
 * drawn into a buffer of our own (a layer on a bitmap in the Workbench's
 * format, so the blits that write g->rp->BitMap straight land in it) and
 * copied into the window by gfx_present. */
BOOL gfx_window_wanted;
BOOL gfx_close_asked;
BOOL gfx_iconify_asked;
BOOL gfx_iconify_gadget;
BOOL gfx_mini_asked;            /* the window's zoom gadget: the mini player (main.c) */
ULONG gfx_resized_at;           /* a NEWSIZE's time (0 none): laid out again once it settles */
UBYTE gfx_penmap[NUM_UI_PENS] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
#define WIN_DW 512          /* inside, design units: as a 640 x 480 screen's layout */
#define WIN_DH 384
#define WIN_MIN_DW 480      /* the smallest it may be, design units */
#define WIN_MIN_DH 256
/* Settings > Display > Text size (smooth): the smooth set each uses, as a
 * full screen of those lines would; the window is WIN_DW x WIN_DH design
 * units at its scale (Small 512 x 384 pixels, Medium 640 x 480, Large
 * 800 x 600), or as large as Workbench allows. In the pixel style the
 * font chosen (Settings > Display > Style) is the size. */
int gfx_text_size = TSIZE_MEDIUM;
static const UWORD tsize_lines[TSIZE_COUNT] = { 384, 480, 600, 768 };   /* (768: a big Workbench) */
#define WIN_LINES (tsize_lines[win_tsize])
static int win_tsize = TSIZE_MEDIUM;        /* the size the window has (may be smaller) */
static WORD win_left = -1, win_top = -1;    /* where it was: reopened there (after a game) */
static WORD win_iw, win_ih;                 /* its size inside, as last left (0: not yet) */
static UWORD win_k;                         /* ...at this scale (another: its own size) */
static const struct NewMenu *win_nm;        /* its menus (main.c's, translated) */
static struct Menu *win_menu;
static APTR win_vi;
struct Library *GadToolsBase;
static UBYTE wb_pen[NUM_UI_PENS + 32];      /* pens obtained from Workbench, let go at close */
static UWORD wb_npen;
static struct BitMap *wbuf_bm;              /* the buffer drawn into */
static struct Layer_Info *wbuf_li;
static struct Layer *wbuf_lay;
static ULONG wst_n, wst_sum, wst_max, wst_first, wst_all;  /* presents (Debug) */

/* The window's borders on this Workbench, and the most the inside can be. */
static void wb_box(struct Screen *wb, WORD *bw, WORD *bh, WORD *maxw, WORD *maxh)
{
    WORD bt = wb->WBorTop + (wb->Font ? wb->Font->ta_YSize : 8) + 1;
    *bw = wb->WBorLeft + wb->WBorRight;
    *bh = bt + wb->WBorBottom;
    *maxw = wb->Width - *bw;
    *maxh = wb->Height - (wb->BarHeight + 1) - *bh;
}

/* Does a window of scale k (x 256) have room for its smallest here? */
static BOOL k_fits(UWORD k, WORD mw, WORD mh)
{
    return (LONG)WIN_MIN_DW * k / 256 <= mw && (LONG)WIN_MIN_DH * k / 256 <= mh;
}

static BOOL wb_room(WORD *mw, WORD *mh)
{
    struct Screen *wb = LockPubScreen(NULL);
    WORD bw, bh;
    if (!wb)
        return FALSE;
    wb_box(wb, &bw, &bh, mw, mh);
    UnlockPubScreen(NULL, wb);
    return TRUE;
}

/* A window in the pixel style with laced font i: room for it here? */
BOOL gfx_window_font_fits(int i)
{
    WORD mw, mh;
    return i >= 0 && i < LFONT_COUNT && wb_room(&mw, &mh) &&
           k_fits((UWORD)(((ULONG)gfx_laced_fonts[i].ysize << 8) / 12), mw, mh);
}

/* Text size i: room for its window here? */
BOOL gfx_window_size_fits(int i)
{
    WORD mw, mh;
    return i >= 0 && i < TSIZE_COUNT && wb_room(&mw, &mh) &&
           k_fits((UWORD)(((ULONG)tsize_lines[i] << 8) / RTG_LINES), mw, mh);
}

/* The pixel font shown (Settings): on a screen, as gfx_rtg_font_shown; in
 * a window, the one chosen if it fits, else Pixelify Sans 12. */
int gfx_font_shown(const struct Gfx *g)
{
    if (!g->wb)
        return gfx_rtg_font_shown(g->h);
    return gfx_rtg_font >= 0 && !win_plain ? gfx_rtg_font : 0;
}

int gfx_window_tsize(void)
{
    return win_tsize;
}

const char *gfx_window_problem(const struct Caps *c)
{
    static char why[80];
    struct Screen *wb;
    ULONG d;
    WORD bw, bh, mw, mh;
    if (!c->rtg || !c->wb_rtg)
        return "Workbench is not on the graphics card";
    if (!(wb = LockPubScreen(NULL)))
        return "Workbench is not open";
    d = GetBitMapAttr(wb->RastPort.BitMap, BMA_DEPTH);
    wb_box(wb, &bw, &bh, &mw, &mh);
    UnlockPubScreen(NULL, wb);
    if (d < 15) {
        sprintf(why, "Workbench is %lu-bit: a window needs 15 bits or more", (unsigned long)d);
        return why;
    }
    if (!k_fits(256, mw, mh)) {             /* not even at Small */
        sprintf(why, "Workbench has room for %ld x %ld inside a window, under %ld x %ld",
                (long)mw, (long)mh, (long)WIN_MIN_DW, (long)WIN_MIN_DH);
        return why;
    }
    return NULL;
}

/* A pen of Workbench's in this colour (8 bits a gun), held until the window
 * closes: one already that colour, or a free one made it. */
UBYTE gfx_obtain_rgb(struct Gfx *g, UBYTE r, UBYTE gg, UBYTE b)
{
    LONG p;
    if (wb_npen >= sizeof(wb_pen))
        return GPEN(PEN_TEXT);
    p = ObtainBestPen(g->scr->ViewPort.ColorMap, r * 0x01010101UL, gg * 0x01010101UL,
                      b * 0x01010101UL, OBP_Precision, PRECISION_EXACT, TAG_END);
    if (p < 0)
        return GPEN(PEN_TEXT);
    wb_pen[wb_npen++] = (UBYTE)p;
    return (UBYTE)p;
}

/* Where the buffer is: the card's memory (in no list of the system's), or
 * Fast or Chip RAM (a buffer outside the card is copied over the bus at
 * every present). */
static const char *wbuf_where(void)
{
    APTR base = NULL, lk;
    ULONG t;
    if (!wbuf_bm || !CyberGfxBase || !GetCyberMapAttr(wbuf_bm, CYBRMATTR_ISCYBERGFX))
        return "not a graphics card bitmap";
    if ((lk = LockBitMapTags(wbuf_bm, LBMI_BASEADDRESS, (ULONG)&base, TAG_END)))
        UnLockBitMap(lk);
    if (!base)
        return "where, it would not say";
    t = TypeOfMem(base);
    return t & MEMF_CHIP ? "in Chip RAM" : t ? "in Fast RAM" : "in the card's memory";
}

void gfx_window_log(struct Gfx *g)
{
    char m[200];
    if (!g->wb || !wst_n)
        return;
    sprintf(m, "%lu presents (%lu in all): %lu ms on average, longest %lu, the first %lu; "
               "%lu x %lu, %lu-bit, the buffer %s",
            (unsigned long)wst_n, (unsigned long)wst_all, (unsigned long)(wst_sum / wst_n),
            (unsigned long)wst_max, (unsigned long)wst_first, (unsigned long)g->w,
            (unsigned long)g->h, (unsigned long)g->depth, wbuf_where());
    amb_log("window", m);
    wst_n = wst_sum = wst_max = 0;
}

static void win_stat(struct Gfx *g, ULONG ms)
{
    if (!wst_all++)
        wst_first = ms;
    wst_n++;
    wst_sum += ms;
    if (ms > wst_max)
        wst_max = ms;
    if (wst_all == 1 || wst_n >= 500)
        gfx_window_log(g);
}

/* The buffer's x, y, w x h copied into the window, never past its inside
 * as it is now: resized smaller, the buffer is the old size until the
 * layout follows (RESIZE_SETTLE later), and copied whole it drew over the
 * window's right and bottom borders, which stayed so. */
static void grip_stamp(struct Gfx *g);

static void win_copy(struct Gfx *g, WORD x, WORD y, WORD w, WORD h)
{
    struct Window *win = g->win;
    WORD iw = win->Width - win->BorderLeft - win->BorderRight,
         ih = win->Height - win->BorderTop - win->BorderBottom;
    if (x + w > iw)
        w = iw - x;
    if (y + h > ih)
        h = ih - y;
    if (w > 0 && h > 0) {
        WORD s = gfx_window_grip(g);
        BltBitMapRastPort(wbuf_bm, x, y, win->RPort, win->BorderLeft + x, win->BorderTop + y, w, h,
                          0xC0);
        if (s && x + w > g->w - s && y + h > g->h - s && !gfx_fs_on())
            grip_stamp(g);                  /* the corner copied over: the grip again */
    }
}

static void win_free(struct Gfx *g)
{
    UWORD i;
    if (wbuf_lay)
        DeleteLayer(0, wbuf_lay);
    if (wbuf_li)
        DisposeLayerInfo(wbuf_li);
    WaitBlit();
    if (wbuf_bm)
        FreeBitMap(wbuf_bm);
    wbuf_lay = NULL;
    wbuf_li = NULL;
    wbuf_bm = NULL;
    if (g->scr)
        for (i = 0; i < wb_npen; i++)
            ReleasePen(g->scr->ViewPort.ColorMap, wb_pen[i]);
    wb_npen = 0;
    for (i = 0; i < NUM_UI_PENS; i++)
        gfx_penmap[i] = (UBYTE)i;
}

/* The buffer drawn into: the window's inside (g->w x g->h), a friend of
 * Workbench's bitmap (so in its format, and on the card if there is room),
 * a layer on it at 0,0; g->rp its RastPort. */
static BOOL wbuf_make(struct Gfx *g)
{
    struct BitMap *bm = AllocBitMap(g->w, g->h, g->depth, BMF_MINPLANES, g->scr->RastPort.BitMap);
    struct Layer_Info *li = bm && LayersBase ? NewLayerInfo() : NULL;
    struct Layer *lay = li ? CreateUpfrontLayer(li, bm, 0, 0, g->w - 1, g->h - 1, LAYERSIMPLE,
                                                NULL) : NULL;
    if (!lay) {
        if (li)
            DisposeLayerInfo(li);
        if (bm)
            FreeBitMap(bm);
        return FALSE;
    }
    wbuf_bm = bm;
    wbuf_li = li;
    wbuf_lay = lay;
    g->rp = lay->rp;
    return TRUE;
}

/* Its menus (Project: About, Settings, Full screen, Quit), from main.c's
 * NewMenu, laid out in Workbench's font. */
void gfx_window_menus(const struct NewMenu *nm)
{
    win_nm = nm;
}

static void win_menus_off(struct Gfx *g)
{
    if (win_menu && g->win)
        ClearMenuStrip(g->win);
    if (win_menu)
        FreeMenus(win_menu);
    if (win_vi)
        FreeVisualInfo(win_vi);
    win_menu = NULL;
    win_vi = NULL;
}

static void win_menus_for(struct Gfx *g, struct Window *w)
{
    if (!win_nm || !w)
        return;
    if (!GadToolsBase && !(GadToolsBase = OpenLibrary((CONST_STRPTR)"gadtools.library", 39)))
        return;
    if (!(win_vi = GetVisualInfo(g->scr, TAG_END)) || !(win_menu = CreateMenus(win_nm, TAG_END)) ||
        !LayoutMenus(win_menu, win_vi, GTMN_NewLookMenus, TRUE, TAG_END) ||
        !SetMenuStrip(w, win_menu)) {
        amb_log("window", "its menus could not be made");
        win_menus_off(g);
    }
}

static void win_menus_on(struct Gfx *g)
{
    win_menus_for(g, g->win);
}

/* Made again (the language changed). */
void gfx_window_menus_again(struct Gfx *g)
{
    if (!g->wb)
        return;
    win_menus_off(g);
    win_menus_on(g);
}

/* The menu item a MENUPICK code names (its UserData), 0 none; the next of
 * several picked in one go through *code. */
ULONG gfx_window_menu_pick(UWORD *code)
{
    struct MenuItem *mi;
    if (!win_menu || *code == MENUNULL || !(mi = ItemAddress(win_menu, *code)))
        return 0;
    *code = mi->NextSelect;
    return (ULONG)GTMENUITEM_USERDATA(mi);
}

/* The right button: over the title bar the menus; over the inside, Back
 * (the window traps it). A common Workbench trick: the window's flag set
 * and cleared as the pointer moves. */
void gfx_window_rmb(struct Gfx *g, WORD y)
{
    BOOL trap;
    if (!g->wb || !g->win || !win_menu)
        return;
    trap = y >= g->win->BorderTop;
    if (trap == !!(g->win->Flags & WFLG_RMBTRAP))
        return;
    Forbid();
    if (trap)
        g->win->Flags |= WFLG_RMBTRAP;
    else
        g->win->Flags &= ~WFLG_RMBTRAP;
    Permit();
}

/* Resized: the buffer made again at the window's new inside, the layout's
 * metrics with it. FALSE if nothing changed (or no memory for the new
 * buffer: the old size kept, what fits of it shown). */
BOOL gfx_window_resize(struct Gfx *g)
{
    WORD w, h;
    struct BitMap *obm = wbuf_bm;
    struct Layer_Info *oli = wbuf_li;
    struct Layer *olay = wbuf_lay;
    struct TextFont *font;
    WORD ow = g->w, oh = g->h;
    if (!g->wb || !g->win)
        return FALSE;
    w = g->win->Width - g->win->BorderLeft - g->win->BorderRight;
    h = g->win->Height - g->win->BorderTop - g->win->BorderBottom;
    if (w == g->w && h == g->h)
        return FALSE;
    font = g->rp->Font;
    g->w = w;
    g->h = h;
    WaitBlit();
    if (!wbuf_make(g)) {
        wbuf_bm = obm;
        wbuf_li = oli;
        wbuf_lay = olay;
        g->rp = olay->rp;
        g->w = ow;
        g->h = oh;
        amb_log("window", "no memory for a buffer of its new size: as it was");
        return FALSE;
    }
    DeleteLayer(0, olay);
    DisposeLayerInfo(oli);
    FreeBitMap(obm);
    SetFont(g->rp, font);
    SetDrMd(g->rp, JAM1);
    layout_metrics(g);
    fit_menu(g);
    if (g->sm) {
        g->font_h = sm_cell_h(g->sm);
        g->baseline = sm_baseline(g->sm);
    }
    win_iw = w;
    win_ih = h;
    win_k = g->k;
    dirty = TRUE;
    RefreshWindowFrame(g->win);             /* its borders and gadgets, clean */
    return TRUE;
}

/* Our own sizing grip in the inside's bottom right corner (Intuition's
 * size gadget would take a whole thick bottom border): its size, 0 none. */
WORD gfx_window_grip(const struct Gfx *g)
{
    return g->wb && g->win ? GU(g, 11) : 0;
}

/* The grip (three diagonal lines, as Workbench's own), drawn on the window
 * itself over what was copied there, so it stays on top of whatever the
 * corner holds (the footer, or the content when the footer is hidden). */
static void grip_stamp(struct Gfx *g)
{
    struct RastPort *rp = g->win->RPort;
    WORD s = gfx_window_grip(g), i, t = GU(g, 1) > 1 ? GU(g, 1) : 1,
         x1 = g->win->BorderLeft + g->w - 1, y1 = g->win->BorderTop + g->h - 1;
    if (!s || g->w + g->win->BorderLeft + g->win->BorderRight > g->win->Width ||
        g->h + g->win->BorderTop + g->win->BorderBottom > g->win->Height)
        return;                             /* (resized smaller, not laid out yet) */
    SetAPen(rp, GPEN(PEN_DIM));
    for (i = 1; i <= 3; i++) {
        WORD d = s * i / 3 - GU(g, 2), j;
        for (j = 0; j < t; j++) {
            Move(rp, x1 - d + j, y1 - GU(g, 1));
            Draw(rp, x1 - GU(g, 1), y1 - d + j);
        }
    }
}

/* Sized by the grip: the inside asked for (kept within its limits and the
 * screen); the window follows (NEWSIZE then lays it out). */
void gfx_window_size_to(struct Gfx *g, WORD iw, WORD ih)
{
    struct Window *win = g->win;
    WORD bw, bh, minw, minh, maxw, maxh;
    if (!g->wb || !win)
        return;
    bw = win->BorderLeft + win->BorderRight;
    bh = win->BorderTop + win->BorderBottom;
    minw = (WORD)((LONG)WIN_MIN_DW * g->k / 256);
    minh = (WORD)((LONG)WIN_MIN_DH * g->k / 256);
    maxw = win->WScreen->Width - win->LeftEdge - bw;
    maxh = win->WScreen->Height - win->TopEdge - bh;
    if (iw > maxw)
        iw = maxw;
    if (ih > maxh)
        ih = maxh;
    if (iw < minw)
        iw = minw;
    if (ih < minh)
        ih = minh;
    if (iw + bw != win->Width || ih + bh != win->Height)
        ChangeWindowBox(win, win->LeftEdge, win->TopEdge, iw + bw, ih + bh);
}

/* The grip dragged (the main loop's and a video's): a press on it begins,
 * the mouse's moves size the window, its release ends. x, y as the message
 * gives them (the window's, borders included). TRUE: the message was the
 * grip's. */
static struct { BOOL on; WORD mx, my, w, h; } sizing;

BOOL gfx_window_sizing(struct Gfx *g, ULONG cls, UWORD code, WORD mx, WORD my)
{
    struct Screen *sc;
    WORD x, y, s;
    if (!g->wb || !g->win) {
        sizing.on = FALSE;
        return FALSE;
    }
    sc = g->win->WScreen;
    x = mx - g->win->BorderLeft;
    y = my - g->win->BorderTop;
    s = gfx_window_grip(g);
    if (cls == IDCMP_MOUSEBUTTONS && code == SELECTDOWN && s &&
        x >= g->w - s && y >= g->h - s && x < g->w && y < g->h) {
        sizing.on = TRUE;
        sizing.mx = sc->MouseX;
        sizing.my = sc->MouseY;
        sizing.w = g->w;
        sizing.h = g->h;
        return TRUE;
    }
    if (!sizing.on)
        return FALSE;
    if (cls == IDCMP_MOUSEMOVE)
        gfx_window_size_to(g, sizing.w + sc->MouseX - sizing.mx, sizing.h + sc->MouseY - sizing.my);
    else if (cls == IDCMP_MOUSEBUTTONS && code == SELECTUP)
        sizing.on = FALSE;
    else if (cls == IDCMP_INACTIVEWINDOW)
        sizing.on = FALSE;
    return TRUE;
}

/* ---- Workbench closing and coming back (its screen mode changed, say).
 * Intuition can close Workbench's screen only with no windows but its
 * drawers on it, and says so with a requester otherwise. workbench.library
 * (V45 on: OS 3.5, 3.9, 3.2) calls a hook before it shuts down and when it
 * is back: here, in Workbench's process, the first signals Ambiance and
 * waits (3 s at most) for its window to close, so the screen closes
 * cleanly; the second signals it to open again on the new one. */
struct Library *WorkbenchBase;
static struct Hook wbw_hook;
static struct Task *wbw_task;
static BYTE wbw_bit = -1;
static volatile BOOL wbw_open;          /* our window is on Workbench now */
static volatile UBYTE wbw_ev;           /* GFX_WB_* asked, for the main loop */
static BOOL wbw_on, wbw_hooked;
static volatile BOOL wbw_want_back;  /* full screen, a window wanted: changes watched */
/* Without the hook (workbench.library V40: OS 3.0, 3.1): the prefs whose
 * change makes IPrefs reset Workbench watched as IPrefs watches them, the
 * window closed at once, and Workbench seen to go and come back. */
static const char *const wbw_files[] = {
    "ENV:Sys/screenmode.prefs", "ENV:Sys/overscan.prefs", "ENV:Sys/font.prefs" };
#define WBW_NFILES 3
#define WBW_SAME_MS 5000                /* not gone by then: it was not reset */
static struct NotifyRequest wbw_nr[WBW_NFILES];
static UBYTE wbw_nr_on;                 /* bit a file watched */
static struct Screen *wbw_old;          /* (compared only, never used) */
static BOOL wbw_seen_gone;
static ULONG wbw_t0;

static ULONG wbw_func(register struct Hook *h __asm("a0"),
                      register struct SetupCleanupHookMsg *m __asm("a1"),
                      register APTR o __asm("a2"))
{
    (void)h;
    (void)o;
    if (m->schm_State == SCHMSTATE_TryCleanup || m->schm_State == SCHMSTATE_Cleanup) {
        if (wbw_open) {
            int n;
            wbw_ev = GFX_WB_CLOSING;
            Signal(wbw_task, 1UL << wbw_bit);
            for (n = 0; n < 150 && wbw_open; n++)
                Delay(1);
        }
    } else if (m->schm_State == SCHMSTATE_Setup) {
        if (wbw_ev == GFX_WB_GONE) {
            wbw_ev = GFX_WB_BACK;
            Signal(wbw_task, 1UL << wbw_bit);
        }
    }
    return 0;
}

/* The hook installed (once, with the first window), and taken out. */
static void wbw_start(void)
{
    struct TagItem t[2];
    int i;
    if (wbw_on)
        return;
    if (wbw_bit < 0 && (wbw_bit = AllocSignal(-1)) < 0)
        return;
    wbw_task = FindTask(NULL);
    wbw_on = TRUE;
    /* the prefs watched, on every version: Intuition puts up its "close
     * all windows" requester before it asks Workbench to shut down, so
     * Workbench's hook comes too late for a screen mode change */
    for (i = 0; i < WBW_NFILES; i++) {
        struct NotifyRequest *nr = &wbw_nr[i];
        memset(nr, 0, sizeof(*nr));
        nr->nr_Name = (STRPTR)wbw_files[i];
        nr->nr_Flags = NRF_SEND_SIGNAL;
        nr->nr_stuff.nr_Signal.nr_Task = wbw_task;
        nr->nr_stuff.nr_Signal.nr_SignalNum = (UBYTE)wbw_bit;
        if (StartNotify(nr))
            wbw_nr_on |= 1 << i;
    }
    amb_log("window", wbw_nr_on ? "Workbench's prefs watched (ScreenMode, Overscan, Font)"
                                 : "Workbench's prefs not watched (no notification)");
    /* and Workbench's own hook (V45 on), for its other ways of closing */
    if (!WorkbenchBase && !(WorkbenchBase = OpenLibrary((CONST_STRPTR)"workbench.library", 45)))
        return;
    wbw_hook.h_Entry = (HOOKFUNC)(APTR)wbw_func;
    t[0].ti_Tag = WBCTRLA_AddSetupCleanupHook;
    t[0].ti_Data = (ULONG)&wbw_hook;
    t[1].ti_Tag = TAG_DONE;
    if (WorkbenchControlA(NULL, t)) {
        wbw_hooked = TRUE;
        amb_log("window", "Workbench's closing followed (its setup/cleanup hook)");
    } else {
        CloseLibrary(WorkbenchBase);
        WorkbenchBase = NULL;
    }
}

void gfx_wb_watch_end(void)
{
    int i;
    for (i = 0; i < WBW_NFILES; i++)
        if (wbw_nr_on & (1 << i))
            EndNotify(&wbw_nr[i]);
    wbw_nr_on = 0;
    if (wbw_hooked) {
        struct TagItem t[2];
        t[0].ti_Tag = WBCTRLA_RemSetupCleanupHook;
        t[0].ti_Data = (ULONG)&wbw_hook;
        t[1].ti_Tag = TAG_DONE;
        WorkbenchControlA(NULL, t);
        wbw_hooked = FALSE;
    }
    wbw_on = FALSE;
    if (wbw_bit >= 0)
        FreeSignal(wbw_bit);
    wbw_bit = -1;
    if (WorkbenchBase)
        CloseLibrary(WorkbenchBase);
    WorkbenchBase = NULL;
}

/* What outlives a screen let go (quitting, after gfx_close): gadtools.library,
 * opened for a window's menus and kept for the next window. */
void gfx_quit(void)
{
    if (GadToolsBase)
        CloseLibrary(GadToolsBase);
    GadToolsBase = NULL;
}

ULONG gfx_wb_sigmask(void)
{
    return wbw_bit >= 0 ? 1UL << wbw_bit : 0;
}

/* What Workbench asked (GFX_WB_CLOSING, GFX_WB_BACK), 0 nothing; the main
 * loop's answer to CLOSING is to close (gfx_close), then gfx_wb_gone(). */
int gfx_wb_event(void)
{
    UBYTE e = wbw_ev;
    if (e == GFX_WB_GONE && wbw_nr_on) {
        /* watched prefs: back once it has gone and come again (or is another
         * screen now), or when it stayed (no reset after all) */
        struct Screen *s = LockPubScreen((CONST_STRPTR)"Workbench");
        if (!s)
            wbw_seen_gone = TRUE;
        else {
            if (s != wbw_old || wbw_seen_gone || time_ms() - wbw_t0 >= WBW_SAME_MS)
                wbw_ev = e = GFX_WB_BACK;
            UnlockPubScreen(NULL, s);
        }
    }
    return e == GFX_WB_CLOSING || e == GFX_WB_BACK ? e : 0;
}

/* The main loop's signal came: with watched prefs, a change (our window,
 * if open, to close now). */
void gfx_wb_signalled(void)
{
    if (wbw_nr_on && (wbw_open || wbw_want_back) && !wbw_ev)
        wbw_ev = GFX_WB_CLOSING;
}

/* Full screen where a window was wanted: Workbench's prefs watched all
 * the same, for a change that lets a window be there. */
void gfx_wb_want_back(BOOL on)
{
    wbw_want_back = on;
    if (on)
        wbw_start();
}

void gfx_wb_gone(void)
{
    if (wbw_nr_on) {
        struct Screen *s = LockPubScreen((CONST_STRPTR)"Workbench");
        wbw_old = s;
        if (s)
            UnlockPubScreen(NULL, s);
        wbw_seen_gone = !s;
        wbw_t0 = time_ms();
    }
    wbw_ev = GFX_WB_GONE;               /* (BACK when it is) */
}

void gfx_wb_done(void)
{
    wbw_ev = 0;
}

/* Where it is and how large inside (to keep, and give back next time). */
BOOL gfx_window_box(WORD *l, WORD *t, WORD *w, WORD *h, UWORD *k)
{
    if (!win_iw)
        return FALSE;
    *l = win_left;
    *t = win_top;
    *w = win_iw;
    *h = win_ih;
    *k = win_k;
    return TRUE;
}

void gfx_window_box_set(WORD l, WORD t, WORD w, WORD h, UWORD k)
{
    win_left = l;
    win_top = t;
    win_iw = w;
    win_ih = h;
    win_k = k;
}

/* Full screen from the window (video's, the viewer's): a screen of its own
 * in Workbench's mode, size and depth, so the monitor does not change mode,
 * with Workbench's colours (the pens Ambiance has there draw the same), in
 * place of the window (g's screen, window, RastPort and size) until left.
 * Drawn on straight: g->wb is FALSE meanwhile. */
static struct Screen *fs_scr;
static struct Window *fs_win;
static struct { struct Screen *scr; struct Window *win; struct RastPort *rp; WORD w, h; } fs_was;

/* Ambiance's own screen in front now (its full screen from a window, or
 * the screen it opened): NULL for a window on Workbench. */
struct Screen *gfx_own_screen(const struct Gfx *g)
{
    return fs_scr ? fs_scr : g && !g->wb ? g->scr : NULL;
}

/* ---- colour schemes (Settings > Display > Colours): the UI's 12
 * colours, PEN_BG to PEN_YELLOW, each 0xRRGGBB. Midnight is art.c's own
 * (tools/mkart.py's); the others keep its roles: a dark ground, a darker
 * header, the rule, text, dim text, white, the selection bar and its
 * dimmed form, the accent (the logo's badge), key caps, faint, yellow. */
const char *const ui_scheme_names[UI_SCHEMES] = { N_("Midnight"), N_("Graphite"), "WB1.3",
                                                  N_("Emerald"), N_("Amethyst") };
const char *const ui_scheme_keys[UI_SCHEMES] = { "midnight", "graphite", "wb13", "emerald", "amethyst" };
static const ULONG ui_schemes[UI_SCHEMES][12] = {
    { 0x001133, 0x000022, 0x334466, 0xCCDDEE, 0x8899BB, 0xFFFFFF,
      0x2266CC, 0x113366, 0xFFAA00, 0x223355, 0x667799, 0xFFDD33 },
    { 0x1C1D20, 0x111214, 0x3A3C42, 0xDEDFE2, 0x9A9CA3, 0xFFFFFF,
      0x1F8FB0, 0x1E3D48, 0xF2A33A, 0x2C2E33, 0x6C6F77, 0xFFDD33 },
    { 0x0055AA, 0x003A77, 0x4A7FC0, 0xFFFFFF, 0xB8D0EE, 0xFFFFFF,
      0xFF8800, 0x0F4A8E, 0xFF8800, 0x1A4E90, 0x7FA6D6, 0xFFDD33 },
    { 0x0B1F17, 0x06140F, 0x2B4B3D, 0xD8ECE1, 0x90B5A2, 0xFFFFFF,
      0x2E8B57, 0x174A33, 0xFFC040, 0x1C3A2C, 0x5F8272, 0xFFE066 },
    { 0x1B1027, 0x10081A, 0x47335C, 0xE8DFF2, 0xAA9ABE, 0xFFFFFF,
      0x7B4CC6, 0x3A2559, 0xFF9A3C, 0x2F1F42, 0x7B6B92, 0xFFDD33 },
};
int ui_scheme = UI_MIDNIGHT;

void ui_scheme_apply(int k)
{
    int i, c;
    if (k < 0 || k >= UI_SCHEMES)
        k = UI_MIDNIGHT;
    ui_scheme = k;
    for (i = 0; i < 12; i++)
        for (c = 0; c < 3; c++)
            ui_palette32[1 + i * 3 + c] = ((ui_schemes[k][i] >> (16 - 8 * c)) & 0xFF) * 0x01010101UL;
    /* Plex's logo's edges: white and Plex's yellow halved with this
     * scheme's ground (its yellow is Plex's own, whatever the scheme) */
    for (c = 0; c < 3; c++) {
        ULONG bg = (ui_schemes[k][PEN_BG] >> (16 - 8 * c)) & 0xFF;
        ULONG y = (0xEBAF00UL >> (16 - 8 * c)) & 0xFF;
        ui_palette32[1 + PEN_PLEX * 3 + c] = y * 0x01010101UL;
        ui_palette32[1 + PEN_PLEX_W2 * 3 + c] = ((0xFF + bg) / 2) * 0x01010101UL;
        ui_palette32[1 + PEN_PLEX_Y2 * 3 + c] = ((y + bg) / 2) * 0x01010101UL;
    }
}

BOOL gfx_fs_on(void)
{
    return fs_scr != NULL;
}

BOOL gfx_fs_enter(struct Gfx *g)
{
    struct Screen *wb = g->scr;
    struct ColorMap *cm;
    ULONG n, *tab, id;
    char m[160];
    if (fs_scr || !g->wb || !wb)
        return FALSE;
    cm = wb->ViewPort.ColorMap;
    n = cm->Count > 256 ? 256 : cm->Count;
    id = GetVPModeID(&wb->ViewPort);
    if (!(tab = AllocVec((n * 3 + 2) * sizeof(ULONG), MEMF_ANY)))
        return FALSE;
    tab[0] = n << 16;
    GetRGB32(cm, 0, n, tab + 1);
    tab[1 + n * 3] = 0;
    fs_scr = OpenScreenTags(NULL, SA_DisplayID, id, SA_Width, wb->Width, SA_Height, wb->Height,
                            SA_Depth, g->depth, SA_Colors32, (ULONG)tab, SA_Quiet, TRUE,
                            SA_ShowTitle, FALSE, SA_Type, CUSTOMSCREEN, SA_Behind, TRUE,
                            SA_Draggable, FALSE, SA_Exclusive, TRUE, SA_Title, (ULONG)"Ambiance",
                            SA_SharePens, TRUE, TAG_DONE);
    FreeVec(tab);
    if (fs_scr) {
        /* its pens as Workbench's: those taken there (Ambiance's among them)
         * taken here too, those free there left free (a video overlay's
         * colour key takes one; without SA_SharePens none were) */
        struct ColorMap *fc = fs_scr->ViewPort.ColorMap;
        ULONG i, nf = 0, top = fc && fc->Count < n ? fc->Count : n;
        for (i = 0; fc && i < top; i++) {
            LONG p = ObtainPen(cm, i, 0, 0, 0, PEN_EXCLUSIVE | PEN_NO_SETCOLOR);
            if (p == (LONG)i) {
                ReleasePen(cm, i);          /* free there: free here */
                nf++;
            } else
                ObtainPen(fc, i, 0, 0, 0, PEN_EXCLUSIVE | PEN_NO_SETCOLOR);
        }
        sprintf(m, "full screen: %lu of its %lu pens left free, as on Workbench", (unsigned long)nf,
                (unsigned long)top);
        amb_log("window", m);
    }
    if (fs_scr)
        fs_win = OpenWindowTags(NULL, WA_CustomScreen, (ULONG)fs_scr, WA_Left, 0, WA_Top, 0,
                                WA_Width, fs_scr->Width, WA_Height, fs_scr->Height,
                                WA_Backdrop, TRUE, WA_Borderless, TRUE, WA_Activate, TRUE,
                                WA_RMBTrap, TRUE, WA_SimpleRefresh, TRUE, WA_NoCareRefresh, TRUE,
                                WA_ReportMouse, TRUE,
                                WA_IDCMP, IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_MOUSEBUTTONS |
                                          IDCMP_MOUSEMOVE | IDCMP_INACTIVEWINDOW,
                                TAG_DONE);
    sprintf(m, "full screen: mode %08lx, %ld x %ld, %ld-bit, %s", (unsigned long)id,
            (long)wb->Width, (long)wb->Height, (long)g->depth,
            fs_win ? "opened" : fs_scr ? "its window would not open" : "the screen would not open");
    amb_log("window", m);
    if (!fs_win) {
        if (fs_scr)
            CloseScreen(fs_scr);
        fs_scr = NULL;
        return FALSE;
    }
    fs_was.scr = g->scr;
    fs_was.win = g->win;
    fs_was.rp = g->rp;
    fs_was.w = g->w;
    fs_was.h = g->h;
    SetFont(fs_win->RPort, g->rp->Font);
    SetDrMd(fs_win->RPort, JAM1);
    g->scr = fs_scr;
    g->win = fs_win;
    g->rp = fs_win->RPort;
    g->w = fs_scr->Width;
    g->h = fs_scr->Height;
    g->wb = FALSE;
    FillPixelArray(g->rp, 0, 0, g->w, g->h, 0x000000);
    ScreenToFront(fs_scr);
    return TRUE;
}

void gfx_fs_leave(struct Gfx *g)
{
    if (!fs_scr)
        return;
    WaitBlit();
    g->scr = fs_was.scr;
    g->win = fs_was.win;
    g->rp = fs_was.rp;
    g->w = fs_was.w;
    g->h = fs_was.h;
    g->wb = TRUE;
    ScreenToFront(g->scr);
    CloseWindow(fs_win);
    CloseScreen(fs_scr);
    fs_win = NULL;
    fs_scr = NULL;
    ActivateWindow(g->win);
    amb_log("window", "full screen: back in the window");
}

static void open_finish(struct Gfx *g);

/* The window itself, at left, top, iw x ih inside (bw, bh its borders):
 * g->win. OS 3.2 (Intuition V46 on) draws an iconify gadget in its title
 * bar when asked. */
static WORD win_zoom[4];                    /* its zoom box: the mini player's size, in place */

static BOOL win_window(struct Gfx *g, WORD left, WORD top, WORD iw, WORD ih, WORD bw, WORD bh)
{
    BOOL icon = gfx_iconify_gadget && IntuitionBase->LibNode.lib_Version >= 46;
    WORD mw, mh;
    gfx_mini_size(g->scr, &mw, &mh, NULL);
    win_zoom[0] = win_zoom[1] = -1;         /* (V39: the size alone, the window stays put) */
    win_zoom[2] = mw + bw;
    win_zoom[3] = mh + bh;
    g->win = OpenWindowTags(NULL,
                            WA_PubScreen, (ULONG)g->scr, WA_Left, left, WA_Top, top,
                            WA_InnerWidth, iw, WA_InnerHeight, ih, WA_AutoAdjust, TRUE,
                            WA_Title, (ULONG)"Ambiance", WA_DragBar, TRUE, WA_DepthGadget, TRUE,
                            WA_CloseGadget, TRUE, WA_Activate, TRUE, WA_RMBTrap, TRUE,
                            WA_SimpleRefresh, TRUE, WA_ReportMouse, TRUE,
                            WA_NewLookMenus, TRUE,     /* (sized by our own grip: gfx_window_grip) */
                            WA_MinWidth, (LONG)WIN_MIN_DW * g->k / 256 + bw,
                            WA_MinHeight, (LONG)WIN_MIN_DH * g->k / 256 + bh,
                            WA_MaxWidth, ~0UL, WA_MaxHeight, ~0UL,
                            icon ? WA_IconifyGadget : TAG_IGNORE, TRUE,
                            WA_Zoom, (ULONG)win_zoom,
                            WA_IDCMP, IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_MOUSEBUTTONS |
                                      IDCMP_MOUSEMOVE | IDCMP_INACTIVEWINDOW |
                                      IDCMP_ACTIVEWINDOW | IDCMP_CLOSEWINDOW |
                                      IDCMP_REFRESHWINDOW | IDCMP_NEWSIZE | IDCMP_MENUPICK,
                            TAG_END);
    return g->win != NULL;
}

/* The window opened on Workbench, everything ready to draw: FALSE (and
 * nothing left open) if it could not be. Not shown (iconified): its buffer
 * alone, the window to come (gfx_window_unhide). */
static BOOL win_open(struct Gfx *g, int style, BOOL show)
{
    struct Screen *wb;
    struct ColorMap *cm;
    WORD bw, bh, mw, mh, iw, ih, left, top;
    char m[160];
    int i;

    if (!(wb = LockPubScreen(NULL)))
        return FALSE;
    wb_box(wb, &bw, &bh, &mw, &mh);
    g->scr = wb;
    g->wb = TRUE;
    g->mode = SM_RTG_640;                   /* the full screen it looks like */

    /* the scale first (the text size, or the pixel font): the window's
     * size follows from it. One whose smallest window does not fit goes
     * down a size (Pixelify Sans 12 in the pixel style). */
    g->style = STYLE_PIXEL;
    g->sm = NULL;
    win_plain = FALSE;
    if (style == STYLE_SMOOTH) {
        for (win_tsize = gfx_text_size; win_tsize > 0; win_tsize--)
            if (k_fits((UWORD)(((ULONG)tsize_lines[win_tsize] << 8) / RTG_LINES), mw, mh))
                break;
        if (win_tsize != gfx_text_size) {
            sprintf(m, "text size %ld has no room here: %ld", (long)gfx_text_size, (long)win_tsize);
            amb_log("window", m);
        }
        if ((g->sm = sm_load(WIN_LINES))) {
            g->style = STYLE_SMOOTH;
            g->k = sm_scale(g->sm);
        }
    }
    if (g->style == STYLE_PIXEL) {
        pixel_scale(g);
        if (!k_fits(g->k, mw, mh)) {
            win_plain = TRUE;               /* the font chosen is too big here */
            amb_log("window", "the pixel font chosen has no room here: Pixelify Sans 12");
            pixel_scale(g);
        }
    }
    iw = (WORD)((LONG)WIN_DW * g->k / 256);
    ih = (WORD)((LONG)WIN_DH * g->k / 256);
    if (win_iw && win_k == g->k) {          /* the size it was left at (at this scale) */
        iw = win_iw;
        ih = win_ih;
    }
    if (iw < (WORD)((LONG)WIN_MIN_DW * g->k / 256))
        iw = (WORD)((LONG)WIN_MIN_DW * g->k / 256);
    if (ih < (WORD)((LONG)WIN_MIN_DH * g->k / 256))
        ih = (WORD)((LONG)WIN_MIN_DH * g->k / 256);
    {
        /* a layout chosen (Ambiance/Layout): the window tall enough for it
         * (Horizon and Showcase want 480 lines; less, and the classic was
         * drawn - Pixelify's 512 x 384 window), 4:3, room allowing */
        char lv[64];
        if (GetVar((CONST_STRPTR)"Ambiance/Layout", (STRPTR)lv, sizeof(lv), GVF_GLOBAL_ONLY) > 0 && lv[0] &&
            ih < 480 && mh >= 480) {
            ih = 480;
            if (iw < 640)
                iw = 640;
            amb_log("window", "a layout chosen: the window 480 lines at least");
        }
    }
    if (iw > mw)
        iw = mw;
    if (ih > mh)
        ih = mh;

    left = win_left >= 0 && win_left + iw + bw <= wb->Width ? win_left : (wb->Width - (iw + bw)) / 2;
    top = win_top >= 0 && win_top + ih + bh <= wb->Height ? win_top
                                                         : wb->BarHeight + 1 + (mh - ih) / 2;
    g->depth = GetBitMapAttr(wb->RastPort.BitMap, BMA_DEPTH);
    g->truecolor = TRUE;
    g->planar = FALSE;
    g->pens_shared = FALSE;
    if (!CyberGfxBase)
        CyberGfxBase = OpenLibrary((CONST_STRPTR)"cybergraphics.library", 41);
    if (show) {
        if (!win_window(g, left, top, iw, ih, bw, bh)) {
            amb_log("window", "OpenWindow failed");
            goto fail;
        }
        g->w = g->win->Width - g->win->BorderLeft - g->win->BorderRight;
        g->h = g->win->Height - g->win->BorderTop - g->win->BorderBottom;
        left = g->win->LeftEdge;
        top = g->win->TopEdge;
    } else {
        g->w = iw;                          /* (iconified: its buffer, unseen) */
        g->h = ih;
        win_left = left;
        win_top = top;
    }
    wbw_start();
    wbw_open = TRUE;                        /* (Workbench's, held: let go if it resets) */
    if (!wbuf_make(g)) {
        amb_log("window", "no memory for its buffer");
        goto fail;
    }
    win_menus_on(g);
    /* Ambiance's colours: Workbench's pens of those colours, or free ones
     * made them (shared with anyone wanting the same) */
    cm = wb->ViewPort.ColorMap;
    wb_npen = 0;
    for (i = 0; i < NUM_UI_PENS; i++) {
        LONG p = -1;
        if (i > PEN_PLEX_Y2) {              /* (not used: no pen taken for them) */
            gfx_penmap[i] = gfx_penmap[PEN_BG];
            continue;
        }
        p = ObtainBestPen(cm, ui_palette32[1 + i * 3], ui_palette32[2 + i * 3],
                          ui_palette32[3 + i * 3], OBP_Precision, PRECISION_EXACT, TAG_END);
        if (p >= 0)
            wb_pen[wb_npen++] = (UBYTE)p;
        gfx_penmap[i] = p >= 0 ? (UBYTE)p : 1;
    }
    {
        /* (strlen: this sprintf, RawDoFmt's, returns no length) */
        strcpy(m, "UI colours in Workbench's pens");
        for (i = 0; i <= PEN_YELLOW; i++)
            sprintf(m + strlen(m), " %ld", (long)gfx_penmap[i]);
        amb_log("window", m);
    }
    sprintf(m, "%ld x %ld inside at %ld, %ld on a %ld x %ld Workbench, %ld-bit; the buffer %s%s",
            (long)g->w, (long)g->h, (long)left, (long)top,
            (long)wb->Width, (long)wb->Height, (long)g->depth, wbuf_where(),
            show ? "" : " (iconified: not shown)");
    amb_log("window", m);
    wst_n = wst_sum = wst_max = wst_all = 0;
    layout_metrics(g);
    amb_log("style", g->style == STYLE_SMOOTH ? "smooth" : "pixel");
    open_finish(g);
    return TRUE;

fail:
    sm_free(g->sm);
    g->sm = NULL;
    win_free(g);
    if (g->win)
        CloseWindow(g->win);
    g->win = NULL;
    wbw_open = FALSE;
    UnlockPubScreen(NULL, wb);
    g->scr = NULL;
    g->wb = FALSE;
    return FALSE;
}

/* A window message only a window on Workbench has. */
BOOL gfx_window_msg(struct Gfx *g, ULONG cls, UWORD code)
{
    if (!g->wb || !g->win)
        return FALSE;
    switch (cls) {
    case IDCMP_REFRESHWINDOW:
        /* uncovered: what it showed, from the buffer */
        BeginRefresh(g->win);
        if (wbuf_bm)
            win_copy(g, 0, 0, g->w, g->h);
        EndRefresh(g->win, TRUE);
        return TRUE;
    case IDCMP_CLOSEWINDOW:
        if (code == 1)
            gfx_iconify_asked = TRUE;       /* (OS 3.2's iconify gadget) */
        else
            gfx_close_asked = TRUE;
        return TRUE;
    case IDCMP_NEWSIZE:
        if (g->win->Flags & WFLG_ZOOMED) {
            gfx_mini_asked = TRUE;          /* its zoom gadget: the mini player */
            return TRUE;
        }
        gfx_resized_at = time_ms() ? time_ms() : 1;    /* (opaque resizing: many) */
        return TRUE;
    case IDCMP_ACTIVEWINDOW:
        return TRUE;
    }
    return FALSE;
}

/* Iconified: the window closed where it is, its buffer kept (drawn into
 * as ever, unseen); its place and size kept for it to open again. Not while
 * full screen from it (video, the viewer). */
BOOL gfx_window_hide(struct Gfx *g)
{
    if (!g->wb || !g->win || fs_scr)
        return FALSE;
    win_left = g->win->LeftEdge;
    win_top = g->win->TopEdge;
    win_iw = g->w;
    win_ih = g->h;
    win_k = g->k;
    win_menus_off(g);
    amb_log("CloseWindow", "iconified: its buffer kept");
    vo_hide();
    CloseWindow(g->win);
    g->win = NULL;
    return TRUE;
}

/* ...and opened again, there, at its size, showing what was drawn
 * meanwhile. Laid out again later (gfx_resized_at) if Workbench made it
 * another size. */
BOOL gfx_window_unhide(struct Gfx *g)
{
    WORD bw, bh, mw, mh, left, top, iw, ih;
    if (!g->wb || !wbuf_bm)
        return FALSE;
    if (g->win)
        return TRUE;
    wb_box(g->scr, &bw, &bh, &mw, &mh);
    left = win_left >= 0 && win_left + g->w + bw <= g->scr->Width ? win_left
                                                                  : (g->scr->Width - (g->w + bw)) / 2;
    top = win_top >= 0 && win_top + g->h + bh <= g->scr->Height ? win_top
                                                                : g->scr->BarHeight + 1;
    if (left < 0)
        left = 0;
    if (!win_window(g, left, top, g->w, g->h, bw, bh)) {
        amb_log("window", "iconified: OpenWindow failed");
        return FALSE;
    }
    win_menus_on(g);
    iw = g->win->Width - g->win->BorderLeft - g->win->BorderRight;
    ih = g->win->Height - g->win->BorderTop - g->win->BorderBottom;
    if (iw != (WORD)g->w || ih != (WORD)g->h)
        gfx_resized_at = time_ms() ? time_ms() : 1;     /* laid out for its size */
    dirty = TRUE;
    amb_log("window", "opened again (no longer iconified)");
    return TRUE;
}

/* Iconified, Workbench back from a reset: the buffer alone, on its new
 * screen; FALSE if a window cannot be there now. */
BOOL gfx_open_hidden(struct Gfx *g, const struct Caps *c, int style)
{
    g->wb = FALSE;
    gfx_close_asked = FALSE;
    if (gfx_window_problem(c))
        return FALSE;
    return win_open(g, style, FALSE);
}

/* ---- The mini player (main.c): a small window of its own while the
 * window is away (gfx_window_hide), drawn in the pixel font (Pixelify Sans
 * 12, 24 or 36: 1x, 2x or 3x by Workbench's height) into a buffer of its
 * own, whatever the window's text size or style. Its zoom gadget brings
 * the window back. */
static struct BitMap *mini_bm;
static struct Layer_Info *mini_li;
static struct Layer *mini_lay;
static WORD mini_zoom[4];

/* Its inside at Workbench's size (and its scale, 1-3). */
void gfx_mini_size(struct Screen *wb, WORD *w, WORD *h, WORD *k)
{
    WORD kk = wb ? wb->Height / 500 : 1;
    if (kk < 1)
        kk = 1;
    if (kk > 3)
        kk = 3;
    *w = GFX_MINI_W * kk;
    *h = GFX_MINI_H * kk;
    if (k)
        *k = kk;
}

static void mini_free(struct Gfx *mg)
{
    if (mini_lay)
        DeleteLayer(0, mini_lay);
    if (mini_li)
        DisposeLayerInfo(mini_li);
    WaitBlit();
    if (mini_bm)
        FreeBitMap(mini_bm);
    mini_lay = NULL;
    mini_li = NULL;
    mini_bm = NULL;
    if (mg->font)
        CloseFont(mg->font);
    mg->font = NULL;
    mg->rp = NULL;
}

/* Opened on Workbench (g's: the window hidden) at left, top; mg made
 * ready to draw into its buffer. NULL: it could not. */
struct Window *gfx_mini_open(struct Gfx *g, struct Gfx *mg, WORD left, WORD top)
{
    struct Window *w;
    struct TextAttr ta;
    WORD iw, ih, kk, bw, bh, mw, mh;
    BOOL icon = gfx_iconify_gadget && IntuitionBase->LibNode.lib_Version >= 46;
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR oldwin = me->pr_WindowPtr;
    char m[120];
    if (!g->wb || !g->scr)
        return NULL;
    memset(mg, 0, sizeof(*mg));
    gfx_mini_size(g->scr, &iw, &ih, &kk);
    wb_box(g->scr, &bw, &bh, &mw, &mh);
    if (left < 0 || left + iw + bw > g->scr->Width)
        left = left < 0 ? 0 : g->scr->Width - (iw + bw);
    if (top < 0 || top + ih + bh > g->scr->Height)
        top = top < 0 ? g->scr->BarHeight + 1 : g->scr->Height - (ih + bh);
    mini_zoom[0] = mini_zoom[1] = -1;       /* (the window's size, where this is) */
    mini_zoom[2] = win_iw + bw;
    mini_zoom[3] = win_ih + bh;
    if (!(mini_bm = AllocBitMap(iw, ih, g->depth, BMF_MINPLANES, g->scr->RastPort.BitMap)) ||
        !LayersBase || !(mini_li = NewLayerInfo()) ||
        !(mini_lay = CreateUpfrontLayer(mini_li, mini_bm, 0, 0, iw - 1, ih - 1, LAYERSIMPLE, NULL))) {
        mini_free(mg);
        amb_log("mini player", "no memory for its buffer");
        return NULL;
    }
    mg->scr = g->scr;
    mg->rp = mini_lay->rp;
    mg->w = iw;
    mg->h = ih;
    mg->depth = g->depth;
    mg->k = 256 * kk;
    mg->kint = (UBYTE)kk;
    mg->style = STYLE_PIXEL;
    mg->mode = g->mode;
    mg->wb = TRUE;
    mg->truecolor = g->truecolor;
    me->pr_WindowPtr = (APTR)-1;
    ta.ta_Name = (STRPTR)"PROGDIR:Fonts/amb-pixel.font";
    ta.ta_YSize = 12 * kk;
    ta.ta_Style = FS_NORMAL;
    ta.ta_Flags = FPF_DESIGNED;
    mg->font = DiskfontBase ? OpenDiskFont(&ta) : NULL;
    me->pr_WindowPtr = oldwin;
    if (!mg->font) {
        ta.ta_Name = (STRPTR)"topaz.font";
        ta.ta_YSize = 8;
        ta.ta_Flags = FPF_ROMFONT;
        mg->font = OpenFont(&ta);
    }
    if (mg->font) {
        SetFont(mg->rp, mg->font);
        mg->font_h = mg->font->tf_YSize;
        mg->baseline = mg->font->tf_Baseline;
    }
    SetDrMd(mg->rp, JAM1);
    w = OpenWindowTags(NULL,
                       WA_PubScreen, (ULONG)g->scr, WA_Left, left, WA_Top, top,
                       WA_InnerWidth, iw, WA_InnerHeight, ih,
                       WA_Title, (ULONG)"Ambiance", WA_DragBar, TRUE, WA_DepthGadget, TRUE,
                       WA_CloseGadget, TRUE, WA_Activate, TRUE, WA_RMBTrap, FALSE,
                       WA_SimpleRefresh, TRUE, WA_ReportMouse, TRUE, WA_NewLookMenus, TRUE,
                       icon ? WA_IconifyGadget : TAG_IGNORE, TRUE,
                       WA_Zoom, (ULONG)mini_zoom,
                       WA_IDCMP, IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_MOUSEBUTTONS |
                                 IDCMP_MOUSEMOVE | IDCMP_INACTIVEWINDOW | IDCMP_ACTIVEWINDOW |
                                 IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_NEWSIZE |
                                 IDCMP_MENUPICK,
                       TAG_END);
    if (!w) {
        mini_free(mg);
        amb_log("mini player", "OpenWindow failed");
        return NULL;
    }
    mg->win = w;
    win_menus_for(g, w);
    sprintf(m, "%ld x %ld at %ld, %ld, %ldx (Pixelify Sans %ld)", (long)iw, (long)ih,
            (long)w->LeftEdge, (long)w->TopEdge, (long)kk, (long)(12 * kk));
    amb_log("mini player", m);
    return w;
}

/* What was drawn, x0..x1, y0..y1 of it, copied into its window. */
void gfx_mini_show(struct Gfx *mg, WORD x0, WORD y0, WORD x1, WORD y1)
{
    struct Window *w = mg->win;
    if (!w || !mini_bm)
        return;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > (WORD)mg->w - 1)
        x1 = mg->w - 1;
    if (y1 > (WORD)mg->h - 1)
        y1 = mg->h - 1;
    if (x1 < x0 || y1 < y0)
        return;
    WaitBlit();
    BltBitMapRastPort(mini_bm, x0, y0, w->RPort, w->BorderLeft + x0, w->BorderTop + y0,
                      x1 - x0 + 1, y1 - y0 + 1, 0xC0);
}

/* A window message of its own: refresh dealt with here; TRUE. */
void gfx_mini_refresh(struct Gfx *mg)
{
    if (!mg->win)
        return;
    BeginRefresh(mg->win);
    gfx_mini_show(mg, 0, 0, mg->w - 1, mg->h - 1);
    EndRefresh(mg->win, TRUE);
}

/* Closed: the window comes back where it was left (its top left). */
void gfx_mini_close(struct Gfx *g, struct Gfx *mg)
{
    if (mg->win) {
        win_left = mg->win->LeftEdge;
        win_top = mg->win->TopEdge;
        if (win_menu)
            ClearMenuStrip(mg->win);
        CloseWindow(mg->win);
        mg->win = NULL;
    }
    win_menus_off(g);
    mini_free(mg);
}

/* A thumbnail's pixels into rp at x, y (a true-colour bitmap): its own
 * colours (THUMB_DEEP) as they are, or its colour numbers through their
 * table. The driver makes either the bitmap's pixels. */
static void thumb_write(const struct Thumb *t, struct RastPort *rp, WORD x, WORD y)
{
    if (t->argb)
        WritePixelArray((APTR)t->argb, 0, 0, (UWORD)(t->mod * 4), rp, (UWORD)x, (UWORD)y, t->w, t->h,
                        RECTFMT_ARGB);
    else
        WriteLUTPixelArray(t->px, 0, 0, t->mod, rp, (APTR)t->pal, (UWORD)x, (UWORD)y, t->w, t->h,
                           CTABFMT_XRGB8);
}

/* A thumbnail drawn as it is at x, y (a true-colour Workbench). */
void gfx_mini_thumb(struct Gfx *mg, const struct Thumb *t, WORD x, WORD y)
{
    struct BitMap *tmp;
    struct RastPort trp;
    if (!t || !mg->truecolor || !CyberGfxBase ||
        !(tmp = AllocBitMap(t->w, t->h, GetBitMapAttr(mg->rp->BitMap, BMA_DEPTH), BMF_MINPLANES,
                            mg->rp->BitMap)))
        return;
    InitRastPort(&trp);
    trp.BitMap = tmp;
    thumb_write(t, &trp, 0, 0);
    BltBitMapRastPort(tmp, 0, 0, mg->rp, x, y, t->w, t->h, 0xC0);
    WaitBlit();
    FreeBitMap(tmp);
}

BOOL gfx_input_ours(const struct Gfx *g)
{
    return !g->wb || (g->win && (g->win->Flags & WFLG_WINDOWACTIVE));
}

ULONG gfx_joy(const struct Gfx *g)
{
    return LowLevelBase && gfx_input_ours(g) ? ReadJoyPort(1) : 0;
}

/* Part of what was drawn (x0..x1, y0..y1) copied into the window now. */
void gfx_window_show_rect(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1)
{
    ULONG t0;
    if (!g->wb || !wbuf_bm || !g->win)
        return;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > g->w - 1)
        x1 = g->w - 1;
    if (y1 > g->h - 1)
        y1 = g->h - 1;
    if (x1 < x0 || y1 < y0)
        return;
    WaitBlit();
    t0 = time_ms();
    win_copy(g, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
    WaitBlit();
    win_stat(g, time_ms() - t0);
}

/* What was drawn copied into the window now (a loop with no present of its
 * own: the viewer's, video's). Nothing on a screen of our own. */
void gfx_window_show(struct Gfx *g)
{
    if (!g->wb)
        return;
    dirty = TRUE;
    gfx_present(g);
}

BOOL gfx_open(struct Gfx *g, const struct Caps *c, int smode, int style)
{
    /* The screen's DrawInfo pens, in Ambiance's colours (ui_palette32): a
     * system requester on it (ASL's, to add a folder) light text on a dark
     * blue, not Intuition's defaults for its depth, which on these colours
     * were dark text (pen 1) on dark (pen 0), unreadable. In order:
     * detail, block, text, shine, shadow, fill, fill text, background,
     * highlight text, the menu bar's detail, block and trim. */
    static UWORD pens[] = { PEN_BAR, PEN_TEXT, PEN_TEXT, PEN_FAINT, PEN_BAR, PEN_HL, PEN_WHITE,
                            PEN_KEYCAP, PEN_WHITE, PEN_TEXT, PEN_KEYCAP, PEN_BAR, (UWORD)~0 };
    ULONG mode;
    int i;

    g->wb = FALSE;
    gfx_close_asked = FALSE;
    if (gfx_window_wanted) {
        const char *why = gfx_window_problem(c);
        char m[140];
        if (!why && win_open(g, style, TRUE))
            return TRUE;
        sprintf(m, "%s: full screen instead", why ? why : "it would not open");
        amb_log("window", m);
    }
    if (smode == SM_AUTO || gfx_mode_problem(c, smode))
        smode = gfx_mode_auto(c);
    mode = mode_id(smode);
    g->mode = smode;
    g->w = modes[smode].w;
    g->h = modes[smode].h;
    if (modes[smode].kind == K_RTG)
        g->depth = gfx_mode_depth(smode);
    else
        g->depth = c->aga ? 8 : 5;
    g->truecolor = g->depth > 8;
    if (mode == (ULONG)INVALID_ID)
        return FALSE;
    if (g->truecolor && !CyberGfxBase)
        CyberGfxBase = OpenLibrary((CONST_STRPTR)"cybergraphics.library", 41);
    /* Scale (see amb.h): native 1x; RTG a whole factor of its lines/256,
     * or exactly lines/256 in the smooth style. */
    g->kint = 1;
    g->style = STYLE_PIXEL;
    g->sm = NULL;
    if (modes[smode].kind == K_RTG) {
        g->kint = g->h / RTG_LINES;
        if (g->kint < 1)
            g->kint = 1;
        if (g->kint > 3)
            g->kint = 3;
    }
    pixel_scale(g);
    if (style == STYLE_SMOOTH && modes[smode].kind == K_RTG && g->depth >= 8 &&
        (g->sm = sm_load(sm_lines_for(g->h)))) {
        g->style = STYLE_SMOOTH;
        g->k = sm_scale(g->sm);             /* as the file was rendered for */
    }
    layout_metrics(g);

    for (;;) {
        g->scr = OpenScreenTags(NULL,
                                SA_Width, g->w, SA_Height, g->h, SA_Depth, g->depth,
                                SA_DisplayID, mode, SA_Quiet, TRUE, SA_ShowTitle, FALSE,
                                SA_Type, CUSTOMSCREEN, SA_Title, (ULONG)"Ambiance",
                                SA_Pens, (ULONG)pens, SA_SharePens, TRUE,
                                SA_Draggable, FALSE, SA_Interleaved, TRUE,
                                /* deep RTG: room for the smooth style's in-between pens */
                                g->truecolor ? SA_ColorMapEntries : TAG_IGNORE, 256,
                                TAG_END);
        /* Some RTG drivers want depth 24 for their 32-bit modes. */
        if (g->scr)
            break;
        if (g->depth == 32) {
            g->depth = 24;
            continue;
        }
        if (g->depth == 24 && modes[smode].kind == K_RTG && caps_rtg_bits >= 24) {
            /* 32-bit asked for, and it would not open (card memory): the
             * size's 16-bit mode instead, this time */
            UWORD keep = caps_rtg_bits, d = 0;
            ULONG id16;
            caps_rtg_bits = 16;
            id16 = caps_find_rtg_mode(g->w, g->h, &d);
            caps_rtg_bits = keep;
            if (id16 == (ULONG)INVALID_ID || d >= 24)
                break;
            amb_log("screen", "32-bit would not open: its 16-bit mode instead");
            mode = id16;
            g->depth = d;
            continue;
        }
        break;
    }
    if (!g->scr) {
        amb_log("OpenScreen failed", modes[smode].label);
        if (smode == SM_WB)
            wb_mode_failed = TRUE;
        sm_free(g->sm);
        g->sm = NULL;
        return FALSE;
    }
    g->planar = (GetBitMapAttr(g->scr->RastPort.BitMap, BMA_FLAGS) & BMF_STANDARD) != 0;
    {
        char m[120];
        sprintf(m, "%s, %ld-bit", modes[smode].label, (long)gfx_bits(g));
        if (g->truecolor && CyberGfxBase && GetCyberMapAttr(g->scr->RastPort.BitMap, CYBRMATTR_ISCYBERGFX))
            sprintf(m + strlen(m), " (pixel format %lu, %lu bytes a pixel)",
                    (unsigned long)GetCyberMapAttr(g->scr->RastPort.BitMap, CYBRMATTR_PIXFMT),
                    (unsigned long)GetCyberMapAttr(g->scr->RastPort.BitMap, CYBRMATTR_BPPIX));
        amb_log("screen open", m);
    }
    amb_log("style", g->style == STYLE_SMOOTH ? "smooth" : "pixel");

    LoadRGB32(&g->scr->ViewPort, (ULONG *)ui_palette32);
    g->pens_shared = FALSE;
    if (g->depth == 8) {
        /* Keep the UI pens 0-15 for ourselves, and hold the pointer's pens
         * 17-19 without touching their colours, so a picture's datatype
         * never repaints the mouse pointer. The rest stay free for it. */
        for (i = 0; i < NUM_UI_PENS; i++)
            ObtainPen(g->scr->ViewPort.ColorMap, i, ui_palette32[1 + i * 3],
                      ui_palette32[2 + i * 3], ui_palette32[3 + i * 3], PEN_EXCLUSIVE);
        for (i = POINTER_PEN0; i < POINTER_PEN0 + 3; i++)
            ObtainPen(g->scr->ViewPort.ColorMap, i, 0, 0, 0, PEN_EXCLUSIVE | PEN_NO_SETCOLOR);
        g->pens_shared = TRUE;
    }

    g->win = OpenWindowTags(NULL,
                            WA_CustomScreen, (ULONG)g->scr, WA_Left, 0, WA_Top, 0,
                            WA_Width, g->w, WA_Height, g->h, WA_Backdrop, TRUE,
                            WA_Borderless, TRUE, WA_Activate, TRUE, WA_RMBTrap, TRUE,
                            WA_SimpleRefresh, TRUE, WA_NoCareRefresh, TRUE,
                            WA_ReportMouse, TRUE,     /* moves tell the mouse is in use */
                            WA_IDCMP, IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                                      IDCMP_INACTIVEWINDOW,
                            TAG_END);
    if (!g->win) {
        CloseScreen(g->scr);
        g->scr = NULL;
        sm_free(g->sm);
        g->sm = NULL;
        return FALSE;
    }
    g->rp = g->win->RPort;
    open_finish(g);
    return TRUE;
}

/* Fonts, artwork and the first fill, the screen or window open. */
static void open_finish(struct Gfx *g)
{
    SetDrMd(g->rp, JAM1);
    open_font(g);
    if (g->sm) {
        sm_attach(g->sm, g);
        g->font_h = sm_cell_h(g->sm);
        g->baseline = sm_baseline(g->sm);
        g->icon_px = sm_icon_px(g->sm);
        g->mark_px = sm_mark_px(g->sm);
    } else {
        g->icon_px = 16 * g->kint;
        g->mark_px = MARK_SIZE * g->kint;
    }
    cjk_open(g);
    fit_menu(g);
    cache_art(g);
    gfx_fill(g, 0, 0, g->w - 1, g->h - 1, PEN_BG);
    blk_reserve(g);
    gfx_dbuf_start(g);
    if (g->sm && g->wb) {
        char m[80];
        sprintf(m, "%lu pens for its shades and logo so far", (unsigned long)sm_pens_used(g->sm));
        amb_log("window: smooth", m);
    }
}

static UBYTE pic_pens[256];     /* pens the picture on screen holds (own remap) */
static UWORD pic_npens;

/* ---- the preview's two blocks of pens (256-colour screens).
 * As AGS does, the preview's colours go straight into pens kept for it,
 * not matched one by one to free pens (ObtainBestPen, a scan of the whole
 * palette per colour: most of the 0.5 s a preview took to draw). Two
 * blocks, so a new picture is drawn in one while the old one is still in
 * the other. */
#define BLK_MAX  112            /* pens a block, at most */
#define BLK_KEEP  56            /* free pens left for everyone else (the smooth
                                 * style's shades, taken as they are first drawn:
                                 * 3 a colour pair on 8-bit screens, some 15
                                 * pairs used) */
#define BLK_TWO   64            /* two blocks only if each gets this many */
static UBYTE blk_pen[2][BLK_MAX];
static UWORD blk_n;             /* pens in each block; 0: no blocks */
static int blk_count;           /* 2, or 1 when pens are short (the smooth style's
                                 * shades on an 8-bit screen): then the old picture
                                 * is cleared before the new one takes the block */
static ULONG blk_rgb[2][BLK_MAX];   /* each block's picture's colours, 0xRRGGBB */
static UWORD blk_ncol[2];
static int blk_on = -1;         /* the block of the picture on screen */

/* A block's pens set to its picture's colours. */
static void blk_set(struct Gfx *g, int b)
{
    struct ViewPort *vp = &g->scr->ViewPort;
    UWORD i;
    for (i = 0; i < blk_ncol[b]; i++) {
        ULONG c = blk_rgb[b][i];
        SetRGB32(vp, blk_pen[b][i], ((c >> 16) & 255) * 0x01010101UL,
                 ((c >> 8) & 255) * 0x01010101UL, (c & 255) * 0x01010101UL);
    }
}

static void blk_reserve(struct Gfx *g)
{
    struct ColorMap *cm = g->scr->ViewPort.ColorMap;
    struct PaletteExtra *pe = cm->PalExtra;
    LONG n, i, b, got;
    blk_n = 0;
    blk_on = -1;
    if (!g->pens_shared || g->truecolor || g->depth < 8 || !pe)
        return;
    n = ((LONG)pe->pe_NFree - BLK_KEEP) / 2;
    blk_count = 2;
    if (n < BLK_TWO) {
        n = (LONG)pe->pe_NFree - BLK_KEEP;
        blk_count = 1;
    }
    if (n > BLK_MAX)
        n = BLK_MAX;
    if (n < 16)
        return;
    for (b = 0; b < blk_count; b++)
        for (i = 0; i < n; i++) {
            got = ObtainPen(cm, -1, 0, 0, 0, PEN_EXCLUSIVE | PEN_NO_SETCOLOR);
            if (got < 0) {
                /* fewer than hoped: give them all back, share pens as before */
                while (--i >= 0)
                    ReleasePen(cm, blk_pen[b][i]);
                while (--b >= 0)
                    for (i = 0; i < n; i++)
                        ReleasePen(cm, blk_pen[b][i]);
                return;
            }
            blk_pen[b][i] = (UBYTE)got;
        }
    blk_n = n;
}

static void blk_release(struct Gfx *g)
{
    int b, i;
    if (blk_n && g->scr)
        for (b = 0; b < blk_count; b++)
            for (i = 0; i < blk_n; i++)
                ReleasePen(g->scr->ViewPort.ColorMap, blk_pen[b][i]);
    blk_n = 0;
    blk_on = -1;
}

static void release_pens(struct Gfx *g, UBYTE *pens, UWORD n)
{
    UWORD i;
    for (i = 0; i < n; i++)
        ReleasePen(g->scr->ViewPort.ColorMap, pens[i]);
}

/* ---- changing a picture on a planar screen without a flash.
 * The blitter changes a planar screen a plane at a time, and a picture
 * there is seen half changed: its pixels' pen numbers are partly old and
 * partly new (or cleared), so for a frame they are other pens' colours, the
 * UI's, other pictures'. So a picture is drawn or cleared in bands of rows,
 * each band while the beam is not showing it nor about to: it goes from
 * the old picture to the new in one step, as the screen sees it. */
#define BAND_ROWS 8
#define BAND_LEAD 40            /* lines the beam may come in a band's time */

struct Beam {
    BOOL on;                    /* planar: worth timing */
    WORD top;                   /* the beam's line for row 0 */
    UBYTE lace, dbl;            /* rows per line halved; lines per row doubled */
};

static void beam_init(struct Gfx *g, struct Beam *b)
{
    struct ViewPort *vp = &g->scr->ViewPort;
    struct DisplayInfo di;
    ULONG id;
    b->on = g->planar && g->depth > 1 && GfxBase->ActiView;
    if (!b->on)
        return;
    id = GetVPModeID(vp);
    b->lace = (vp->Modes & LACE) ? 1 : 0;
    b->dbl = id != (ULONG)INVALID_ID &&
             GetDisplayInfoData(NULL, (UBYTE *)&di, sizeof(di), DTAG_DISP, id) &&
             (di.PropertyFlags & DIPF_IS_SCANDBL) ? 1 : 0;
    b->top = GfxBase->ActiView->DyOffset + ((vp->DyOffset >> b->lace) << b->dbl);
}

static LONG beam_line(const struct Beam *b, WORD row)
{
    return b->top + (((LONG)row >> b->lace) << b->dbl);
}

/* Wait until the beam is clear of rows r0..r1 for a band's time. */
static void beam_wait(const struct Beam *b, WORD r0, WORD r1)
{
    LONG l0 = beam_line(b, r0) - BAND_LEAD, l1 = beam_line(b, r1) + 2, v;
    ULONG n = 0;
    if (!b->on)
        return;
    do
        v = VBeamPos();
    while (v >= l0 && v <= l1 && ++n < 200000);     /* never for ever */
}

/* Fill x0,y0..x1,y1 with the background, band by band. */
static void band_fill(struct Gfx *g, const struct Beam *b, WORD x0, WORD y0, WORD x1, WORD y1)
{
    dirty = TRUE;
    WORD r, r1;
    if (x1 < x0 || y1 < y0)
        return;
    SetAPen(g->rp, GPEN(PEN_BG));
    SetWriteMask(g->rp, 0xFF);
    for (r = y0; r <= y1; r = r1 + 1) {
        r1 = b->on && r + BAND_ROWS - 1 < y1 ? r + BAND_ROWS - 1 : y1;
        beam_wait(b, r, r1);
        RectFill(g->rp, x0, r, x1, r1);
        WaitBlit();
    }
}

/* Copy bm (w x h) to x, y on the screen, band by band. */
static void band_blit(struct Gfx *g, const struct Beam *b, struct BitMap *bm, WORD x, WORD y,
                      WORD w, WORD h)
{
    dirty = TRUE;
    WORD r, n;
    for (r = 0; r < h; r += n) {
        n = b->on && h - r > BAND_ROWS ? BAND_ROWS : h - r;
        beam_wait(b, y + r, y + r + n - 1);
        BltBitMapRastPort(bm, 0, r, g->rp, x, y + r, w, n, 0xC0);
        WaitBlit();
    }
}

/* The parts of the picture on screen inside x0,y0..x1,y1 and outside the
 * rectangle nx,ny,nw,nh (nw 0: none) cleared. */
static void clear_old(struct Gfx *g, const struct Beam *b, WORD x0, WORD y0, WORD x1, WORD y1,
                      WORD nx, WORD ny, WORD nw, WORD nh)
{
    WORD ox0 = g->pic_x, oy0 = g->pic_y, ox1 = g->pic_x + g->pic_w - 1,
         oy1 = g->pic_y + g->pic_h - 1, ny1, nx1;
    if (!g->pic_w || !g->pic_h)
        return;
    if (ox0 < x0) ox0 = x0;
    if (oy0 < y0) oy0 = y0;
    if (ox1 > x1) ox1 = x1;
    if (oy1 > y1) oy1 = y1;
    if (ox1 < ox0 || oy1 < oy0)
        return;
    if (!nw || !nh) {
        band_fill(g, b, ox0, oy0, ox1, oy1);
        return;
    }
    ny1 = ny + nh - 1;
    nx1 = nx + nw - 1;
    band_fill(g, b, ox0, oy0, ox1, (ny - 1 < oy1 ? ny - 1 : oy1));          /* above */
    {
        WORD a = ny > oy0 ? ny : oy0, z = ny1 < oy1 ? ny1 : oy1;
        if (a <= z) {
            band_fill(g, b, ox0, a, (nx - 1 < ox1 ? nx - 1 : ox1), z);     /* left */
            band_fill(g, b, (nx1 + 1 > ox0 ? nx1 + 1 : ox0), a, ox1, z);  /* right */
        }
    }
    band_fill(g, b, ox0, (ny1 + 1 > oy0 ? ny1 + 1 : oy0), ox1, oy1);        /* below */
}

/* x0,y0..x1,y1 filled with the background without a half-cleared frame:
 * all planes at once, band by band behind the beam (gfx_fill_bg clears the
 * upper planes first, and a picture shows garbled until the rest go). */
void gfx_clear_beam(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1)
{
    OFF_VOID;
    struct Beam b;
    if (!g->scr)
        return;
    beam_init(g, &b);
    band_fill(g, &b, x0, y0, x1, y1);
}

/* Copy bm (w x h) to x, y on the screen without a half-drawn frame. */
void gfx_blit_beam(struct Gfx *g, struct BitMap *bm, WORD x, WORD y, WORD w, WORD h)
{
    OFF_VOID;
    struct Beam b;
    beam_init(g, &b);
    band_blit(g, &b, bm, x, y, w, h);
}

/* The picture on screen moved to x, y: copied there, what is left of its
 * old place cleared; its pens stay its own, so nothing is decoded or
 * remapped again. FALSE (and left as it was) if it cannot be. */
BOOL gfx_picture_move(struct Gfx *g, WORD x, WORD y)
{
    OFF_RET(TRUE);
    struct BitMap *tmp;
    struct Beam b;
    WORD w = g->pic_w, h = g->pic_h;
    if (!w || !h || !g->scr || !g->rp)
        return FALSE;
    if (x == g->pic_x && y == g->pic_y)
        return TRUE;
    if (x < 0 || y < 0 || x + w > g->w || y + h > g->h)
        return FALSE;
    if (!(tmp = AllocBitMap(w, h, g->depth, 0, g->rp->BitMap)))
        return FALSE;
    WaitBlit();
    BltBitMap(g->rp->BitMap, g->pic_x, g->pic_y, tmp, 0, 0, w, h, 0xC0, 0xFF, NULL);
    WaitBlit();
    beam_init(g, &b);
    band_blit(g, &b, tmp, x, y, w, h);
    clear_old(g, &b, 0, 0, g->w - 1, g->h - 1, x, y, w, h);
    WaitBlit();
    FreeBitMap(tmp);
    g->pic_x = x;
    g->pic_y = y;
    return TRUE;
}

/* Clear the picture on screen (as far as it is inside x0,y0..x1,y1),
 * then let its pens go: in that order, so it never shows in pens given to
 * another picture meanwhile. */
void gfx_picture_clear(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1)
{
    OFF_VOID;
    struct Beam b;
    if (g->pic_w && g->scr) {
        beam_init(g, &b);
        clear_old(g, &b, x0, y0, x1, y1, 0, 0, 0, 0);
    }
    gfx_picture_free(g);
}

void gfx_picture_free(struct Gfx *g)
{
    g->pic_w = g->pic_h = 0;
    blk_on = -1;                            /* its block is free for the next */
    if (pic_obj) {
        DisposeDTObject(pic_obj);
        pic_obj = NULL;
    }
    if (pic_npens && g->scr)
        release_pens(g, pic_pens, pic_npens);
    pic_npens = 0;
}

/* The artwork, fonts and smooth style a screen was opened with, let go
 * (the screen itself stays). */
static void style_free(struct Gfx *g)
{
    WaitBlit();
    if (g->logo_masks) {
        FreeMem(g->logo_masks, (ULONG)g->logo_npens * g->logo_h * g->logo_bpr);
        g->logo_masks = NULL;
    }
    if (g->icon_masks) {
        FreeMem(g->icon_masks, (ULONG)ICON_COUNT * g->icon_px * g->icon_bpr);
        g->icon_masks = NULL;
    }
    if (g->mark_masks) {
        FreeMem(g->mark_masks, (ULONG)MARK_PLAY * g->mark_px * g->mark_bpr);
        g->mark_masks = NULL;
    }
    letters_free();
    if (g->sm) {
        sm_free(g->sm);
        g->sm = NULL;
    }
}

/* Change the style (pixel, smooth) on the screen that is open: its
 * artwork, fonts and layout are made again, the screen and window stay
 * (no mode switch, no flash). FALSE: smooth could not be loaded; the pixel
 * style is set instead. The caller draws everything again. */
BOOL gfx_restyle(struct Gfx *g, int style)
{
    BOOL ok = TRUE;
    BOOL dbuf = gfx_dbuf_active();
    if (!g->scr || !g->win)
        return FALSE;
    gfx_dbuf_stop(g);                       /* the font goes on the window's RastPort */
    gfx_picture_free(g);
    style_free(g);
    if (g->font) {
        CloseFont(g->font);
        g->font = NULL;
    }
    g->style = STYLE_PIXEL;                 /* (pixel_scale asks: the pixel style's font) */
    pixel_scale(g);
    if (style == STYLE_SMOOTH && modes[g->mode].kind == K_RTG && g->depth >= 8) {
        if ((g->sm = sm_load(g->wb ? WIN_LINES : sm_lines_for(g->h)))) {
            g->style = STYLE_SMOOTH;
            g->k = sm_scale(g->sm);
        } else {
            ok = FALSE;
        }
    }
    layout_metrics(g);
    SetDrMd(g->rp, JAM1);
    open_font(g);
    if (g->sm) {
        sm_attach(g->sm, g);
        g->font_h = sm_cell_h(g->sm);
        g->baseline = sm_baseline(g->sm);
        g->icon_px = sm_icon_px(g->sm);
        g->mark_px = sm_mark_px(g->sm);
    } else {
        g->icon_px = 16 * g->kint;
        g->mark_px = MARK_SIZE * g->kint;
    }
    cjk_open(g);
    fit_menu(g);
    cache_art(g);
    gfx_fill(g, 0, 0, g->w - 1, g->h - 1, PEN_BG);
    amb_log("style", g->style == STYLE_SMOOTH ? "smooth (same screen)" : "pixel (same screen)");
    if (dbuf)
        gfx_dbuf_start(g);
    return ok;
}

void gfx_close(struct Gfx *g)
{
    int i;
    vo_hide();                              /* (a video's overlay: on this screen) */
    menu_narrow = FALSE;                    /* a new screen starts with its labels */
    if (g->wb)
        gfx_window_log(g);                  /* (while cybergraphics is open) */
    cjk_close();
    gfx_dbuf_stop(g);
    gfx_picture_free(g);
    blk_release(g);
    if (CyberGfxBase) {
        CloseLibrary(CyberGfxBase);
        CyberGfxBase = NULL;
    }
    style_free(g);
    if (g->wb) {
        win_menus_off(g);
        win_free(g);                        /* the buffer, Workbench's pens */
        if (g->win) {
            win_left = g->win->LeftEdge;    /* reopened there, at that size */
            win_top = g->win->TopEdge;
            win_iw = g->w;
            win_ih = g->h;
            win_k = g->k;
        }
    }
    if (g->win) {
        amb_log("CloseWindow", "");
        CloseWindow(g->win);
        g->win = NULL;
    }
    wbw_open = FALSE;                       /* (Workbench may close now) */
    if (g->font) {
        CloseFont(g->font);
        g->font = NULL;
    }
    if (g->scr && g->wb) {
        UnlockPubScreen(NULL, g->scr);      /* Workbench's: never closed */
        g->scr = NULL;
        g->wb = FALSE;
    }
    if (g->scr) {
        BOOL ok;
        if (g->pens_shared) {
            for (i = 0; i < NUM_UI_PENS; i++)
                ReleasePen(g->scr->ViewPort.ColorMap, i);
            for (i = POINTER_PEN0; i < POINTER_PEN0 + 3; i++)
                ReleasePen(g->scr->ViewPort.ColorMap, i);
        }
        amb_log("CloseScreen", "");
        ok = CloseScreen(g->scr);
        amb_log("CloseScreen returned", ok ? "TRUE" : "FALSE (windows still open)");
        g->scr = NULL;
    }
}

/* A UI colour's 0xRRGGBB (ui_palette32), and one between two of them,
 * num/den of the way from a to b */
ULONG gfx_ui_rgb(UBYTE pen)
{
    return ((ui_palette32[1 + pen * 3] >> 24) << 16) | ((ui_palette32[2 + pen * 3] >> 24) << 8) |
           (ui_palette32[3 + pen * 3] >> 24);
}
ULONG gfx_mix_rgb(ULONG a, ULONG b, LONG num, LONG den)
{
    ULONG r = 0;
    int sh;
    for (sh = 0; sh <= 16; sh += 8) {
        LONG ca = (LONG)((a >> sh) & 255), cb = (LONG)((b >> sh) & 255);
        r |= (ULONG)(ca + (cb - ca) * num / den) << sh;
    }
    return r;
}

/* A block in any colour (0xRRGGBB), on a card's true-colour screen (no
 * pen asked for: FillPixelArray); FALSE where there is none (a pen's
 * screen), nothing drawn */
BOOL gfx_rgb_ok(const struct Gfx *g)
{
    return !gfx_off && g->truecolor && CyberGfxBase && g->rp;
}

BOOL gfx_fill_rgb(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1, ULONG rgb)
{
    if (!gfx_rgb_ok(g))
        return FALSE;
    dirty = TRUE;
    if (x1 >= x0 && y1 >= y0)
        FillPixelArray(g->rp, (UWORD)x0, (UWORD)y0, (UWORD)(x1 - x0 + 1), (UWORD)(y1 - y0 + 1), rgb);
    return TRUE;
}

void gfx_fill(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1, UBYTE pen)
{
    OFF_VOID;
    dirty = TRUE;
    if (x1 < x0 || y1 < y0)
        return;
    SetAPen(g->rp, GPEN(pen));
    RectFill(g->rp, x0, y0, x1, y1);
}

/* A rounded rectangle filled: its corners a quarter ellipse of rx pixels
 * across and ry rows down (on a screen of tall pixels ry is half rx, so
 * they look round). Now playing's buttons, and the animations'. */
static WORD isqrt_round(LONG v)
{
    LONG r = 0;
    while ((r + 1) * (r + 1) <= v)
        r++;
    return (WORD)(v - r * r > r ? r + 1 : r);  /* to the nearer */
}

void gfx_rrect(struct Gfx *g, WORD x, WORD y, WORD w, WORD h, WORD rx, WORD ry, UBYTE pen)
{
    OFF_VOID;
    WORD k;
    if (w <= 0 || h <= 0)
        return;
    if (ry * 2 > h)
        ry = h / 2;
    for (k = 0; k < ry; k++) {
        /* row k from the top (and from the bottom): its inset */
        LONG dy = (LONG)(ry - k) * rx;      /* in x units: rows scaled to rx */
        WORD in = rx - isqrt_round((LONG)rx * rx - (dy / ry) * (dy / ry));
        if (in < 0)
            in = 0;
        if (in * 2 >= w)
            in = (w - 1) / 2;
        gfx_fill(g, x + in, y + k, x + w - 1 - in, y + k, pen);
        gfx_fill(g, x + in, y + h - 1 - k, x + w - 1 - in, y + h - 1 - k, pen);
    }
    if (h - 2 * ry > 0)
        gfx_fill(g, x, y + ry, x + w - 1, y + h - 1 - ry, pen);
}

/* Clear to the background, high planes first. A planar fill writes one
 * plane at a time; clearing planes 3+ first means a pixel caught halfway
 * shows one of the dark UI pens 0-7, not a stray colour such as pen 8. */
/* A filled circle of radius r (pixels across) centred on (cx, cy), over
 * bg: round on the monitor, so half as many pixels tall on a screen with
 * tall pixels (640 x 200/256). In the smooth style its edge is
 * anti-aliased (4 x 4 samples a pixel, in the text's blend pens); in the
 * pixel style it is whole pixels. */
void gfx_dot(struct Gfx *g, WORD cx, WORD cy, WORD r, UBYTE pen, UBYTE bg)
{
    OFF_VOID;
    dirty = TRUE;
    LONG rx8, ry8, lim;                     /* radii in eighths of a pixel */
    WORD x, y, ry;
    if (r < 1)
        r = 1;
    rx8 = 8L * r;
    ry8 = gfx_mode_tall(g->mode) ? 4L * r : 8L * r;
    ry = (WORD)((ry8 + 7) / 8);
    lim = rx8 * rx8 * ry8 * ry8;
#define INSIDE(px, py) ((px) * (px) * ry8 * ry8 + (py) * (py) * rx8 * rx8 <= lim)
    SetWriteMask(g->rp, 0xFF);
    if (!g->sm) {
        /* whole pixels: a run per row, inside if the pixel's centre is */
        SetAPen(g->rp, GPEN(pen));
        for (y = -ry; y < ry; y++) {
            LONG py = 8 * y + 4, half = 0;
            while (half < r && INSIDE(8 * half + 4, py))
                half++;
            if (half)
                RectFill(g->rp, cx - half, cy + y, cx + half - 1, cy + y);
        }
        return;
    }
    for (y = -ry; y < ry; y++)
        for (x = -r; x < r; x++) {
            int i, j, n = 0;
            for (j = 0; j < 4; j++)
                for (i = 0; i < 4; i++) {
                    LONG px = 8 * x + 2 * i + 1, py = 8 * y + 2 * j + 1;
                    if (INSIDE(px, py))
                        n++;
                }
            if (n) {
                SetAPen(g->rp, GPEN(sm_pen(g->sm, g, pen, bg, (UBYTE)((n * (SMOOTH_LEVELS - 1) + 8) / 16))));
                WritePixel(g->rp, cx + x, cy + y);
            }
        }
#undef INSIDE
}

void gfx_fill_bg(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1)
{
    OFF_VOID;
    dirty = TRUE;
    if (x1 < x0 || y1 < y0)
        return;
    SetAPen(g->rp, GPEN(PEN_BG));
    if (g->planar && g->depth > 3) {
        /* the high planes, then the low ones: each plane written once (a
         * second fill of all of them wrote planes 3+ twice) */
        SetWriteMask(g->rp, 0xF8);
        RectFill(g->rp, x0, y0, x1, y1);
        SetWriteMask(g->rp, 0x07);
        RectFill(g->rp, x0, y0, x1, y1);
        SetWriteMask(g->rp, 0xFF);
        return;
    }
    RectFill(g->rp, x0, y0, x1, y1);
}

/* ---- tabular figures (TS_TABULAR): the smooth fonts' digits are of
 * different widths, so a time or a count drawn again with others moved
 * what followed it (a bar, the next field) a pixel or two. Each run of
 * digits gets a cell the widest digit's width for each, the digits right
 * in it; FIG_SPACE is an empty cell. */
static BOOL tab_digit(char c)
{
    return (c >= '0' && c <= '9') || c == FIG_SPACE;
}

static BOOL tab_any(const char *s)
{
    for (; *s; s++)
        if (tab_digit(*s))
            return TRUE;
    return FALSE;
}

static WORD tab_cell(struct Gfx *g, int face)
{
    static APTR c_sm;
    static struct TextFont *c_font;
    static WORD cell[TS_FACES];
    char d[2];
    WORD w;
    if (face < 0 || face >= TS_FACES)
        face = 0;
    if (c_sm != (APTR)g->sm || c_font != g->rp->Font) {
        memset(cell, 0, sizeof(cell));      /* (another style or font: measured again) */
        c_sm = (APTR)g->sm;
        c_font = g->rp->Font;
    }
    if (!cell[face]) {
        d[1] = 0;
        for (d[0] = '0'; d[0] <= '9'; d[0]++)
            if ((w = gfx_textlen(g, d, face)) > cell[face])
                cell[face] = w;
    }
    return cell[face];
}

/* the next run of s: digits (and FIG_SPACEs) or not; its length */
static int tab_run(const char *s, char *buf, int max, BOOL *dig)
{
    int k = 0;
    *dig = tab_digit(s[0]);
    while (s[k] && tab_digit(s[k]) == *dig && k < max - 1) {
        buf[k] = s[k];
        k++;
    }
    buf[k] = 0;
    return k;
}

static WORD tab_len(struct Gfx *g, const char *s, int ts)
{
    char buf[128];
    WORD w = 0, cell = tab_cell(g, ts & 0x0F);
    BOOL dig;
    int k;
    while (*s) {
        k = tab_run(s, buf, sizeof(buf), &dig);
        w += dig ? k * cell : gfx_textlen(g, buf, ts & 0x0F);
        s += k;
    }
    return w;
}

static void tab_text(struct Gfx *g, WORD x, WORD y, const char *s, UBYTE fg, UBYTE bg, WORD maxw, int ts)
{
    char buf[128];
    WORD cell = tab_cell(g, ts & 0x0F);
    BOOL dig, opaque = (ts & TS_OPAQUE) != 0;
    int k, plain = ts & ~TS_TABULAR;
    if (maxw > 0 && tab_len(g, s, ts) > maxw) {
        /* too long: as ever, cut short with "..." (no padding) */
        char t[256];
        int i, j = 0;
        for (i = 0; s[i] && j < (int)sizeof(t) - 1; i++)
            if (s[i] != FIG_SPACE)
                t[j++] = s[i];
        t[j] = 0;
        gfx_text(g, x, y, t, fg, bg, maxw, plain);
        return;
    }
    while (*s) {
        k = tab_run(s, buf, sizeof(buf), &dig);
        s += k;
        if (!dig) {
            gfx_text(g, x, y, buf, fg, bg, 0, plain);
            x += gfx_textlen(g, buf, plain);
            continue;
        }
        {
            /* the digits right in their cells (FIG_SPACEs: empty ones) */
            char *d = buf;
            while (*d) {
                char run[128];
                int n = 0;
                BOOL fig = *d == FIG_SPACE;
                WORD slot, w;
                while (d[n] && (d[n] == FIG_SPACE) == fig) {
                    run[n] = d[n];
                    n++;
                }
                run[n] = 0;
                d += n;
                slot = n * cell;
                w = fig ? 0 : gfx_textlen(g, run, plain);
                if (opaque && slot > w)
                    gfx_fill(g, x, y, x + slot - w - 1, y + g->font_h - 1, bg);
                if (!fig)
                    gfx_text(g, x + slot - w, y, run, fg, bg, 0, plain);
                x += slot;
            }
        }
    }
}

WORD gfx_textlen(struct Gfx *g, const char *s, int ts)
{
    ULONG n = strlen(s);
    if ((ts & TS_TABULAR) && tab_any(s) && !cjk_any(s, n))
        return tab_len(g, s, ts);
    if (cjk_any(s, n)) {
        /* Japanese, Chinese, Korean: their glyphs, or a tag; Greek: its
         * glyphs (cjk.c) */
        char buf[300];
        if (cjk_tags()) {
            n = cjk_tagged(s, n, buf, sizeof(buf));
            s = buf;
        }
        if (cjk_any(s, n))
            return cjk_textlen(g, g->rp, s, n, ts & 0x0F);
    }
    if (g->sm)
        return sm_textlen(g->sm, s, n, ts & 0x0F);
    return TextLength(g->rp, (CONST_STRPTR)s, n);
}

/* Text into a RastPort of its own (a text box's bitmap), JAM1, its line's
 * top at y: as gfx_text, Far East characters too. */
void gfx_text_rp(struct Gfx *g, struct RastPort *rp, WORD x, WORD y, const char *s, UBYTE fg,
                 WORD maxw)
{
    struct TextExtent te;
    ULONG n = strlen(s);
    char buf[300];
    if (n && cjk_any(s, n)) {
        if (cjk_tags()) {
            n = cjk_tagged(s, n, buf, sizeof(buf));
            s = buf;
        }
        if (cjk_any(s, n)) {
            cjk_text(g, rp, x, y, s, n, fg, 0, FALSE, TS_BODY, maxw);
            return;
        }
    }
    if (maxw > 0)
        n = TextFit(rp, (CONST_STRPTR)s, n, &te, NULL, 1, maxw, g->font_h + 1);
    if (!n)
        return;
    SetAPen(rp, GPEN(fg));
    Move(rp, x, y + g->baseline);
    Text(rp, (CONST_STRPTR)s, n);
}

void gfx_text(struct Gfx *g, WORD x, WORD y, const char *s, UBYTE fg, UBYTE bg, WORD maxw, int ts)
{
    OFF_VOID;
    dirty = TRUE;
    struct TextExtent te;
    ULONG n = strlen(s);
    BOOL opaque = (ts & TS_OPAQUE) != 0;
    int face = ts & 0x0F;
    char tagged[300];
    if (!n)
        return;
    if ((ts & TS_TABULAR) && tab_any(s) && !cjk_any(s, n)) {
        tab_text(g, x, y, s, fg, bg, maxw, ts);
        return;
    }
    if (cjk_any(s, n)) {
        /* Japanese, Chinese, Korean: their glyphs, or a tag; Greek: its
         * glyphs (cjk.c) */
        if (cjk_tags()) {
            n = cjk_tagged(s, n, tagged, sizeof(tagged));
            s = tagged;
        }
        if (cjk_any(s, n)) {
            if (g->sm && maxw > 0 && cjk_textlen(g, g->rp, s, n, face) > maxw) {
                /* too long: as much as fits, then "..." */
                WORD dots = sm_textlen(g->sm, "...", 3, face), w;
                ULONG k = maxw > dots ? cjk_fit(g, g->rp, s, n, face, maxw - dots) : 0;
                while (k > 0 && s[k - 1] == ' ')
                    k--;
                if (!k)
                    return;
                w = cjk_text(g, g->rp, x, y, s, k, fg, bg, opaque, face, 0);
                sm_text(g->sm, g, x + w, y, "...", 3, face, fg, bg, opaque);
                return;
            }
            cjk_text(g, g->rp, x, y, s, n, fg, bg, opaque, face, maxw);
            return;
        }
    }
    if (g->sm) {
        /* too long: as much as fits, then "..." */
        if (maxw > 0 && sm_textlen(g->sm, s, n, face) > maxw) {
            char buf[256];
            WORD dots = sm_textlen(g->sm, "...", 3, face);
            LONG k = maxw > dots ? sm_fit(g->sm, s, n, face, maxw - dots) : 0;
            if (k > (LONG)sizeof(buf) - 4)
                k = sizeof(buf) - 4;
            while (k > 0 && s[k - 1] == ' ')
                k--;
            if (!k)
                return;
            memcpy(buf, s, k);
            memcpy(buf + k, "...", 4);
            sm_text(g->sm, g, x, y, buf, k + 3, face, fg, bg, opaque);
        } else {
            sm_text(g->sm, g, x, y, s, n, face, fg, bg, opaque);
        }
        return;
    }
    if (maxw > 0)
        n = TextFit(g->rp, (CONST_STRPTR)s, n, &te, NULL, 1, maxw, g->font_h + 1);
    if (!n)
        return;
    SetAPen(g->rp, GPEN(fg));
    if (opaque) {
        SetBPen(g->rp, GPEN(bg));
        SetDrMd(g->rp, JAM2);
    }
    Move(g->rp, x, y + g->baseline);
    Text(g->rp, (CONST_STRPTR)s, n);
    if (opaque)
        SetDrMd(g->rp, JAM1);
}

/* The logo and icons are stamped with BltTemplate: one-pen masks drawn
 * straight onto the screen, the same path as text. Plotting them with
 * WritePixel lost them on RTG screens (the card's fills of the header and
 * menu rows landed afterwards), and so did a cached off-screen bitmap
 * under Amiberry's uaegfx, where short fills into RTG off-screen memory
 * went missing. The logo becomes one mask per pen it uses (pens never
 * overlap, so no pixel is drawn twice); the bar pen is skipped because the
 * header is already that colour. */
/* Set the k x k block of design pixel (i, j) in a mask with bpr bytes a row. */
static void put_block(UBYTE *m, UWORD bpr, UWORD i, UWORD j, UWORD k)
{
    UWORD a, b;
    for (b = 0; b < k; b++) {
        UBYTE *row = m + (ULONG)(j * k + b) * bpr;
        for (a = 0; a < k; a++) {
            UWORD x = i * k + a;
            row[x >> 3] |= 0x80 >> (x & 7);
        }
    }
}

/* Masks of n one-word-a-row bitmaps (rows x 16 bits each), enlarged k
 * times: count masks of (16k or less) x rows*k, bpr bytes a row. */
static UBYTE *enlarge_words(const UWORD *src, UWORD count, UWORD rows, UWORD k, UWORD *bpr_out)
{
    UWORD bpr = ((16 * k + 15) >> 4) << 1, n, r, c;
    ULONG one = (ULONG)rows * k * bpr;
    UBYTE *m = AllocMem(one * count, MEMF_CHIP | MEMF_CLEAR);
    *bpr_out = bpr;
    if (!m)
        return NULL;
    for (n = 0; n < count; n++)
        for (r = 0; r < rows; r++) {
            UWORD bits = src[(ULONG)n * rows + r];
            for (c = 0; c < 16; c++)
                if (bits & (0x8000 >> c))
                    put_block(m + one * n, bpr, c, r, k);
        }
    return m;
}

/* Pixel style: the logo (one mask per pen), menu icons and row markers,
 * enlarged kint times. Smooth style: its own logo (smooth.c); icons and
 * markers are drawn straight from its coverage maps. */
static void cache_art(struct Gfx *g)
{
    const UBYTE *px = logo_lo;
    UWORD w = logo_lo_w, h = logo_lo_h, k = g->kint, i, j, p;
    ULONG size, n;

    if (g->sm) {
        if (!sm_logo(g->sm, g))
            g->logo_masks = NULL;
        g->icon_masks = g->mark_masks = NULL;
        return;
    }
    /* a deep RTG screen shows the smooth logo in the pixel style too */
    g->logo_masks = NULL;
    if (g->truecolor && sm_logo_file(g, k))
        goto icons;
    g->logo_npens = 0;
    for (n = 0; n < (ULONG)w * h; n++) {
        UBYTE pen = px[n];
        if (pen == PEN_BAR)
            continue;
        for (p = 0; p < g->logo_npens && g->logo_pens[p] != pen; p++)
            ;
        if (p == g->logo_npens && p < sizeof(g->logo_pens))
            g->logo_pens[g->logo_npens++] = pen;
    }
    g->logo_w = w * k;
    g->logo_h = h * k;
    g->logo_bpr = ((g->logo_w + 15) / 16) * 2;
    size = (ULONG)g->logo_npens * g->logo_h * g->logo_bpr;
    /* BltTemplate reads its source with the blitter: chip RAM, even rows. */
    g->logo_masks = size ? AllocMem(size, MEMF_CHIP | MEMF_CLEAR) : NULL;
    if (g->logo_masks)
        for (p = 0; p < g->logo_npens; p++) {
            UBYTE *m = g->logo_masks + (ULONG)p * g->logo_h * g->logo_bpr;
            for (j = 0; j < h; j++)
                for (i = 0; i < w; i++)
                    if (px[j * w + i] == g->logo_pens[p])
                        put_block(m, g->logo_bpr, i, j, k);
        }
    for (p = 0; p < g->logo_npens; p++)
        g->logo_pens[p] = GPEN(g->logo_pens[p]);    /* the pens drawn with (a window's) */
icons:
    g->icon_masks = enlarge_words(&icons16[0][0], ICON_COUNT, 16, k, &g->icon_bpr);
    g->mark_masks = enlarge_words(&marks16[0][0], MARK_PLAY, MARK_SIZE, k, &g->mark_bpr);
}

void gfx_logo(struct Gfx *g, WORD x, WORD y)
{
    OFF_VOID;
    dirty = TRUE;
    UWORD p;
    if (!g->logo_masks)
        return;
    SetDrMd(g->rp, JAM1);
    for (p = 0; p < g->logo_npens; p++) {
        PLANEPTR m = (PLANEPTR)(g->logo_masks + (ULONG)p * g->logo_h * g->logo_bpr);
        SetAPen(g->rp, g->logo_pens[p]);
        BltTemplate(m, 0, g->logo_bpr, g->rp, x, y, g->logo_w, g->logo_h);
    }
}

/* A list row marker (sub-menu chevron, checkbox, radio button): every one
 * is MARK_SIZE design units square, so a state change never moves text. */
/* MARK_PLAYING: four bars, a level meter dancing (frames of heights, in
 * the marker's 11 design units), low and still when the music is paused. */
UBYTE gfx_eq_frame;
BOOL gfx_eq_still;

UBYTE gfx_eq_kind;
UBYTE gfx_eq_lev[4];

static void eq_bars(struct Gfx *g, WORD x, WORD y, UBYTE fg, UBYTE bg)
{
    static const UBYTE dance[8][4] = {
        { 4, 9, 6, 10 }, { 7, 5, 9, 6 }, { 10, 7, 4, 8 }, { 6, 10, 7, 4 },
        { 8, 4, 10, 7 }, { 5, 8, 6, 11 }, { 9, 6, 8, 4 }, { 6, 11, 5, 9 }
    };
    static const UBYTE still[4] = { 3, 5, 4, 6 };
    WORD n = g->mark_px, bw = n * 2 / 11, gap, i, left;
    const UBYTE *h = gfx_eq_still ? still : gfx_eq_kind == 1 ? gfx_eq_lev : dance[gfx_eq_frame & 7];
    UBYTE was = g->rp->Mask;
    /* A frame every 120 ms, in the header and a playing row: their pens are
     * below 8 and the planes above clear there, so on a native screen
     * planes 0-2 only (within what the caller allows) */
    if (g->planar && fg < 8 && bg < 8)
        SetWriteMask(g->rp, was & 0x07);
    if (gfx_eq_kind == 2 && !gfx_eq_still) {
        /* the meters': left and right, two bars across, from the left */
        WORD th = n * 3 / 11 > 1 ? n * 3 / 11 : 1, y0 = y + n * 2 / 11, y1 = y + n * 6 / 11;
        gfx_fill(g, x, y, x + n - 1, y + n - 1, bg);
        for (i = 0; i < 2; i++) {
            WORD len = (WORD)((LONG)n * gfx_eq_lev[i] / 11), yy = i ? y1 : y0;
            if (len < 1)
                len = 1;
            gfx_fill(g, x, yy, x + len - 1, yy + th - 1, fg);
        }
        if (g->planar)
            SetWriteMask(g->rp, was);
        return;
    }
    if (bw < 1)
        bw = 1;
    gap = (n - 4 * bw) / 3;
    if (gap < 1)
        gap = 1;
    left = x + (n - (4 * bw + 3 * gap)) / 2;
    gfx_fill(g, x, y, x + n - 1, y + n - 1, bg);
    for (i = 0; i < 4; i++) {
        WORD bh = (WORD)((LONG)n * h[i] / 11), bx = left + i * (bw + gap);
        if (bh < 1)
            bh = 1;
        gfx_fill(g, bx, y + n - bh, bx + bw - 1, y + n - 1, fg);
    }
    if (g->planar)
        SetWriteMask(g->rp, was);
}

void gfx_mark(struct Gfx *g, int mark, WORD x, WORD y, UBYTE fg, UBYTE bg)
{
    if (gfx_off) {
        if (mark != MARK_PLAYING)
            gfx_off_hit(__builtin_return_address(0));  /* (the bars' dance: the layout has its own) */
        return;
    }
    dirty = TRUE;
    PLANEPTR m;
    if (mark == MARK_PLAYING) {
        eq_bars(g, x, y, fg, bg);
        return;
    }
    if (mark < MARK_ARROW || mark > MARK_PLAY)
        return;
    if (g->sm) {
        sm_mark(g->sm, g, mark, x, y, fg, bg);
        return;
    }
    if (!g->mark_masks)
        return;
    m = (PLANEPTR)(g->mark_masks + (ULONG)(mark - 1) * g->mark_px * g->mark_bpr);
    SetAPen(g->rp, GPEN(fg));
    SetDrMd(g->rp, JAM1);
    BltTemplate(m, 0, g->mark_bpr, g->rp, x, y, g->mark_px, g->mark_px);
}

/* A cycle gadget's glyph (an arrow round a circle, as on Intuition's
 * cycle gadgets) in a box px square: drawn as fills of whole runs, so the
 * same in every style. 10 x 9 cells: the circle open at the lower right,
 * its arrowhead a triangle pointing down on the right.
 *   ..####....
 *   .#....#...
 *   #......#..
 *   #....#####
 *   #.....###.
 *   #......#..
 *   #.........
 *   .#....#...
 *   ..####.... */
#define CYC_W 10
#define CYC_H 9
void gfx_cycle_glyph(struct Gfx *g, WORD x, WORD y, WORD px, UBYTE pen)
{
    static const UWORD rows[CYC_H] = { 0x0F0, 0x108, 0x204, 0x21F, 0x20E, 0x204, 0x200, 0x108,
                                       0x0F0 };
    WORD cs = px / CYC_W > 0 ? px / CYC_W : 1, r, c;
    WORD x0 = x + (px - CYC_W * cs) / 2, y0 = y + (px - CYC_H * cs) / 2;
    for (r = 0; r < CYC_H; r++)
        for (c = 0; c < CYC_W; c++) {
            WORD e;
            if (!(rows[r] & (0x200 >> c)))
                continue;
            for (e = c; e + 1 < CYC_W && (rows[r] & (0x200 >> (e + 1))); e++)
                ;
            gfx_fill(g, x0 + c * cs, y0 + r * cs, x0 + (e + 1) * cs - 1, y0 + (r + 1) * cs - 1, pen);
            c = e;
        }
}

/* A shiny disc (a DVD in a drive) in a box px square: its rim and the
 * ring round its hole in rim, the disc in body, glints at its upper left
 * and lower right in shine; the hole left as it is (the row's
 * background). 11 x 11 cells, fills of whole runs as the cycle
 * glyph's, so the same in every style. */
#define DISC_N 11
void gfx_disc_glyph(struct Gfx *g, WORD x, WORD y, WORD px, UBYTE rim, UBYTE body, UBYTE shine)
{
    static const char *const rows[DISC_N] = {
        "...ttttt...", "..twddddt..", ".twwdddddt.", "twwwtttdddt", "tddt...tddt", "tddt...tddt",
        "tddt...tddt", "tdddtttdwwt", ".tdddddwwt.", "..tddddwt..", "...ttttt..."
    };
    WORD cs = px / DISC_N > 0 ? px / DISC_N : 1, r, c;
    WORD x0 = x + (px - DISC_N * cs) / 2, y0 = y + (px - DISC_N * cs) / 2;
    for (r = 0; r < DISC_N; r++)
        for (c = 0; c < DISC_N; c++) {
            char k = rows[r][c];
            WORD e;
            if (k == '.')
                continue;
            for (e = c; e + 1 < DISC_N && rows[r][e + 1] == k; e++)
                ;
            gfx_fill(g, x0 + c * cs, y0 + r * cs, x0 + (e + 1) * cs - 1, y0 + (r + 1) * cs - 1,
                     k == 't' ? rim : k == 'w' ? shine : body);
            c = e;
        }
}

void gfx_icon(struct Gfx *g, int icon, WORD x, WORD y, UBYTE fg, UBYTE bg)
{
    OFF_VOID;
    dirty = TRUE;
    PLANEPTR m;
    if (g->sm) {
        sm_icon(g->sm, g, icon, x, y, fg, bg);
        return;
    }
    if (!g->icon_masks)
        return;
    m = (PLANEPTR)(g->icon_masks + (ULONG)icon * g->icon_px * g->icon_bpr);
    SetAPen(g->rp, GPEN(fg));
    SetDrMd(g->rp, JAM1);
    BltTemplate(m, 0, g->icon_bpr, g->rp, x, y, g->icon_px, g->icon_px);
}

/* A menu icon px pixels square, in the pixel style: the screen's mask
 * enlarged or reduced by whole pixels (Settings > Style's preview, for a
 * font whose artwork is another size). */
void gfx_icon_sized(struct Gfx *g, int icon, WORD x, WORD y, UBYTE fg, WORD px)
{
    OFF_VOID;
    UBYTE *src, *buf;
    WORD bpr = ((px + 15) >> 4) << 1, r, c, sc;
    ULONG size = (ULONG)bpr * px;
    if (g->sm || !g->icon_masks || px <= 0)
        return;
    if (px == g->icon_px) {
        gfx_icon(g, icon, x, y, fg, PEN_BG);
        return;
    }
    if (!(buf = AllocMem(size, MEMF_CHIP | MEMF_CLEAR)))
        return;
    src = g->icon_masks + (ULONG)icon * g->icon_px * g->icon_bpr;
    for (r = 0; r < px; r++) {
        const UBYTE *s = src + (ULONG)(r * g->icon_px / px) * g->icon_bpr;
        for (c = 0; c < px; c++) {
            sc = c * g->icon_px / px;
            if (s[sc >> 3] & (0x80 >> (sc & 7)))
                buf[r * bpr + (c >> 3)] |= 0x80 >> (c & 7);
        }
    }
    dirty = TRUE;
    SetAPen(g->rp, GPEN(fg));
    SetDrMd(g->rp, JAM1);
    BltTemplate((PLANEPTR)buf, 0, bpr, g->rp, x, y, px, px);
    WaitBlit();
    FreeMem(buf, size);
}

/* Laced font i (gfx_laced_fonts), opened on its own: NULL if it is not in
 * the Fonts drawer. Close it with CloseFont. */
struct TextFont *gfx_open_laced_font(int i)
{
    const struct LacedFont *f = &gfx_laced_fonts[i];
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR oldwin = me->pr_WindowPtr;
    struct TextAttr ta;
    struct TextFont *tf = NULL;
    char name[64];
    if (!DiskfontBase)
        return NULL;
    amb_strlcpy(name, "PROGDIR:Fonts/", sizeof(name));
    amb_strlcat(name, f->file, sizeof(name));
    ta.ta_Name = (STRPTR)name;
    ta.ta_YSize = f->ysize;
    ta.ta_Style = FS_NORMAL;
    ta.ta_Flags = FPF_DESIGNED;
    me->pr_WindowPtr = (APTR)-1;
    tf = OpenDiskFont(&ta);
    me->pr_WindowPtr = oldwin;
    return tf;
}

/* ------------------------------------------------------------ big letter */
/* The overlay's letters: A-Z and '#' (accented capitals file under their
 * base letter), built on first use at the size asked and kept until the
 * screen closes or the size changes. */
#define LETTERS (26 + 1)
static struct BigLetter letters[LETTERS];
static WORD letters_ink;

static int letter_slot(UBYTE c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c == '#')
        return 26;
    return -1;
}

static void letters_free(void)
{
    int i;
    WaitBlit();
    for (i = 0; i < LETTERS; i++) {
        if (letters[i].mask)
            FreeMem(letters[i].mask, letters[i].size);
        letters[i].mask = NULL;
    }
    letters_ink = 0;
}

/* Pixel style: the UI font's own glyph blown up in whole pixels. */
static BOOL pixel_letter(struct Gfx *g, UBYTE c, WORD ink_h, struct BigLetter *bl)
{
    struct TextFont *f = g->font;
    const UBYTE *data;
    ULONG lw;
    UWORD off, gw, mod, x, yy;
    LONG idx;
    WORD top = -1, bot = -1, sc;
    if (!f)
        return FALSE;
    idx = (c < f->tf_LoChar || c > f->tf_HiChar) ? f->tf_HiChar - f->tf_LoChar + 1
                                                   : c - f->tf_LoChar;
    lw = ((ULONG *)f->tf_CharLoc)[idx];
    off = (UWORD)(lw >> 16);
    gw = (UWORD)lw;
    data = (const UBYTE *)f->tf_CharData;
    mod = f->tf_Modulo;
    if (!gw)
        return FALSE;
#define FONTBIT(xx, yy2) (data[(ULONG)(yy2) * mod + ((off + (xx)) >> 3)] & (0x80 >> ((off + (xx)) & 7)))
    for (yy = 0; yy < f->tf_YSize; yy++)
        for (x = 0; x < gw; x++)
            if (FONTBIT(x, yy)) {
                if (top < 0)
                    top = yy;
                bot = yy;
                break;
            }
    if (top < 0)
        return FALSE;
    sc = ink_h / (bot - top + 1);
    if (sc < 2)
        sc = 2;
    if (sc > 16)
        sc = 16;
    bl->w = gw * sc;
    bl->h = (bot - top + 1) * sc;
    bl->bpr = ((bl->w + 15) / 16) * 2;
    bl->size = (ULONG)bl->bpr * bl->h;
    bl->cell_w = (UWORD)(f->tf_XSize + 1) * sc;
    bl->mask = AllocMem(bl->size, MEMF_CHIP | MEMF_CLEAR);
    if (!bl->mask)
        return FALSE;
    for (yy = top; yy <= (UWORD)bot; yy++)
        for (x = 0; x < gw; x++)
            if (FONTBIT(x, yy))
                put_block(bl->mask, bl->bpr, x, yy - top, sc);
#undef FONTBIT
    return TRUE;
}

const struct BigLetter *gfx_bigletter(struct Gfx *g, UBYTE c, WORD ink_h)
{
    int i = letter_slot(c);
    struct BigLetter *bl;
    BOOL ok;
    if (i < 0 || ink_h <= 0)
        return NULL;
    if (ink_h != letters_ink) {
        letters_free();
        letters_ink = ink_h;
    }
    bl = &letters[i];
    if (bl->mask)
        return bl;
    ok = g->sm ? sm_bigletter(g->sm, c, ink_h, bl) : pixel_letter(g, c, ink_h, bl);
    if (!ok && bl->mask) {
        FreeMem(bl->mask, bl->size);
        bl->mask = NULL;
    }
    return bl->mask ? bl : NULL;
}

/* One stamp: the overlay is a faint letter behind the list, so even in the
 * smooth style its edges are not worth a stamp per shade. */
void gfx_bigletter_draw(struct Gfx *g, const struct BigLetter *bl, WORD x, WORD y, UBYTE pen)
{
    OFF_VOID;
    dirty = TRUE;
    if (!bl || !bl->mask)
        return;
    SetDrMd(g->rp, JAM1);
    SetAPen(g->rp, GPEN(pen));
    BltTemplate((PLANEPTR)bl->mask, 0, bl->bpr, g->rp, x, y, bl->w, bl->h);
}

/* What the datatype object o holds. */
void pic_info(APTR o, const struct BitMapHeader *bmh, struct PicInfo *pi)
{
    struct DataType *dtn = NULL;
    ULONG mode = 0;
    pi->w = bmh->bmh_Width;
    pi->h = bmh->bmh_Height;
    pi->depth = bmh->bmh_Depth;
    GetDTAttrs(o, PDTA_ModeID, (ULONG)&mode, DTA_DataType, (ULONG)&dtn, TAG_END);
    pi->mode = mode == (ULONG)INVALID_ID ? 0 : mode;
    pi->fmt[0] = 0;
    pi->cls[0] = 0;
    if (dtn && dtn->dtn_Header && dtn->dtn_Header->dth_Name)
        amb_strlcpy(pi->fmt, (const char *)dtn->dtn_Header->dth_Name, sizeof(pi->fmt));
    if (dtn && dtn->dtn_Header && dtn->dtn_Header->dth_BaseName)
        amb_strlcpy(pi->cls, (const char *)dtn->dtn_Header->dth_BaseName, sizeof(pi->cls));
}

void pic_describe(const struct PicInfo *pi, char *out, LONG max)
{
    char c[64];
    if (pi->mode & HAM_KEY)
        sprintf(c, "HAM%lu", (unsigned long)pi->depth);
    else if (pi->depth > 8)
        strcpy(c, _("true colour"));
    else if ((pi->mode & EXTRAHALFBRITE_KEY) && pi->depth == 6)
        strcpy(c, _("64 colours, EHB"));
    else
        sprintf(c, _("%lu colours"), 1UL << pi->depth);
    char t[96];
    sprintf(t, "%lu x %lu, %s", (unsigned long)pi->w, (unsigned long)pi->h, c);
    amb_strlcpy(out, t, max);
}

/* Decode a picture through the registered datatypes. remap: into scr's
 * pens or true colour (the datatype allocates the pens). Without remap the
 * picture keeps its own colour numbers and takes no pens; gfx_picture_obj
 * maps them when it is drawn, so a picture decoded ahead (loader.c) never
 * takes pens from the one on screen. A deeper picture than 8 bits can only
 * be drawn remapped; given scr, it is then remapped after all; without, it
 * is kept as it is, for thumb_make (thumb.c). Safe to call from the loader
 * process. */
APTR pic_decode(const char *path, struct Screen *scr, BOOL remap, BOOL *remapped,
                struct PicInfo *pi)
{
    return pic_decode_fit(path, scr, remap, remapped, pi, 0, 0);
}

/* pic_decode, for a picture that will be shown no bigger than fitw x fith
 * (a thumbnail): a deep one, not remapped, skips the layout, its pixels
 * read from the object as RGB (thumb.c). */
APTR pic_decode_fit(const char *path, struct Screen *scr, BOOL remap, BOOL *remapped,
                    struct PicInfo *pi, ULONG fitw, ULONG fith)
{
    struct BitMapHeader *bmh = NULL;
    Object *o;
    if (!DataTypesBase)
        return NULL;
    if (remap)
        o = NewDTObject((APTR)path, DTA_GroupID, GID_PICTURE,
                        PDTA_Screen, (ULONG)scr, PDTA_Remap, TRUE,
                        PDTA_DestMode, PMODE_V43, OBP_Precision, PRECISION_IMAGE, TAG_END);
    else
        o = NewDTObject((APTR)path, DTA_GroupID, GID_PICTURE, PDTA_Remap, FALSE,
                        PDTA_DestMode, PMODE_V43, TAG_END);
    if (!o)
        return NULL;
    GetDTAttrs(o, PDTA_BitMapHeader, (ULONG)&bmh, TAG_END);
    /* The layout (picture.datatype making its bitmap: 8-11 ms whatever the
     * size, on a 68030) only for a picture that will be drawn. A thumbnail
     * of a deep one (fit given) reads its pixels from the object as RGB
     * (thumb.c) and never uses the bitmap. */
    if (!(fitw && !remap && bmh && bmh->bmh_Depth > 8) &&
        !DoDTMethod(o, NULL, NULL, DTM_PROCLAYOUT, NULL, (ULONG)TRUE) && remap) {
        DisposeDTObject(o);
        return NULL;
    }
    GetDTAttrs(o, PDTA_BitMapHeader, (ULONG)&bmh, TAG_END);
    if (!bmh || !bmh->bmh_Width || !bmh->bmh_Height) {
        DisposeDTObject(o);
        return NULL;
    }
    if (!remap && bmh->bmh_Depth > 8 && scr) {
        DisposeDTObject(o);
        return pic_decode_fit(path, scr, TRUE, remapped, pi, fitw, fith);
    }
    pic_info(o, bmh, pi);
    *remapped = remap;
    return o;
}

/* A picture decoded without remapping, as a bitmap like the screen's in
 * pens obtained for its colours now (pens[], *npens: to release). */
static struct BitMap *own_remap(struct Gfx *g, Object *o, ULONG sw, ULONG sh,
                                UBYTE *pens, UWORD *npens)
{
    struct ColorMap *cm = g->scr->ViewPort.ColorMap;
    ULONG *cregs = NULL, ncol = 0, mod = (sw + 15) & ~15UL, i;
    struct BitMap *src = NULL, *bm, *row = NULL;
    struct RastPort srp, trp;
    struct pdtBlitPixelArray pbpa;
    UBYTE *buf, map[256], used[256];
    BOOL got = FALSE;
    *npens = 0;
    GetDTAttrs(o, PDTA_CRegs, (ULONG)&cregs, PDTA_NumColors, (ULONG)&ncol,
               PDTA_BitMap, (ULONG)&src, TAG_END);
    if (!cregs || !ncol)
        return NULL;
    if (ncol > 256)
        ncol = 256;
    if (!(buf = AllocVec(mod * sh, MEMF_ANY)))
        return NULL;
    pbpa.MethodID = PDTM_READPIXELARRAY;
    pbpa.pbpa_PixelData = buf;
    pbpa.pbpa_PixelFormat = PBPAFMT_LUT8;
    pbpa.pbpa_PixelArrayMod = mod;
    pbpa.pbpa_Left = 0;
    pbpa.pbpa_Top = 0;
    pbpa.pbpa_Width = sw;
    pbpa.pbpa_Height = sh;
    /* DoMethodA, not DoDTMethodA: that goes through DoGadgetMethodA, which
     * puts a GadgetInfo (NULL here) in every message's second longword --
     * here the pixel buffer's address, so the pixels went to address 0 */
    got = DoMethodA(o, (Msg)&pbpa) != 0;
    if (!got && src && (row = AllocBitMap(sw, 1, GetBitMapAttr(src, BMA_DEPTH), 0, NULL))) {
        InitRastPort(&srp);
        srp.BitMap = src;
        trp = srp;
        trp.Layer = NULL;
        trp.BitMap = row;
        ReadPixelArray8(&srp, 0, 0, sw - 1, sh - 1, buf, &trp);
        WaitBlit();
        FreeBitMap(row);
        row = NULL;
        got = TRUE;
    }
    if (!got || !(bm = AllocBitMap(sw, sh, g->depth, BMF_CLEAR, g->rp->BitMap))) {
        FreeVec(buf);
        return NULL;
    }
    memset(used, 0, sizeof(used));
    for (i = 0; i < mod * sh; i++)
        used[buf[i]] = 1;
    for (i = 0; i < 256; i++) {
        map[i] = PEN_BG;
        if (used[i] && i < ncol) {
            LONG pen = ObtainBestPen(cm, cregs[i * 3], cregs[i * 3 + 1], cregs[i * 3 + 2],
                                     OBP_Precision, PRECISION_IMAGE, TAG_END);
            if (pen >= 0) {
                map[i] = pen;
                pens[(*npens)++] = pen;
            }
        }
    }
    for (i = 0; i < mod * sh; i++)
        buf[i] = map[buf[i]];
    InitRastPort(&srp);
    srp.BitMap = bm;
    if (GfxBase->LibNode.lib_Version >= 40) {
        WriteChunkyPixels(&srp, 0, 0, sw - 1, sh - 1, buf, mod);
    } else if ((row = AllocBitMap(sw, 1, g->depth, 0, bm))) {
        trp = srp;
        trp.BitMap = row;
        WritePixelArray8(&srp, 0, 0, sw - 1, sh - 1, buf, &trp);
        WaitBlit();
        FreeBitMap(row);
    }
    FreeVec(buf);
    return bm;
}

/* The size a sw x sh picture is drawn at in a w x h box (tall: on a
 * tall-pixel screen). */
void pic_fit(ULONG sw, ULONG sh, BOOL tall, WORD w, WORD h, BOOL whole, ULONG *pdw, ULONG *pdh)
{
    ULONG sxe, sye, ew, eh, kw, kh, k, dw, dh;
    /* A lowres picture on a tall-pixel hires screen: double its width to
     * keep its shape. */
    sxe = (tall && sw <= 384) ? 2 : 1;
    /* AGS's screenshots are 320 x 128: every other line of a 320 x 256
     * screen. Anything 2.5:1 or wider is taken as such and shown twice as
     * tall, the shape of the screen it came from. */
    sye = sw * 2 >= sh * 5 ? 2 : 1;
    if (sxe == 2 && sye == 2)
        sxe = sye = 1;                      /* the same shape, half the size */
    /* fit (sw*sxe) x (sh*sye) into w x h: a whole scale if 1x fits, so
     * pixels stay square-edged, else shrunk to fit */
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

/* 32 chunky pixels (8 longs, long-aligned) to a long of each of 8
 * bitplanes (out[k]: bit k of each, the first pixel in the top bit). The
 * merge method c2p routines use (as in c2p.library, Kalms's c2p): five
 * rounds of masked swaps between pairs of longs, on longs only, never a
 * byte. Checked against a plain bit-by-bit conversion on 200,000 random
 * inputs. */
#define MERGE(lo, hi, sh, m) \
    do { ULONG t_ = (((hi) >> (sh)) ^ (lo)) & (m); (lo) ^= t_; (hi) ^= t_ << (sh); } while (0)
static void c2p32(const ULONG *c, ULONG *out)
{
    ULONG a0 = c[0], a1 = c[1], a2 = c[2], a3 = c[3], a4 = c[4], a5 = c[5], a6 = c[6], a7 = c[7];
    MERGE(a0, a4, 16, 0x0000FFFFUL);
    MERGE(a1, a5, 16, 0x0000FFFFUL);
    MERGE(a2, a6, 16, 0x0000FFFFUL);
    MERGE(a3, a7, 16, 0x0000FFFFUL);
    MERGE(a0, a2, 8, 0x00FF00FFUL);
    MERGE(a1, a3, 8, 0x00FF00FFUL);
    MERGE(a4, a6, 8, 0x00FF00FFUL);
    MERGE(a5, a7, 8, 0x00FF00FFUL);
    MERGE(a0, a1, 4, 0x0F0F0F0FUL);
    MERGE(a2, a3, 4, 0x0F0F0F0FUL);
    MERGE(a4, a5, 4, 0x0F0F0F0FUL);
    MERGE(a6, a7, 4, 0x0F0F0F0FUL);
    MERGE(a0, a4, 2, 0x33333333UL);
    MERGE(a1, a5, 2, 0x33333333UL);
    MERGE(a2, a6, 2, 0x33333333UL);
    MERGE(a3, a7, 2, 0x33333333UL);
    MERGE(a0, a2, 1, 0x55555555UL);
    MERGE(a1, a3, 1, 0x55555555UL);
    MERGE(a4, a6, 1, 0x55555555UL);
    MERGE(a5, a7, 1, 0x55555555UL);
    out[0] = a7;
    out[1] = a5;
    out[2] = a3;
    out[3] = a1;
    out[4] = a6;
    out[5] = a4;
    out[6] = a2;
    out[7] = a0;
}
#undef MERGE

void gfx_c2p32(const ULONG *c, ULONG *out)
{
    c2p32(c, out);
}

/* A row's groups of 32 pens (long-aligned) to 8 planes' longs (each
 * pointer that plane's first long of them): c2p68k.s, about a fifth
 * quicker than c2p32 a group on a 68020; on a 68040 or 68060 its store
 * buffer's (va_c2p68k_sb: a group's longs written while the next is
 * computed, not all together at its end), a quarter quicker into chip RAM
 * (tools/m68kprof's model). The same planes either way. */
void va_c2p68k(const UBYTE *src, ULONG groups, UBYTE **planes);
void va_c2p68k_sb(const UBYTE *src, ULONG groups, UBYTE **planes);
void gfx_c2p_row(const UBYTE *src, ULONG groups, UBYTE **planes)
{
    static BYTE sb = -1;
    if (sb < 0)
        sb = (SysBase->AttnFlags & (AFF_68040 | AFF_68060)) != 0;
    if (!groups)
        return;
    if (sb)
        va_c2p68k_sb(src, groups, planes);
    else
        va_c2p68k(src, groups, planes);
}

/* Chunky pixels (mod bytes a row, a multiple of 16) into bm. A planar
 * bitmap is written here, 32 pixels at a time (c2p32): graphics.library's
 * WriteChunkyPixels took ~300 ms for a 273 x 218 preview on a 68030. */
void gfx_chunky(struct Gfx *g, struct BitMap *bm, UBYTE *buf, ULONG w, ULONG h,
                         ULONG mod)
{
    struct RastPort rp, trp;
    struct BitMap *row;
    /* a plane's row: BytesPerRow, or in an interleaved bitmap (the
     * screen's friends are) the step from one plane to the next, as
     * BytesPerRow is then all the planes' rows together */
    ULONG pw = bm->BytesPerRow;
    if (bm->Depth > 1 && bm->Planes[1] > bm->Planes[0] &&
        (ULONG)(bm->Planes[1] - bm->Planes[0]) < pw)
        pw = bm->Planes[1] - bm->Planes[0];
    if (g->planar && (GetBitMapAttr(bm, BMA_FLAGS) & BMF_STANDARD) && bm->Depth <= 8 &&
        !(bm->BytesPerRow & 1) && !(pw & 1) && pw >= ((w + 15) >> 4) << 1) {
        /* 32 pixels a step, a long to each plane: a quarter of the writes
         * to chip RAM, which is slow with the display fetching 8 planes.
         * (buf has 32 bytes to spare past its end for the last step.) The
         * last step of a row writes only what the plane's row has room
         * for: a width that is not a multiple of 32 (168, say) left its
         * last word on the next plane's first 16 pixels, noise down the
         * picture's left edge. */
        ULONG y, x, bpr = bm->BytesPerRow, nl = (w + 31) >> 5, d = bm->Depth, k;
        BOOL half = pw < nl * 4;            /* room for a word, not a long, at the end */
        ULONG pl[8];
        UWORD *dst[8];
        WaitBlit();                         /* nothing of the blitter's in it */
        for (y = 0; y < h; y++) {
            const ULONG *c = (const ULONG *)(buf + y * mod);
            for (k = 0; k < d; k++)
                dst[k] = (UWORD *)((UBYTE *)bm->Planes[k] + y * bpr);
            if (d == 8) {
                /* 8 planes: the row's whole groups by the assembler, the
                 * last half one here */
                ULONG full = half ? nl - 1 : nl;
                gfx_c2p_row((const UBYTE *)c, full, (UBYTE **)dst);
                if (!half)
                    continue;
                c += full * 8;
                for (k = 0; k < 8; k++)
                    dst[k] += full * 2;
                x = full;
            } else
                x = 0;
            for (; x < nl; x++, c += 8) {
                c2p32(c, pl);
                if (half && x == nl - 1) {
                    for (k = 0; k < d; k++)
                        *dst[k] = (UWORD)(pl[k] >> 16);
                } else {
                    for (k = 0; k < d; k++) {
                        *(ULONG *)dst[k] = pl[k];
                        dst[k] += 2;
                    }
                }
            }
        }
        return;
    }
    InitRastPort(&rp);
    rp.BitMap = bm;
    if (GfxBase->LibNode.lib_Version >= 40) {
        WriteChunkyPixels(&rp, 0, 0, w - 1, h - 1, buf, mod);
    } else if ((row = AllocBitMap(w, 1, g->depth, 0, bm))) {
        trp = rp;
        trp.BitMap = row;
        WritePixelArray8(&rp, 0, 0, w - 1, h - 1, buf, &trp);
        WaitBlit();
        FreeBitMap(row);
    }
}

/* How many colours a thumbnail made now may have: half the pens free to
 * pictures, the other half for the next one (drawn while this one is
 * still up, in other pens). */
ULONG gfx_draw_ms[3];   /* the last gfx_thumb: colours, pixels, copy to the screen */
ULONG gfx_flips;        /* gfx_present's flips, ever (the debug readout's FPS) */
ULONG gfx_present_ms;   /* the last gfx_present: flip and copy */
/* ---- double buffering (RTG screens; a prototype, PROGDIR:Ambiance.dbuf)
 * Two buffers of the screen (AllocScreenBuffer): everything is drawn into
 * the one not shown, through a RastPort of our own on it (g->rp), and
 * gfx_present shows it at the next vertical blank (ChangeScreenBuffer):
 * nothing is ever seen half drawn, scrolling does not tear. Then, once
 * the other one is no longer shown ("safe to write"), what is now shown
 * is copied into it in one blit, and drawing goes on there: the next
 * frame's changes start from this frame's picture. */
BOOL gfx_dbuf_wanted;
static struct ScreenBuffer *dsb[2];
static struct Layer_Info *dli[2];
static struct Layer *dlay[2];       /* a layer on each: its RastPort clips to the
                                     * screen, as the window's did */
static struct MsgPort *dsafe;
static int dback;               /* the buffer drawn into */
static BOOL dsafe_due;          /* a "safe to write" message is still to come */
static BOOL dbuf_on;

void gfx_dirty(void)
{
    dirty = TRUE;
}

BOOL gfx_dbuf_active(void)
{
    return dbuf_on || wbuf_bm;              /* (a window's buffer is always on) */
}

static void dbuf_wait_safe(void)
{
    if (!dsafe_due)
        return;
    while (!GetMsg(dsafe))
        WaitPort(dsafe);
    dsafe_due = FALSE;
}

void gfx_dbuf_start(struct Gfx *g)
{
    int i;
    if (g->wb || dbuf_on || !gfx_dbuf_wanted || g->planar || !g->scr || !g->win)
        return;                             /* (a window has its buffer from the start) */
    if (!(dsafe = CreateMsgPort()))
        return;
    dsb[0] = AllocScreenBuffer(g->scr, NULL, SB_SCREEN_BITMAP);
    dsb[1] = dsb[0] ? AllocScreenBuffer(g->scr, NULL, SB_COPY_BITMAP) : NULL;
    if (!dsb[1]) {
        if (dsb[0])
            FreeScreenBuffer(g->scr, dsb[0]);
        dsb[0] = NULL;
        DeleteMsgPort(dsafe);
        dsafe = NULL;
        amb_log("double buffering", "could not get a second buffer");
        return;
    }
    /* the second a copy of what is shown, made here: SB_COPY_BITMAP is not
     * always kept to (PrismRTG's came back empty: after the viewer, all
     * drawn before this was missing until drawn again) */
    BltBitMap(dsb[0]->sb_BitMap, 0, 0, dsb[1]->sb_BitMap, 0, 0, g->w, g->h, 0xC0, 0xFF, NULL);
    WaitBlit();
    for (i = 0; i < 2; i++) {
        dsb[i]->sb_DBufInfo->dbi_SafeMessage.mn_ReplyPort = dsafe;
        dsb[i]->sb_DBufInfo->dbi_DispMessage.mn_ReplyPort = NULL;
        dli[i] = LayersBase ? NewLayerInfo() : NULL;
        dlay[i] = dli[i] ? CreateUpfrontLayer(dli[i], dsb[i]->sb_BitMap, 0, 0, g->w - 1, g->h - 1,
                                              LAYERSIMPLE, NULL) : NULL;
        if (!dlay[i]) {
            amb_log("double buffering", "could not make its layers");
            dbuf_on = TRUE;                 /* so that stop undoes it all */
            dback = 1;
            gfx_dbuf_stop(g);
            return;
        }
        SetFont(dlay[i]->rp, g->rp->Font);
        SetDrMd(dlay[i]->rp, JAM1);
    }
    dback = 1;
    dsafe_due = FALSE;
    g->rp = dlay[1]->rp;                    /* a copy of what is shown (SB_COPY_BITMAP) */
    dbuf_on = TRUE;
    dirty = FALSE;
    amb_log("double buffering", "on");
}

/* Show what was drawn, if anything was: TRUE if it flipped (which waited
 * for the vertical blank). */
BOOL gfx_present(struct Gfx *g)
{
    int front;
    ULONG t0;
    if (g->wb && wbuf_bm) {
        /* a window: the buffer copied into it, layers clipping it against
         * the windows in front. No vertical blank is waited for: FALSE, so
         * the caller paces itself as without double buffering. */
        if (!dirty || !g->win)
            return FALSE;
        dirty = FALSE;
        WaitBlit();
        t0 = time_ms();
        win_copy(g, 0, 0, g->w, g->h);
        WaitBlit();
        gfx_present_ms = time_ms() - t0;
        gfx_flips++;
        win_stat(g, gfx_present_ms);
        return FALSE;
    }
    if (!dbuf_on || !dirty)
        return FALSE;
    dirty = FALSE;
    WaitBlit();
    t0 = time_ms();
    while (!ChangeScreenBuffer(g->scr, dsb[dback]))
        WaitTOF();                          /* the last change not done yet */
    dsafe_due = TRUE;
    front = dback;
    dback ^= 1;
    dbuf_wait_safe();                       /* the other no longer shown */
    BltBitMap(dsb[front]->sb_BitMap, 0, 0, dsb[dback]->sb_BitMap, 0, 0, g->w, g->h, 0xC0, 0xFF,
              NULL);
    WaitBlit();
    g->rp = dlay[dback]->rp;
    gfx_present_ms = time_ms() - t0;
    gfx_flips++;
    return TRUE;
}

/* A small update (the header's clock, the debug readout, Now playing's
 * meters): drawn into the hidden buffer as usual between these two, then
 * shown with the next flip like anything else. It was copied straight
 * into the shown buffer, no flip, a flip once having shown a hidden mouse
 * pointer again on some RTG system; but a copy at no particular moment
 * tore Now playing's meters, 25 times a second (Brian's A3000, ZZ9000,
 * PrismRTG 1.5b13, where a flip leaves the hidden pointer hidden). */
BOOL gfx_quiet_begin(void)
{
    return dirty;
}

void gfx_quiet_end(struct Gfx *g, BOOL was, WORD x0, WORD y0, WORD x1, WORD y1)
{
    if (gfx_off) {
        dirty = was;                /* (a layout draws: no classic part to copy across) */
        return;
    }
    if (g->wb && wbuf_bm) {
        if (x1 >= x0 && y1 >= y0 && g->win) {
            WaitBlit();
            win_copy(g, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
            WaitBlit();
        }
        dirty = was;
        return;
    }
    if (!dbuf_on)
        return;
    dirty = was || (x1 >= x0 && y1 >= y0);   /* (flipped by gfx_present, at the vertical blank) */
}

/* Back to drawing straight onto the screen (the viewer, closing). */
void gfx_dbuf_stop(struct Gfx *g)
{
    int i;
    if (g->wb) {
        gfx_present(g);         /* a window keeps its buffer: what is drawn next goes there too */
        return;
    }
    if (!dbuf_on)
        return;
    if (dlay[0] && dlay[1])
        gfx_present(g);
    dbuf_wait_safe();
    if (dback == 0) {
        /* the copy is shown: the screen's own bitmap back, with the same */
        BltBitMap(dsb[1]->sb_BitMap, 0, 0, dsb[0]->sb_BitMap, 0, 0, g->w, g->h, 0xC0, 0xFF, NULL);
        WaitBlit();
        while (!ChangeScreenBuffer(g->scr, dsb[0]))
            WaitTOF();
        dsafe_due = TRUE;
        dbuf_wait_safe();
    }
    for (i = 0; i < 2; i++) {
        if (dlay[i])
            DeleteLayer(0, dlay[i]);
        if (dli[i])
            DisposeLayerInfo(dli[i]);
        dlay[i] = NULL;
        dli[i] = NULL;
    }
    FreeScreenBuffer(g->scr, dsb[1]);
    FreeScreenBuffer(g->scr, dsb[0]);
    dsb[0] = dsb[1] = NULL;
    DeleteMsgPort(dsafe);
    dsafe = NULL;
    dbuf_on = FALSE;
    g->rp = g->win->RPort;
}


/* Can this screen show thumbnails (gfx_thumb)? */
BOOL gfx_thumbs(struct Gfx *g)
{
    return g->truecolor ? CyberGfxBase != NULL : g->pens_shared;
}

LONG gfx_thumb_colours(struct Gfx *g)
{
    struct PaletteExtra *pe = g->scr ? g->scr->ViewPort.ColorMap->PalExtra : NULL;
    LONG all = g->depth >= 8 ? 256 : 1L << g->depth;
    LONG n = ((pe ? (LONG)pe->pe_NFree : all / 2) + pic_npens) / 2;
    if (g->truecolor)
        return THUMB_DEEP;                  /* its own colours, uncut: no pens to share */
    if (blk_n)
        return blk_n;                       /* a block's worth */
    if (n > all)
        n = all;
    return n < 16 ? 16 : n;
}

/* Draw a thumbnail (thumb.c) centred across in the w x h box at x, y, in
 * pens obtained now; the one on screen is replaced as by gfx_picture_obj.
 * pi: what the picture is (shown in the pane). */
static BOOL thumb_draw(struct Gfx *g, const struct Thumb *t, const struct PicInfo *pi, WORD x,
                       WORD y, WORD w, WORD h, WORD *drawn_h, struct BitMap **keep);

BOOL gfx_thumb(struct Gfx *g, const struct Thumb *t, const struct PicInfo *pi, WORD x, WORD y,
               WORD w, WORD h, WORD *drawn_h)
{
    OFF_RET(TRUE);
    return thumb_draw(g, t, pi, x, y, w, h, drawn_h, NULL);
}

/* A thumbnail as a bitmap like the screen's, in pens taken now as the
 * picture on screen's (gfx_picture_free lets them go): for a text box to
 * copy from as it scrolls. NULL: could not. FreeBitMap it after. */
struct BitMap *gfx_thumb_bitmap(struct Gfx *g, const struct Thumb *t)
{
    struct BitMap *bm = NULL;
    struct PicInfo pi;
    memset(&pi, 0, sizeof(pi));
    if (!thumb_draw(g, t, &pi, 0, 0, g->w, g->h, NULL, &bm))
        return NULL;
    return bm;
}

static BOOL thumb_draw(struct Gfx *g, const struct Thumb *t, const struct PicInfo *pi, WORD x,
                       WORD y, WORD w, WORD h, WORD *drawn_h, struct BitMap **keep)
{
    struct ColorMap *cm;
    struct BitMap *tmp;
    UBYTE *buf, map[256], used[256], pens[256];
    UWORD npens = 0, nused = 0;
    ULONG i, n;
    WORD nx;
    int blk = -1;
    ULONG t_0;
    if (!t || !gfx_thumbs(g))
        return FALSE;
    if (g->truecolor) {
        /* its own colours (THUMB_DEEP), or its colour numbers and their
         * colours, written as they are: off
         * screen, then up in one blit (written straight to the screen it
         * was seen going down, line by line) */
        struct Beam b;
        ULONG t0 = time_ms();
        nx = x + (w - (WORD)t->w) / 2;
        if ((tmp = AllocBitMap(t->w, t->h, GetBitMapAttr(g->rp->BitMap, BMA_DEPTH), BMF_MINPLANES,
                               g->rp->BitMap))) {
            struct RastPort trp;
            InitRastPort(&trp);
            trp.BitMap = tmp;
            thumb_write(t, &trp, 0, 0);
            if (keep) {
                *keep = tmp;                /* the caller's to copy from */
                gfx_picture_free(g);
                return TRUE;
            }
            gfx_draw_ms[1] = time_ms() - t0;
            t0 = time_ms();
            BltBitMapRastPort(tmp, 0, 0, g->rp, nx, y, t->w, t->h, 0xC0);
            WaitBlit();
            FreeBitMap(tmp);
        } else if (keep) {
            return FALSE;
        } else {
            thumb_write(t, g->rp, nx, y);
        }
        gfx_draw_ms[0] = 0;
        gfx_draw_ms[2] = time_ms() - t0;
        beam_init(g, &b);
        clear_old(g, &b, x, y, x + w - 1, y + h - 1, nx, y, t->w, t->h);
        gfx_picture_free(g);
        g->pic = *pi;
        g->pic_x = nx;
        g->pic_y = y;
        g->pic_w = t->w;
        g->pic_h = t->h;
        if (drawn_h)
            *drawn_h = t->h;
        return TRUE;
    }
    n = (ULONG)t->mod * t->h;
    cm = g->scr->ViewPort.ColorMap;
    t_0 = time_ms();
    if (!(buf = AllocVec(n + 32, MEMF_ANY)))     /* + 32: gfx_chunky reads 32 at a time */
        return FALSE;
    if (!(tmp = AllocBitMap(t->w, t->h, g->depth, BMF_CLEAR, g->rp->BitMap))) {
        FreeVec(buf);
        return FALSE;
    }
    memset(used, 0, sizeof(used));
    for (i = 0; i < n; i++)
        used[t->px[i]] = 1;
    for (i = 0; i < 256; i++)
        if (used[i] && i < t->ncol)
            nused++;
    if (blk_n && nused <= blk_n) {
        /* into the free block (not the old picture's): its pens set to
         * this one's colours before it is drawn. With one block, the old
         * picture goes first (it would change colour) */
        blk = blk_count == 2 && blk_on == 0 ? 1 : 0;
        if (blk == blk_on && g->pic_w) {
            struct Beam b;
            beam_init(g, &b);
            clear_old(g, &b, x, y, x + w - 1, y + h - 1, 0, 0, 0, 0);
            gfx_picture_free(g);
        }
        blk_ncol[blk] = 0;
        for (i = 0; i < 256; i++) {
            map[i] = PEN_BG;
            if (used[i] && i < t->ncol) {
                blk_rgb[blk][blk_ncol[blk]] = t->pal[i];
                map[i] = blk_pen[blk][blk_ncol[blk]++];
            }
        }
        blk_set(g, blk);
    }
    for (i = 0; i < 256 && blk < 0; i++) {
        map[i] = PEN_BG;
        if (used[i] && i < t->ncol) {
            ULONG c = t->pal[i];
            LONG pen = ObtainBestPen(cm, ((c >> 16) & 255) * 0x01010101UL,
                                     ((c >> 8) & 255) * 0x01010101UL, (c & 255) * 0x01010101UL,
                                     OBP_Precision, PRECISION_IMAGE, TAG_END);
            if (pen >= 0) {
                map[i] = pen;
                pens[npens++] = pen;
            }
        }
    }
    for (i = 0; i < n; i++)
        buf[i] = map[t->px[i]];
    gfx_draw_ms[0] = time_ms() - t_0;
    t_0 = time_ms();
    gfx_chunky(g, tmp, buf, t->w, t->h, t->mod);
    FreeVec(buf);
    gfx_draw_ms[1] = time_ms() - t_0;
    t_0 = time_ms();
    nx = x + (w - (WORD)t->w) / 2;
    if (keep) {
        *keep = tmp;                        /* the caller's to copy from */
        tmp = NULL;
    } else {
        struct Beam b;
        beam_init(g, &b);
        band_blit(g, &b, tmp, nx, y, t->w, t->h);
        clear_old(g, &b, x, y, x + w - 1, y + h - 1, nx, y, t->w, t->h);
    }
    gfx_draw_ms[2] = time_ms() - t_0;
    if (tmp)
        FreeBitMap(tmp);
    gfx_picture_free(g);                    /* now the old one's pens can go */
    CopyMem(pens, pic_pens, npens);
    pic_npens = npens;
    if (blk >= 0)
        blk_on = blk;
    if (keep)
        return TRUE;                        /* its pens held; no place on screen */
    g->pic = *pi;
    g->pic_x = nx;
    g->pic_y = y;
    g->pic_w = t->w;
    g->pic_h = t->h;
    if (drawn_h)
        *drawn_h = t->h;
    return TRUE;
}

/* Draw a decoded picture (pic_decode) fitted into w x h at (x, y), centred
 * across, keeping its aspect. Lowres pictures on a hires screen are
 * widened 2:1 so they keep their shape. The caller keeps the object (it
 * can be drawn again) unless *taken: one the datatype remapped into a
 * colour table holds those pens, so it stays with the screen until the
 * next picture replaces it. */
BOOL gfx_picture_obj(struct Gfx *g, APTR obj, BOOL remapped, WORD x, WORD y, WORD w, WORD h,
                     BOOL whole, WORD *drawn_h, BOOL *taken)
{
    OFF_RET(TRUE);
    dirty = TRUE;
    Object *o = obj;
    struct BitMapHeader *bmh = NULL;
    struct BitMap *bm = NULL, *tmp, *own = NULL;
    struct BitScaleArgs bsa;
    ULONG sw, sh, dw, dh;
    UBYTE pens[256];
    UWORD npens = 0;

    /* The picture already on screen stays, pens and all, until the new one
     * is drawn over it: the new one is in other pens, so the old one never
     * changes colour, and nothing is cleared first. Drawn band by band
     * with the beam (band_blit): a planar screen changes plane by plane,
     * and a half-drawn picture flashes in other pens' colours. */
    *taken = FALSE;
    if (!o || !(g->pens_shared || g->truecolor))
        return FALSE;
    GetDTAttrs(o, PDTA_BitMapHeader, (ULONG)&bmh, TAG_END);
    if (!bmh || !bmh->bmh_Width || !bmh->bmh_Height)
        return FALSE;
    sw = bmh->bmh_Width;
    sh = bmh->bmh_Height;
    pic_info(o, bmh, &g->pic);
    if (remapped) {
        GetDTAttrs(o, PDTA_DestBitMap, (ULONG)&bm, TAG_END);
        if (!bm)
            GetDTAttrs(o, PDTA_BitMap, (ULONG)&bm, TAG_END);
    } else {
        bm = own = own_remap(g, o, sw, sh, pens, &npens);
    }
    if (!bm)
        return FALSE;
    pic_fit(sw, sh, gfx_mode_tall(g->mode), w, h, whole, &dw, &dh);
    tmp = dw && dh ? AllocBitMap(dw, dh, g->depth, BMF_CLEAR, g->rp->BitMap) : NULL;
    if (!tmp) {
        if (own)
            FreeBitMap(own);
        release_pens(g, pens, npens);
        return FALSE;
    }
    memset(&bsa, 0, sizeof(bsa));
    bsa.bsa_SrcWidth = sw;
    bsa.bsa_SrcHeight = sh;
    bsa.bsa_XSrcFactor = sw;
    bsa.bsa_YSrcFactor = sh;
    bsa.bsa_XDestFactor = dw;
    bsa.bsa_YDestFactor = dh;
    bsa.bsa_SrcBitMap = bm;
    bsa.bsa_DestBitMap = tmp;
    BitMapScale(&bsa);
    WaitBlit();
    {
        struct Beam b;
        WORD nx = x + (w - bsa.bsa_DestWidth) / 2;
        beam_init(g, &b);
        band_blit(g, &b, tmp, nx, y, bsa.bsa_DestWidth, bsa.bsa_DestHeight);
        /* what the new one does not cover of the old, within the box */
        clear_old(g, &b, x, y, x + w - 1, y + h - 1, nx, y, bsa.bsa_DestWidth,
                  bsa.bsa_DestHeight);
    }
    if (drawn_h)
        *drawn_h = bsa.bsa_DestHeight;
    FreeBitMap(tmp);
    gfx_picture_free(g);                    /* now the old one's pens can go */
    if (own) {
        FreeBitMap(own);
        CopyMem(pens, pic_pens, npens);     /* its colours are in our pens now */
        pic_npens = npens;
    } else if (!g->truecolor) {
        pic_obj = o;                        /* holds the pens it is drawn in */
        *taken = TRUE;
    }
    g->pic_x = x + (w - bsa.bsa_DestWidth) / 2;
    g->pic_y = y;
    g->pic_w = bsa.bsa_DestWidth;
    g->pic_h = bsa.bsa_DestHeight;
    return TRUE;
}

void pic_dispose(APTR obj)
{
    if (obj)
        DisposeDTObject((Object *)obj);
}

BOOL gfx_picture(struct Gfx *g, const char *path, WORD x, WORD y, WORD w, WORD h, BOOL whole,
                 WORD *drawn_h)
{
    OFF_RET(TRUE);
    struct PicInfo pi;
    BOOL remapped = FALSE;
    APTR o;
    struct Thumb *t;
    BOOL taken, ok;
    if (!(g->pens_shared || g->truecolor))
        return FALSE;
    if (gfx_thumbs(g) &&
        ((t = ilbm_thumb(path, w, h, gfx_mode_tall(g->mode), whole, gfx_thumb_colours(g), &pi)) ||
         (t = jpeg_thumb(path, w, h, gfx_mode_tall(g->mode), whole, gfx_thumb_colours(g), &pi,
                         "picture")))) {
        ok = gfx_thumb(g, t, &pi, x, y, w, h, drawn_h);     /* an ILBM or a JPEG: no datatype */
        thumb_free(t);
        return ok;
    }
    o = pic_decode(path, g->scr, g->truecolor, &remapped, &pi);
    if (!o)
        return FALSE;
    ok = gfx_picture_obj(g, o, remapped, x, y, w, h, whole, drawn_h, &taken);
    if (!taken)
        DisposeDTObject((Object *)o);
    return ok;
}

/* ---- which datatype reads each picture format (System Information).
 * datatypes.library is asked about a tiny file of each format, written to
 * T: and deleted again: the descriptor it picks, and the class behind it
 * (with its version), are what Ambiance will get for such a picture. */
static const UBYTE s_ilbm[] = { 'F','O','R','M', 0,0,0,46, 'I','L','B','M',
    'B','M','H','D', 0,0,0,20, 0,1, 0,1, 0,0, 0,0, 1, 0, 0, 0, 0,0, 10, 11, 0,1, 0,1,
    'C','M','A','P', 0,0,0,6, 0,0,0, 255,255,255, 'B','O','D','Y', 0,0,0,2, 0,0 };
static const UBYTE s_gif[] = { 'G','I','F','8','9','a', 1,0, 1,0, 0x80, 0, 0,
    0,0,0, 255,255,255, ',', 0,0, 0,0, 1,0, 1,0, 0, 2, 2, 0x44, 1, 0, ';' };
static const UBYTE s_jpeg[] = { 0xFF,0xD8, 0xFF,0xE0, 0,16, 'J','F','I','F',0, 1,1, 0, 0,1, 0,1,
    0,0, 0xFF,0xD9 };
static const UBYTE s_png[] = { 0x89,'P','N','G',13,10,26,10, 0,0,0,13, 'I','H','D','R',
    0,0,0,1, 0,0,0,1, 8, 2, 0, 0, 0, 0x90,0x77,0x53,0xDE, 0,0,0,0, 'I','E','N','D',
    0xAE,0x42,0x60,0x82 };
static const UBYTE s_bmp[] = { 'B','M', 58,0,0,0, 0,0,0,0, 54,0,0,0, 40,0,0,0, 1,0,0,0, 1,0,0,0,
    1,0, 24,0, 0,0,0,0, 4,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 255,255,255,0 };
static const UBYTE s_pcx[] = { 10, 5, 1, 8, 0,0, 0,0, 0,0, 0,0, 72,0, 72,0 };
static const UBYTE s_tga[] = { 0, 0, 2, 0,0, 0,0, 0, 0,0, 0,0, 1,0, 1,0, 24, 0, 255,255,255 };

static const struct { const char *fmt, *ext; const UBYTE *data; UWORD len; } dt_sample[] = {
    { "ILBM", "iff", s_ilbm, sizeof(s_ilbm) }, { "GIF", "gif", s_gif, sizeof(s_gif) },
    { "JPEG", "jpg", s_jpeg, sizeof(s_jpeg) }, { "PNG", "png", s_png, sizeof(s_png) },
    { "BMP", "bmp", s_bmp, sizeof(s_bmp) }, { "PCX", "pcx", s_pcx, sizeof(s_pcx) },
    { "TGA", "tga", s_tga, sizeof(s_tga) },
};

/* The datatype that reads sample i (written to T: and recognised as a
 * file is), or NULL: ReleaseDataType it. No requesters: the caller's
 * pr_WindowPtr. */
static struct DataType *dt_of_sample(LONG i)
{
    struct DataType *dtn = NULL;
    char file[40];
    BPTR fh, l;
    sprintf(file, "T:Ambiance-probe.%s", dt_sample[i].ext);
    if ((fh = Open((CONST_STRPTR)file, MODE_NEWFILE))) {
        Write(fh, (APTR)dt_sample[i].data, dt_sample[i].len);
        Close(fh);
    }
    if ((l = Lock((CONST_STRPTR)file, SHARED_LOCK))) {
        dtn = ObtainDataTypeA(DTST_FILE, (APTR)l, NULL);
        UnLock(l);
    }
    DeleteFile((CONST_STRPTR)file);
    if (dtn && (!dtn->dtn_Header || dtn->dtn_Header->dth_GroupID != GID_PICTURE)) {
        ReleaseDataType(dtn);
        dtn = NULL;
    }
    return dtn;
}

/* Pictures of this format ("JPEG", "PNG") are read by the ZZ9000's own
 * datatype (zz9k-picture.datatype, its descriptor moved from
 * SYS:Storage/DataTypes to DEVS:DataTypes): decoded on the card. */
BOOL pic_on_card(const char *fmt)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR oldwin = me->pr_WindowPtr;
    BOOL r = FALSE;
    LONG i;
    if (!DataTypesBase)
        return FALSE;
    me->pr_WindowPtr = (APTR)-1;
    for (i = 0; i < (LONG)(sizeof(dt_sample) / sizeof(dt_sample[0])); i++) {
        struct DataType *dtn;
        if (strcmp(dt_sample[i].fmt, fmt) || !(dtn = dt_of_sample(i)))
            continue;
        r = dtn->dtn_Header->dth_BaseName &&
            !amb_stricmp((const char *)dtn->dtn_Header->dth_BaseName, "zz9k-picture");
        ReleaseDataType(dtn);
    }
    me->pr_WindowPtr = oldwin;
    return r;
}

void pic_datatypes(void (*out)(void *ctx, const char *line), void *ctx)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR oldwin = me->pr_WindowPtr;
    struct Library *lib;
    char line[160];
    LONG i;
    if (!DataTypesBase) {
        out(ctx, "datatypes.library: missing (only IFF ILBM pictures can be shown)");
        return;
    }
    sprintf(line, "datatypes.library %lu.%lu", (unsigned long)DataTypesBase->lib_Version,
            (unsigned long)DataTypesBase->lib_Revision);
    if ((lib = OpenLibrary((CONST_STRPTR)"datatypes/picture.datatype", 0))) {
        sprintf(line + strlen(line), ", picture.datatype %lu.%lu",
                (unsigned long)lib->lib_Version, (unsigned long)lib->lib_Revision);
        CloseLibrary(lib);
    }
    out(ctx, line);
    me->pr_WindowPtr = (APTR)-1;
    for (i = 0; i < (LONG)(sizeof(dt_sample) / sizeof(dt_sample[0])); i++) {
        struct DataType *dtn = dt_of_sample(i);
        if (!dtn) {
            sprintf(line, "  %s: no datatype", dt_sample[i].fmt);
        } else {
            const struct DataTypeHeader *h = dtn->dtn_Header;
            char cls[64];
            const char *base = h->dth_BaseName ? (const char *)h->dth_BaseName : "?";
            sprintf(cls, "datatypes/%.40s.datatype", base);
            if ((lib = OpenLibrary((CONST_STRPTR)cls, 0))) {
                sprintf(line, "  %s: %.40s.datatype %lu.%lu (descriptor %.30s)", dt_sample[i].fmt, base,
                        (unsigned long)lib->lib_Version, (unsigned long)lib->lib_Revision,
                        h->dth_Name ? (const char *)h->dth_Name : "?");
                CloseLibrary(lib);
            } else {
                sprintf(line, "  %s: %.40s.datatype, not found (descriptor %.30s)", dt_sample[i].fmt, base,
                        h->dth_Name ? (const char *)h->dth_Name : "?");
            }
        }
        if (dtn)
            ReleaseDataType(dtn);
        if (i == 0)
            amb_strlcat(line, "; previews read by Ambiance", sizeof(line));
        out(ctx, line);
    }
    me->pr_WindowPtr = oldwin;
}
