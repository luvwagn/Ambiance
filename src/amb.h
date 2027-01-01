/*
 * Ambiance - full-screen media launcher for AmigaOS 3.1+
 * Copyright (c) 2026 Brian King
 */
#ifndef AMB_H
#define AMB_H

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/gfx.h>
#include <graphics/text.h>
#include <graphics/rastport.h>

/* The Makefile passes these from git describe and the build date. */
#ifndef AMB_VERSION
#define AMB_VERSION "0.1.0"
#endif
#ifndef AMB_DATE
#define AMB_DATE    "2.11.2026"
#endif

/* ---------------------------------------------------------------- caps */
struct Caps {
    UWORD cpu;          /* 0, 10, 20, 30, 40, 60 */
    UWORD kick, kick_rev; /* ROM: exec version, SysBase->SoftVer */
    UWORD wb, wb_rev;     /* version.library on disk, 0 if absent */
    BOOL  aga, ecs, pal, ehb, rtg, net, mp3_mhi, mp3_mpega, amissl, ahi, flacdec;
    BOOL  ambaudio;     /* AAC decoded on the ZZ9000's ARM: aar.library, Libs/ambaudio.elf (aarplay.c) */
    BOOL  aac68k;       /* else AAC decoded by the 680x0, fast enough here (aac68k.c) */
    UBYTE zz9000;       /* the ZZ9000 card: 0 none, 2 on Zorro II, 3 on Zorro III */
    BOOL  mpega_zz;     /* mpega.library is the ZZ9000 SDK's: MP3 decoded on the card */
    UWORD zz_rev;       /* zz9k.library 2's revision, 0 not opened (zz_probe) */
    ULONG zz_capbits;   /* ZZ9KQueryCaps' capability_bits */
    ULONG zz_fw;        /* ...its firmware_version, raw */
    BOOL  zz_jpeg1;     /* one-shot JPEG decode (ZZ9KDecodeJpeg: rev 15, CAP_IMAGE_DECODE) */
    BOOL  zz_cpusurf;   /* a surface without ARM_LOCAL is the 68k's to read (probed) */
    BOOL  mpega_own;    /* Ambiance's own ambmpega.library is in its Libs */
    BOOL  emulator;     /* UAE family: Amiberry, WinUAE, FS-UAE */
    BOOL  wb_rtg;       /* the Workbench screen is on the graphics card */
    UWORD wb_w, wb_h;   /* ...and its size (Automatic follows it there) */
    ULONG wb_id;        /* ...its display mode (SM_WB opens in it) */
    UWORD wb_depth;     /* ...and its depth */
    ULONG chipfree, fastfree;
};
void caps_detect(struct Caps *c);
BOOL caps_mode_is_rtg(ULONG id);
ULONG caps_find_rtg_mode(UWORD w, UWORD h, UWORD *depth);   /* by depth_rank (caps_rtg_bits) */
extern UWORD caps_rtg_bits;     /* 16 (the default) or 32: Settings > Display > Colour depth */
UWORD caps_rtg_deepest(UWORD w, UWORD h);   /* the deepest RTG mode of that size, 0 none */
const char *caps_release_name(UWORD version);

/* ---------------------------------------------------------------- pens */
enum {
    PEN_BG = 0, PEN_BAR, PEN_RULE, PEN_TEXT, PEN_DIM, PEN_WHITE, PEN_HL,
    PEN_SELDIM, PEN_ACCENT, PEN_KEYCAP, PEN_FAINT, PEN_YELLOW,
    PEN_PLEX, PEN_PLEX_W2, PEN_PLEX_Y2,    /* Plex's logo: its yellow; white and yellow halved with PEN_BG */
    NUM_UI_PENS = 16,    /* Ambiance's pens are 0-15; 16-31 keep the screen's colours */
    POINTER_PEN0 = 17    /* 17-19: the mouse pointer's colours, from the user's prefs */
};
/* The pen a UI colour is drawn with: itself on Ambiance's own screen; in a
 * window on Workbench, the Workbench pen obtained for it (gfx.c). Every
 * SetAPen / SetBPen of a UI colour goes through this; pens that are not UI
 * colours (32 up: smooth's shades, a picture's) pass through as they are. */
extern UBYTE gfx_penmap[NUM_UI_PENS];
#define GPEN(p) ((UBYTE)(p) < NUM_UI_PENS ? gfx_penmap[(UBYTE)(p)] : (UBYTE)(p))

/* ---------------------------------------------------------------- gfx */
/* The layout is designed for a 256-line screen, in design units. A screen
 * draws it k/256 times larger: 1x on every native mode (640x200/256 hires
 * looks like hires laced, on tall pixels), and on RTG, sized as if the
 * screen had RTG_LINES lines:
 *   pixel style:  a whole factor, lines / RTG_LINES rounded down
 *                 (1024x768 2x, smaller 1x), the pixel art in whole pixels;
 *   smooth style: exactly lines / RTG_LINES (1024x768 2x, 800x600 1.56x,
 *                 640x480 1.25x), anti-aliased text, icons and logo
 *                 pre-rendered for that size (Fonts/amb-smooth/<lines>),
 *                 on 15/16/24/32-bit screens only. */
enum { STYLE_PIXEL, STYLE_SMOOTH };

/* The fonts the laced native screens (640 x 400/512) can use, Settings >
 * Style there (gfx.c). */
struct LacedFont {
    const char *name;   /* as Settings shows it, and as it is saved */
    const char *file;   /* in PROGDIR:Fonts */
    UBYTE ysize;        /* its line height: the layout is ysize/12 */
    UBYTE kint;         /* the artwork enlarged this many times */
};
#define LFONT_COUNT   6
#define LFONT_DEFAULT 2 /* Galmuri11 */
extern const struct LacedFont gfx_laced_fonts[LFONT_COUNT];
extern int gfx_laced_font;          /* set before gfx_open / gfx_restyle */
extern int gfx_rtg_font;            /* RTG's pixel style: one of them, -1 the whole factor */
BOOL gfx_font_fits(int i, WORD lines);
int gfx_rtg_font_shown(WORD lines);
#define RTG_LINES 384           /* keep in step with tools/mksmooth.py */

/* Text faces (gfx_text, gfx_textlen). Pixel style has one font for all. */
enum { TS_BODY, TS_BOLD, TS_SMALL, TS_FACES,
       TS_OPAQUE = 0x10,    /* also fill the background behind the text */
       TS_TABULAR = 0x20 }; /* each digit (and FIG_SPACE) as wide as the widest digit:
                             * numbers that change move nothing after them */
#define FIG_SPACE '\a'     /* (TS_TABULAR) a digit's width, nothing drawn: padding */

/* Screen modes offered in Settings. */
enum { SM_AUTO, SM_WB, SM_NTSC_LORES, SM_PAL_LORES, SM_NTSC_HIRES, SM_PAL_HIRES,
       SM_NTSC_LACED, SM_PAL_LACED, SM_RTG_640, SM_RTG_800, SM_RTG_1024,
       SM_RTG_1280_720, SM_RTG_1280, SM_RTG_1920_1080, SM_RTG_1920, SM_COUNT };

/* What a decoded picture is (gfx_picture, view_show). */
struct PicInfo {
    UWORD w, h, depth;          /* depth > 8: true colour */
    ULONG mode;                 /* its display mode ID (HAM, EHB, hires...) */
    char  fmt[16];              /* the datatype's name: "ILBM", "GIF"... */
    char  cls[24];              /* the class that read it: "warpjpeg"... ("" ilbm.c) */
    UWORD frames;               /* an IFF ANIM's frames (ilbm.c), 0 for a picture */
    ULONG ms;                   /* ...and how long they play */
    UBYTE uncounted;            /* an ANIM whose frames were not counted (ilbm_thumb_quick):
                                 * ilbm_anim_count's to do */
};
struct Gfx {
    struct Screen   *scr;
    struct Window   *win;
    struct RastPort *rp;
    struct TextFont *font;
    BOOL  font_is_ours;
    UWORD w, h, depth;
    UWORD k;            /* layout scale x 256: GU(g, design units) = pixels */
    UBYTE kint;         /* whole factor the pixel artwork is enlarged by */
    UBYTE style;        /* STYLE_* in use (smooth may fall back to pixel) */
    struct Smooth *sm;  /* smooth-style artwork, NULL in pixel style */
    UWORD menu_w, top, row_h, list_top, list_row_h, footer_y, pane_x, pane_w;
    UWORD baseline, font_h;
    UWORD icon_px, mark_px;     /* menu icon and row marker size on screen */
    UWORD logo_w, logo_h;
    BOOL  pens_shared;  /* datatypes may remap into pens 32..255 */
    BOOL  planar;       /* native planar bitmap (FALSE on RTG) */
    BOOL  truecolor;    /* RTG 15/16/24/32-bit: no pen sharing needed for pictures */
    UBYTE *logo_masks;          /* one chip-RAM mask per logo pen, for BltTemplate */
    UBYTE logo_pens[32], logo_npens;
    UWORD logo_bpr;             /* bytes per logo mask row */
    UBYTE *icon_masks;          /* pixel style: menu icon masks in chip RAM */
    UWORD icon_bpr, mark_bpr;   /* bytes per icon / marker mask row */
    UBYTE *mark_masks;          /* pixel style: list row marker masks */
    BYTE  mode;         /* SM_* actually open, never SM_AUTO */
    WORD  pic_x, pic_y, pic_w, pic_h;   /* the picture on screen (pic_w 0: none) */
    struct PicInfo pic;         /* and what it is */
    BOOL  wb;           /* a window on the Workbench screen, not a screen of our own:
                         * g->scr is Workbench's (locked, never closed), everything
                         * is drawn into a buffer of our own and copied into the
                         * window (gfx_present) */
};

/* Design units to pixels on this screen. */
#define GU(g, v) ((WORD)(((LONG)(v) * (g)->k + 128) >> 8))

/* A big letter for the list's letter overlay: one mask in chip RAM for
 * BltTemplate. Built once per letter and size, kept until the screen
 * closes (gfx_bigletter), so scrolling never rebuilds one it has shown. */
struct BigLetter {
    UBYTE *mask;
    ULONG size;
    UWORD w, h, bpr;
    UWORD cell_w;               /* the widest letter at this size */
};

const char *gfx_mode_key(int sm);
const char *gfx_mode_label(int sm);
void gfx_wb_mode_set(const struct Caps *c);              /* SM_WB as Workbench is now */
BOOL gfx_mode_same_size(int a, int b);
int  gfx_mode_from_key(const char *key);                 /* -1 if unknown */
const char *gfx_mode_problem(const struct Caps *c, int sm);  /* NULL if usable */
BOOL gfx_mode_is_rtg(int sm);
BOOL  gfx_mode_tall(int sm);                             /* 640x200/256: tall pixels */
UWORD gfx_mode_depth(int sm);                            /* RTG: bits per pixel found */
int  gfx_mode_auto(const struct Caps *c);
BOOL gfx_open(struct Gfx *g, const struct Caps *c, int sm, int style);
BOOL gfx_laced(int smode);
UWORD gfx_bits(const struct Gfx *g);    /* bits a pixel, as told (a 4-byte "depth 24" says 32) */
BOOL gfx_style_possible(const struct Caps *c, int sm, int style);
void gfx_menu_labels(const char *const *labels, int n); /* before gfx_open */
void gfx_menu_refit(struct Gfx *g);
BOOL gfx_menu_narrow(struct Gfx *g, BOOL narrow);
UWORD gfx_menu_width(struct Gfx *g, BOOL narrow);
BOOL gfx_menu_is_narrow(void);
WORD gfx_pane_w_wide(struct Gfx *g);
void gfx_close(struct Gfx *g);
void gfx_quit(void);                    /* (quitting, after gfx_close) */
BOOL gfx_restyle(struct Gfx *g, int style);    /* same screen, new style (gfx.c) */
void gfx_fill(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1, UBYTE pen);
void gfx_rrect(struct Gfx *g, WORD x, WORD y, WORD w, WORD h, WORD rx, WORD ry, UBYTE pen);
void gfx_fill_bg(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1);
void gfx_dot(struct Gfx *g, WORD cx, WORD cy, WORD r, UBYTE pen, UBYTE bg);   /* filled circle */
/* Text in a cell font_h tall at y; bg is what it is drawn over (smooth
 * edges blend into it). maxw > 0 cuts it to fit; ts is TS_* (| TS_OPAQUE). */
void gfx_text(struct Gfx *g, WORD x, WORD y, const char *s, UBYTE fg, UBYTE bg, WORD maxw, int ts);
WORD gfx_textlen(struct Gfx *g, const char *s, int ts);
void gfx_text_rp(struct Gfx *g, struct RastPort *rp, WORD x, WORD y, const char *s, UBYTE fg,
                 WORD maxw);

/* lang.c: translations. _("English") is its translation in the catalog
 * open (the Workbench's language, or Settings'), or itself; N_() marks a
 * string in a table for tools/catalog.py, translated where it is used. */
const char *amb_tr(const char *s);
ULONG amb_tr_id(const char *s);
#define _(s) amb_tr(s)
#define N_(s) (s)
void amb_lang_scan(void);
int amb_lang_count(void);
const char *amb_lang_name(int i);
const char *amb_lang_wb(void);
void amb_lang_open(const char *lang);
void amb_lang_close(void);
void amb_lang_quit(void);
const char *amb_lang_now(void);
const char *amb_lang_iso(void);

/* cjk.c: Japanese, Chinese and Korean text, kept in strings as three bytes
 * a character (see there), drawn from glyph packs or shown as a tag; and
 * Greek, two bytes a letter, drawn from its own glyphs */
int cjk_dec(const UBYTE *s, ULONG n, ULONG *cp);        /* 2 Greek, 3 Far East, 0 */
int cjk_far_east(const UBYTE *s, ULONG n, ULONG *cp);   /* 3 Far East, else 0 */
BOOL cjk_any(const char *s, ULONG n);
/* the layouts' text (lkit.c): a character's glyph (rows of 16 bits, NULL
 * none), and how much of s the smooth font draws before one */
const UWORD *cjk_glyph(ULONG cp, UWORD *cw, UWORD *ch, UWORD *asc, UWORD *adv);
ULONG cjk_latin_run(struct Gfx *g, const char *s, ULONG n);
ULONG cjk_tagged(const char *s, ULONG n, char *out, ULONG max);
void cjk_open(struct Gfx *g);
void cjk_close(void);
BOOL cjk_tags(void);
WORD cjk_textlen(struct Gfx *g, struct RastPort *rp, const char *s, ULONG n, int face);
ULONG cjk_fit(struct Gfx *g, struct RastPort *rp, const char *s, ULONG n, int face, WORD maxw);
WORD cjk_text(struct Gfx *g, struct RastPort *rp, WORD x, WORD y, const char *s, ULONG n,
              UBYTE fg, UBYTE bg, BOOL opaque, int face, WORD maxw);
void gfx_logo(struct Gfx *g, WORD x, WORD y);
void gfx_icon(struct Gfx *g, int icon, WORD x, WORD y, UBYTE fg, UBYTE bg);
void gfx_cycle_glyph(struct Gfx *g, WORD x, WORD y, WORD px, UBYTE pen);
void gfx_disc_glyph(struct Gfx *g, WORD x, WORD y, WORD px, UBYTE rim, UBYTE body, UBYTE shine);
void gfx_icon_sized(struct Gfx *g, int icon, WORD x, WORD y, UBYTE fg, WORD px);
struct TextFont *gfx_open_laced_font(int i);
void gfx_mark(struct Gfx *g, int mark, WORD x, WORD y, UBYTE fg, UBYTE bg); /* MARK_* icon */
extern UBYTE gfx_eq_frame;      /* MARK_PLAYING's bars: the frame of their dance */
extern BOOL gfx_eq_still;       /*   and still (paused, stopped) */
extern UBYTE gfx_eq_kind;       /*   0 the dance, 1 four bars of gfx_eq_lev (the
                                 *   spectrum's), 2 two across (the meters') */
extern UBYTE gfx_eq_lev[4];     /*   0-11 */
const struct BigLetter *gfx_bigletter(struct Gfx *g, UBYTE c, WORD ink_h);  /* NULL: none */
void gfx_bigletter_draw(struct Gfx *g, const struct BigLetter *bl, WORD x, WORD y, UBYTE pen);

/* ---------------------------------------------------------------- smooth */
#define SMOOTH_LEVELS 8         /* coverage steps: 0 none .. 7 full colour */
struct Smooth *sm_load(UWORD lines);    /* PROGDIR:Fonts/amb-smooth/<lines> */
void sm_free(struct Smooth *s);
void sm_attach(struct Smooth *s, struct Gfx *g);    /* screen open: pens, metrics */
void sm_alpha_allow(BOOL on);        /* text blended in 16 steps (fast, 15-32 bit) */
void sm_detach(struct Smooth *s);
WORD sm_textlen(struct Smooth *s, const char *str, LONG n, int face);
LONG sm_fit(struct Smooth *s, const char *str, LONG n, int face, WORD maxw);
BOOL sm_greek(const struct Smooth *s);  /* it has Greek glyphs (cjk.c's two bytes) */
void sm_text(struct Smooth *s, struct Gfx *g, WORD x, WORD y, const char *str, LONG n,
             int face, UBYTE fg, UBYTE bg, BOOL opaque);
void sm_icon(struct Smooth *s, struct Gfx *g, int icon, WORD x, WORD y, UBYTE fg, UBYTE bg);
void sm_mark(struct Smooth *s, struct Gfx *g, int mark, WORD x, WORD y, UBYTE fg, UBYTE bg);
UWORD sm_icon_px(const struct Smooth *s);
UWORD sm_mark_px(const struct Smooth *s);
UWORD sm_cell_h(const struct Smooth *s);
#define SM_TITLE 3             /* the layouts' title face (the file's TITL; else bold) */
UWORD sm_title_h(const struct Smooth *s);   /* its cell's height */
#define SM_TINY 4              /* the layouts' fine print (the file's TINY; else small) */
UWORD sm_tiny_h(const struct Smooth *s);    /* its cell's height */
UWORD sm_scale(const struct Smooth *s);                 /* x 256 */
UWORD sm_baseline(const struct Smooth *s);
BOOL sm_logo(struct Smooth *s, struct Gfx *g);      /* fills g->logo_* masks and pens */
BOOL sm_logo_file(struct Gfx *g, UWORD scale);      /* pixel style, deep RTG: smooth logo */
/* the smooth logo as it is stored: w x h indices into nc colours (r, g, b), 255 none */
const UBYTE *sm_logo_data(struct Smooth *s, UWORD *w, UWORD *h, UWORD *nc, const UBYTE **pal);
BOOL sm_bigletter(struct Smooth *s, UBYTE c, WORD ink_h, struct BigLetter *bl);
UBYTE sm_pen(struct Smooth *s, struct Gfx *g, UBYTE fg, UBYTE bg, UBYTE level);
UWORD sm_pens_used(const struct Smooth *s);     /* pens its shades and logo took */
const UBYTE *sm_cover(struct Smooth *s, const char *str, LONG n, int face, WORD *dx, WORD *dy,
                      UWORD *w, UWORD *h, UWORD *mod);  /* text as coverage 0-15 (lkit.c) */
const UBYTE *sm_icon_cover(struct Smooth *s, int icon, UWORD *n, UWORD *mod);  /* ICON_* likewise */
/* A picture fitted into w x h at (x, y), centred across; whole: at a whole
 * scale (1x, 2x...) when 1x fits. *drawn_h (may be NULL): its height. */
BOOL gfx_picture(struct Gfx *g, const char *path, WORD x, WORD y, WORD w, WORD h, BOOL whole,
                 WORD *drawn_h);
void gfx_picture_free(struct Gfx *g);
/* The picture on screen cleared (as far as it is inside x0,y0..x1,y1),
 * then its pens let go; without a flash on planar screens. */
void gfx_picture_clear(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1);
BOOL gfx_picture_move(struct Gfx *g, WORD x, WORD y);   /* pens kept */
/* bm (w x h, like the screen's) to x, y, band by band with the beam: no
 * half-drawn frame is seen on a planar screen. */
void gfx_blit_beam(struct Gfx *g, struct BitMap *bm, WORD x, WORD y, WORD w, WORD h);
void gfx_clear_beam(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1);
/* The same in two halves: decoding (any process; remap FALSE takes no
 * pens) and drawing what was decoded (the object stays the caller's, to
 * draw again, unless *taken). */
APTR pic_decode_fit(const char *path, struct Screen *scr, BOOL remap, BOOL *remapped,
                    struct PicInfo *pi, ULONG fitw, ULONG fith);
APTR pic_decode(const char *path, struct Screen *scr, BOOL remap, BOOL *remapped,
                struct PicInfo *pi);
BOOL gfx_picture_obj(struct Gfx *g, APTR obj, BOOL remapped, WORD x, WORD y, WORD w, WORD h,
                     BOOL whole, WORD *drawn_h, BOOL *taken);
/* The size a sw x sh picture is drawn at in a w x h box (tall: the
 * screen has tall pixels; whole: a whole scale when 1x fits). */
void pic_fit(ULONG sw, ULONG sh, BOOL tall, WORD w, WORD h, BOOL whole, ULONG *dw, ULONG *dh);
/* A picture made small, in colours of its own (thumb.c): colour numbers
 * and their colours, no pens. Made in any process, drawn by gfx_thumb. */
struct Thumb {
    UWORD w, h, mod;            /* mod: bytes a row of px (w rounded up to 16) */
    UWORD ncol;
    ULONG pal[256];             /* 0xRRGGBB */
    UBYTE *px;
    ULONG *argb;                /* maxcol THUMB_DEEP: its colours themselves, 0xRRGGBB, w a
                                 * row (px NULL); else NULL */
    UBYTE raw;                  /* the viewer's (view_own_read): the picture at its own
                                 * size (or jdec's nearest), not yet made to fit */
};
#define THUMB_DEEP 0            /* maxcol: no colours of its own, true colour (any true-colour screen) */
struct Thumb *thumb_make(APTR obj, ULONG dw, ULONG dh, LONG maxcol);  /* NULL: could not */
struct Thumb *thumb_from_rgb(const UBYTE *rgb, ULONG sw, ULONG sh, ULONG dw, ULONG dh, LONG maxcol);
#include "shrink.h"            /* rows made small as they come */
/* t (colour numbers) at dw x dh, pixel for pixel; its colour table kept */
struct Thumb *thumb_pick(const struct Thumb *t, ULONG dw, ULONG dh);
/* jpgthumb.c: a JPEG's thumbnail by jdec, built in (NULL: not a JPEG it
 * decodes: use the datatypes); kind says where it came from, for the
 * note of those it does not (Ambiance-jpeg.txt) */
struct Thumb *jpeg_thumb(const char *path, WORD w, WORD h, BOOL tall, BOOL whole, LONG maxcol,
                         struct PicInfo *pi, const char *kind);
void jpeg_thumb_init(void);
/* The viewer's JPEG by jdec, for a gw x gh screen (view_fit): maxcol
 * colours made to fit it, or (THUMB_DEEP) true colour at jdec's nearest
 * scale, raw (made to fit by the screen's scaler) */
struct Thumb *jpeg_view_read(const char *path, UWORD gw, UWORD gh, BOOL tall, LONG maxcol,
                             struct PicInfo *pi);
/* mpgthumb.c: an MPEG video's picture (an I picture through it, not blank:
 * decoded once, then kept in PROGDIR:Cache). *is_mpeg: the file is one
 * mpegv decodes (NULL back: it could not be decoded). */
BOOL mpeg_thumb_wants(const char *path);
struct Thumb *mpeg_thumb(const char *path, WORD w, WORD h, BOOL tall, BOOL whole, LONG maxcol,
                         struct PicInfo *pi, BOOL *is_mpeg, volatile UBYTE *cancel);
void mpeg_thumb_forget(void);       /* (quitting: after the loader's processes) */
ULONG mpeg_trial_us(const UBYTE *buf, ULONG len, ULONG *n, UWORD *w, UWORD *h);
struct BitMap *jpeg_bitmap(const char *path, WORD maxw, WORD maxh, struct BitMap *friend,
                           ULONG *sw, ULONG *sh, struct PicInfo *pi);  /* the viewer's, no datatype */
void thumb_free(struct Thumb *t);
struct Thumb *thumb_new(ULONG w, ULONG h);  /* cleared, no colours yet */
BOOL thumb_reduce(struct Thumb *t, LONG maxcol);    /* colours in use cut to maxcol */
/* A palette for many pictures from their 15-bit histogram (32768 cells): pal its
 * colours, lut every cell's colour number (thumb.c). Returns how many. */
LONG thumb_cut(const ULONG *hist, LONG maxcol, ULONG *pal, UBYTE *lut);
void thumb_times(ULONG *read, ULONG *cells, ULONG *cut, ULONG *map);  /* the last one made */
/* An IFF ILBM (or PBM) read by Ambiance itself (ilbm.c), straight into a
 * thumbnail for a w x h box (pic_fit): no datatype; 0 x 0: at its own size
 * and colours. NULL: not one it reads (a HAM still, deep...) or no memory;
 * try the datatype then. */
struct Thumb *ilbm_thumb(const char *path, WORD w, WORD h, BOOL tall, BOOL whole, LONG maxcol,
                         struct PicInfo *pi);
/* ...an ANIM's frame not held up by counting its frames when they are not
 * known yet (pi->uncounted set): the count is ilbm_anim_count's, after */
struct Thumb *ilbm_thumb_quick(const char *path, WORD w, WORD h, BOOL tall, BOOL whole,
                               LONG maxcol, struct PicInfo *pi);
/* An ANIM's frames and how long they play, counted (and kept) if not known;
 * FALSE: not an ANIM, or *cancel set meanwhile */
BOOL ilbm_anim_count(const char *path, ULONG *frames, ULONG *ms, volatile UBYTE *cancel);
BOOL ilbm_is_anim(const char *path);
/* an ANIM's frame count and length, kept in PROGDIR:Cache/Animations (ilbm.c) */
BOOL anim_fact_get(BPTR fh, const char *path, ULONG *frames, ULONG *ms);
void anim_fact_put(BPTR fh, const char *path, ULONG frames, ULONG ms);    /* an IFF ANIM: its first frame only, never a datatype */
void anim_fact_forget(void);    /* (quitting) */
/* An IFF ANIM played on a screen of its own (anim.c): 0 played (err ""), -1 not;
 * its sound by AHI (ahi) or Paula's channels 2 and 3; on a 16-bit RTG screen on
 * Ambiance's own unless classic (Settings > Display > Animations) */
LONG anim_play(struct Gfx *g, const char *path, BOOL ahi, BOOL classic, char *err, LONG errmax);
/* An MPEG video played by the ZZ9000 the same way, its overlay the picture
 * (Ambiance's RTG screen or window on the card) */
LONG anim_play_video(struct Gfx *g, const char *path, UWORD cpu, char *err, LONG errmax);
struct VProbe;
/* An MPEG stream from a server (url), probed from its first bytes (v; its
 * length in v->ms if known), played as it comes: a seek asks the server
 * again from that time (seek_param and the time in 100 ns units appended,
 * "&startTimeTicks=", Jellyfin's) */
void anim_net_on_stop(void (*stop)(const char *session));
void anim_net_on_relevel(BOOL (*fn)(int dir, ULONG at, char *url, LONG umax, char *seek, LONG smax,
                                     struct VProbe *v));
void anim_net_next_sizes(UWORD dw, UWORD dh, UWORD uw, UWORD uh);
void anim_net_adapt(ULONG from_ms, int can);
int anim_net_relevel(ULONG *ms);
void anim_net_sounds(const int *idx, const char *const *titles, int n, int cur);
int anim_net_sound(void);
LONG anim_play_video_net(struct Gfx *g, const char *url, const char *name, const struct VProbe *v,
                         const char *seek_param, UWORD cpu, char *err, LONG errmax);
/* A DVD's film: the disc in volume vol, or (image) in the image file vol */
LONG anim_play_dvd(struct Gfx *g, const char *vol, BOOL image, UWORD cpu, char *err, LONG errmax);
BOOL anim_has_sound(const char *path);  /* 8SVX samples in it */
BOOL gfx_thumbs(struct Gfx *g);
struct BitMap *gfx_thumb_bitmap(struct Gfx *g, const struct Thumb *t);  /* see gfx.c */
/* Double buffering (RTG; prototype: PROGDIR:Ambiance.dbuf): drawing goes
 * into the buffer not shown; gfx_present shows it, if gfx_dirty was said. */
extern BOOL gfx_dbuf_wanted;
extern ULONG gfx_present_ms;
extern ULONG gfx_flips;
void gfx_dbuf_start(struct Gfx *g);
void gfx_dbuf_stop(struct Gfx *g);
BOOL gfx_present(struct Gfx *g);     /* TRUE: it flipped (a frame waited) */
void gfx_dirty(void);
void gfx_off_hit(const void *at);           /* a classic drawing call under a layout, unseen */
void gfx_off_report(char *out, LONG max, const void *base);   /* who made them (Debug) */
extern BOOL gfx_off;            /* a layout draws: the classic drawing not done (lhost.c) */
extern ULONG gfx_off_hits;      /*   only counted: the screen would have changed */
BOOL gfx_dbuf_active(void);
BOOL gfx_quiet_begin(void);     /* around a small update shown without a flip */
void gfx_quiet_end(struct Gfx *g, BOOL was, WORD x0, WORD y0, WORD x1, WORD y1);
/* A window on Workbench (gfx.c): wanted (Ambiance/Windowed), and why it
 * cannot be had here (NULL: it can). */
extern BOOL gfx_window_wanted;
const char *gfx_window_problem(const struct Caps *c);
/* Settings > Display > Text size, in a window (the smooth style) */
enum { TSIZE_SMALL, TSIZE_MEDIUM, TSIZE_LARGE, TSIZE_XLARGE, TSIZE_COUNT };
extern int gfx_text_size;
int  gfx_window_tsize(void);            /* the size the window has (less, if no room) */
BOOL gfx_window_size_fits(int tsize);   /* room on Workbench for its smallest window */
BOOL gfx_window_font_fits(int lfont);   /* ...for a pixel font's */
int  gfx_font_shown(const struct Gfx *g);   /* RTG or window: the pixel font in use */
void gfx_window_show(struct Gfx *g);   /* window: what was drawn, copied in now */
void gfx_window_show_rect(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1);  /* ...part of it */
/* A window message only the window has (refresh, close): dealt with, TRUE.
 * The close gadget sets gfx_close_asked; the iconify gadget (OS 3.2: a
 * CLOSEWINDOW with code 1) gfx_iconify_asked. */
BOOL gfx_window_msg(struct Gfx *g, ULONG cls, UWORD code);
extern BOOL gfx_close_asked;
extern BOOL gfx_iconify_asked;
/* Iconified (main.c): the window closed, its buffer kept and drawn into
 * unseen (gfx_window_hide), opened again where it was (..._unhide); or,
 * Workbench back from a reset meanwhile, the buffer alone made on its new
 * screen (gfx_open_hidden). gfx_iconify_gadget: the window has one. */
extern BOOL gfx_iconify_gadget;
BOOL gfx_window_hide(struct Gfx *g);
BOOL gfx_window_unhide(struct Gfx *g);
BOOL gfx_open_hidden(struct Gfx *g, const struct Caps *c, int style);
/* The mini player's window (main.c draws it): its zoom gadget and the
 * window's swap them. GFX_MINI_W x GFX_MINI_H at 1x. */
#define GFX_MINI_W 360
#define GFX_MINI_H 100
extern BOOL gfx_mini_asked;
struct Thumb;
void gfx_mini_size(struct Screen *wb, WORD *w, WORD *h, WORD *k);
struct Window *gfx_mini_open(struct Gfx *g, struct Gfx *mg, WORD left, WORD top);
void gfx_mini_show(struct Gfx *mg, WORD x0, WORD y0, WORD x1, WORD y1);
void gfx_mini_refresh(struct Gfx *mg);
void gfx_mini_close(struct Gfx *g, struct Gfx *mg);
void gfx_mini_thumb(struct Gfx *mg, const struct Thumb *t, WORD x, WORD y);
/* Input meant for us: always on our own screen; in a window, only while
 * it is the active one (the joystick and lowlevel see the whole machine). */
BOOL gfx_input_ours(const struct Gfx *g);
ULONG gfx_joy(const struct Gfx *g);    /* ReadJoyPort(1), 0 when not ours */
UBYTE gfx_obtain_rgb(struct Gfx *g, UBYTE r, UBYTE gg, UBYTE b);   /* window: a Workbench pen */
void gfx_window_log(struct Gfx *g);    /* Debug: the window's measurements so far */
/* Resizing (gfx.c): the buffer and metrics for the window's new inside;
 * its place and size kept (WindowBox), given back next time. */
BOOL gfx_window_resize(struct Gfx *g);
WORD gfx_window_grip(const struct Gfx *g);      /* our sizing grip's size, 0 none */
void gfx_window_size_to(struct Gfx *g, WORD iw, WORD ih);
BOOL gfx_window_sizing(struct Gfx *g, ULONG cls, UWORD code, WORD mx, WORD my);
/* Workbench closing (its screen mode changed) and back: gfx.c */
#define GFX_WB_CLOSING 1
#define GFX_WB_GONE 2
#define GFX_WB_BACK 3
ULONG gfx_wb_sigmask(void);
int gfx_wb_event(void);
void gfx_wb_gone(void);
void gfx_wb_signalled(void);
void gfx_wb_want_back(BOOL on);
void gfx_wb_done(void);
void gfx_wb_watch_end(void);
extern ULONG gfx_resized_at;            /* the last NEWSIZE's time, 0 none */
BOOL gfx_window_box(WORD *l, WORD *t, WORD *w, WORD *h, UWORD *k);
void gfx_window_box_set(WORD l, WORD t, WORD w, WORD h, UWORD k);
/* Its Workbench menus: main.c's NewMenu (UserData: what each does). */
struct NewMenu;
void gfx_window_menus(const struct NewMenu *nm);
void gfx_window_menus_again(struct Gfx *g);
ULONG gfx_window_menu_pick(UWORD *code);
#define GFX_MENU_FULL 3                 /* Project > Full screen's (Amiga-F): main.c's WM_FULL */
#define GFX_MENU_ICONIFY 5              /* Project > Iconify's (Amiga-I): main.c's WM_ICONIFY */
void gfx_window_rmb(struct Gfx *g, WORD y);     /* title bar: menus; inside: Back */
/* Full screen from the window, in Workbench's mode (video, the viewer). */
BOOL gfx_fs_enter(struct Gfx *g);
void gfx_fs_leave(struct Gfx *g);
BOOL gfx_fs_on(void);
struct Screen *gfx_own_screen(const struct Gfx *g);  /* its own screen, NULL a window on WB */
extern ULONG gfx_draw_ms[3];    /* the last gfx_thumb's time: colours, pixels, copy up */         /* the screen can show them (gfx_thumb) */
LONG gfx_thumb_colours(struct Gfx *g);
void gfx_chunky(struct Gfx *g, struct BitMap *bm, UBYTE *buf, ULONG w, ULONG h, ULONG mod);
/* 32 chunky pixels (8 longs) to a long of each of 8 planes (out[k]: plane k) */
void gfx_c2p32(const ULONG *c, ULONG *out);
void gfx_c2p_row(const UBYTE *src, ULONG groups, UBYTE **planes);  /* c2p68k.s's: 32 pens a group
                                             * to 8 planes' longs (the store buffer's on a 68040/060) */  /* colours a thumbnail made now may have */
BOOL gfx_thumb(struct Gfx *g, const struct Thumb *t, const struct PicInfo *pi, WORD x, WORD y,
               WORD w, WORD h, WORD *drawn_h);
/* The full-screen picture viewer, on Ambiance's own screen (view.c). On
 * 256-colour and native screens a picture gets the screen's whole palette
 * while it is shown, and the info bar takes its colours from the picture.
 * view_end leaves the screen black; redraw it, then view_restore. */
/* A slideshow's way from one picture to the next (Settings > Display):
 * at once, through black, one into the other, in tiles at random, or in
 * tiles swept across. A screen with a colour table fades through black
 * for all but Cut (its colours are the picture's). */
enum { VT_CUT, VT_FADE, VT_XFADE, VT_TILES, VT_WIPE, VT_COUNT };
extern int view_transition;
BOOL view_begin(struct Gfx *g);
/* pre: decoded ahead; or pre_thumb (made ahead for the screen, given
 * up to view_show), pre_info: what it is */
LONG view_pic_colours(const struct Gfx *g);    /* a picture's most colours here (the viewer's) */
/* The viewer's picture by Ambiance's own readers (IFF of up to 8 planes and
 * PBM; a baseline JPEG unless view_jpeg_card), for a gw x gh screen (true:
 * a true-colour one; else maxcol colours): NULL, the datatypes then.
 * Safe in the loader's process. */
struct Thumb *view_own_read(const char *path, UWORD gw, UWORD gh, BOOL tall, BOOL truecol, LONG maxcol,
                            struct PicInfo *pi);
extern BOOL view_jpeg_card;     /* the ZZ9000's datatype reads JPEG (on the card): it, not jdec */
extern BOOL view_own_off;       /* ENV:Ambiance/ViewOwn 0: the datatypes for all (to compare) */
extern BOOL view_last_own;      /* the picture last shown was read by Ambiance's own reader */
BOOL view_show(struct Gfx *g, const char *path, const char *label, struct PicInfo *pi,
               char *scale, LONG scalemax, APTR pre, BOOL pre_remapped,
               struct Thumb *pre_thumb, const struct PicInfo *pre_info);
/* The size a picture is shown at full screen (gw x gh, tall pixels), and
 * its scale as text (scale may be NULL). */
void view_fit(UWORD gw, UWORD gh, BOOL tall, const struct PicInfo *pi, ULONG *dw, ULONG *dh,
              char *scale, LONG max);
void view_bar(struct Gfx *g, const char *title, const char *detail, const char *hint);
/* Loop (main.c): what plays, again at its end (Now Playing's and video's
 * loop buttons, one setting). */
extern BOOL play_loop;
void view_bar_hide(struct Gfx *g);
/* The mouse's buttons in the bar (instead of the keys' hint), for the next
 * view_bar: previous, play/pause the slideshow, next. */
enum { VB_PREV, VB_PLAY, VB_NEXT, VB_FULL, VB_COUNT };
void view_bar_press(struct Gfx *g, int vb);     /* a key pressed that button: drawn pressed a moment */
void view_bar_tick(struct Gfx *g);              /* (its moment over: drawn raised again) */
void view_bar_buttons(BOOL on, BOOL playing, int full);    /* full: 0 none, 1 to, 2 back */
BOOL view_bar_has_buttons(void);
int  view_bar_hit(struct Gfx *g, WORD x, WORD y);  /* VB_*, -1 none */
BOOL view_bar_at(struct Gfx *g, WORD y);           /* in the bar (shown)? */
void view_pointer(struct Gfx *g, BOOL on);         /* the pointer, while the mouse is used */
BOOL view_pointer_shown(void);
void view_spin(struct Gfx *g, UWORD phase);    /* the next picture coming: in the bar, or a corner */
void view_spin_hide(struct Gfx *g);
BOOL view_bar_shown(void);
void view_end(struct Gfx *g);
void view_restore(struct Gfx *g);
void view_restore_now(struct Gfx *g);    /* the same at once, no fade (a layout loads its own after) */
void pic_describe(const struct PicInfo *pi, char *out, LONG max);   /* "320 x 256, 32 colours" */
struct BitMapHeader;
void pic_info(APTR o, const struct BitMapHeader *bmh, struct PicInfo *pi);   /* o: a datatype */

/* ---------------------------------------------------------------- ags */
enum { IT_DIR = 1, IT_RUN, IT_TEXT, IT_ACTION, IT_PIC, IT_MOD, IT_NET, IT_STATION,
       IT_PLEXDIR, IT_PLEXTRACK, IT_PLEXSRV,      /* Plex (plex.c) */
       IT_SONG,                                   /* a music file here: MP3, FLAC (mods.c) */
       IT_PLEXPHOTO,                              /* a photo of a Plex photo library */
       IT_ANIM };                                 /* an IFF ANIM (Videos: anim.c) */
/* What the left-hand marker column shows for a row (struct Item.mark). */
enum { MARK_NONE, MARK_ARROW, MARK_CHECK_OFF, MARK_CHECK_ON, MARK_RADIO_OFF, MARK_RADIO_ON,
       MARK_PLAY /* a folder Fire plays (slideshow); Right opens it */,
       MARK_PLAYING /* the music playing now: dancing bars, drawn (not a bitmap) */,
       MARK_CYCLE /* a setting Fire steps through (a cycle gadget's glyph, drawn) */,
       MARK_DISC /* a DVD in a drive: a shiny disc (drawn) */ };

struct Item {
    char  *label;       /* what the user sees */
    char  *path;        /* full path: folder, or entry base without .run */
    char  *sortkey;
    UBYTE  kind;
    UBYTE  action;
    UBYTE  mark;        /* MARK_*: folders get MARK_ARROW automatically */
    UBYTE  flags;       /* ITEM_* */
};
#define ITEM_DISABLED 1 /* shown greyed out, cannot be opened */
#define ITEM_HEAD    16 /* a Settings page's heading over a group: not selectable */
#define ITEM_FLAT     2 /* a folder of folders opened as one list (All Games) */
#define ITEM_SPLIT    4 /* AGS entry: path is its folder (shared), sortkey its file
                         * name; item_path() gives the whole path */
#define ITEM_GONE     8 /* its letter's names were dropped to save memory (the
                         * label is the letter): read again before use */
#define ITEM_HIDDEN  32 /* left out of the list being made (pics.c: Videos) */
#define ITEM_PARA    64 /* a text page's line wrapped from a paragraph (wrap_into)... */
#define ITEM_WRAP   128 /* ...and not its first: wrapped again at another width */

/* Keep struct Item a power of two in size: then count * sizeof is a shift.
 * At 18 bytes it became a __mulsi3 call that GCC moved between loading
 * CopyMem's registers and the call, so CopyMem got garbage (see
 * tools/check_syscalls.py). This line fails to compile otherwise. */
typedef char amb_item_size_is_power_of_two
    [(sizeof(struct Item) & (sizeof(struct Item) - 1)) == 0 ? 1 : -1];

struct ItemList {
    APTR          pool;
    struct Item  *items;
    LONG          count, cap;
    const char   *dir_src;      /* list_copy: last folder string copied, */
    char         *dir_dst;      /* and its copy in this pool */
};

struct Ags {
    BOOL found;
    BOOL set_assigns;           /* we had to create AGS: ourselves */
    char root[256];             /* "AGS:" when present */
    char hw[16], adult[4], expertperm[4];
    char added[160];            /* assigns Ambiance made because they were missing */
    struct ItemList top;            /* top-level .ags folders */
};

BOOL ags_init(struct Ags *a);
void ags_free(struct Ags *a);
BOOL list_init(struct ItemList *l);
BOOL list_init_puddle(struct ItemList *l, ULONG puddle);   /* small lists: less slack */
void list_free(struct ItemList *l);
struct Item *list_add(struct ItemList *l, const char *label, const char *path, const char *sortkey, UBYTE kind);
struct Item *list_add_first(struct ItemList *l, const char *label, const char *path,
                            const char *sortkey, UBYTE kind);
void list_drop_first(struct ItemList *l);
void list_sort(struct ItemList *l);
char *list_strdup(struct ItemList *l, const char *s);   /* kept until list_free */
struct Item *list_append(struct ItemList *l, const struct Item *src);
BOOL list_set(struct ItemList *l, LONG idx, const struct Item *src);   /* as it is */
struct Item *list_add_split(struct ItemList *l, const char *label, char *dir,
                            const char *name, UBYTE kind);  /* ITEM_SPLIT; dir in l's pool */
void list_drop_items(struct ItemList *l);   /* free the entries, keep the strings */
struct Item *list_copy(struct ItemList *l, const struct Item *it, const char *label);
char *item_path(const struct Item *it, char *out, LONG max);    /* an entry's whole path: out */
LONG ags_read_dir(const char *dir, struct ItemList *out, BOOL adult);
LONG ags_read_dir_flat(const char *dir, struct ItemList *out, BOOL adult);   /* folders merged */
LONG ags_read_menu(const char *dir, struct ItemList *out, BOOL adult);  /* A-Z folders merged */
BOOL ags_letter_menu(const struct ItemList *subs);   /* its folders are all A-Z... */
void ags_clean_name(const char *raw, char *out, LONG max);
BOOL ags_is_separator(const char *clean);
LONG ags_read_txt(const char *base, char lines[][96], LONG maxlines);
BOOL ags_screenshot_path(const char *base, char *out, LONG max);
void ags_unquote_path(const char *in, char *out, LONG max);
BOOL ags_write_launch_script(const struct Ags *a, const char *base, const char *script);

/* ---------------------------------------------------------------- pictures */
const char *pics_format(const char *name);              /* "GIF".. by name, NULL if none */
LONG pics_read_dir(const char *dir, struct ItemList *out, BOOL vids);  /* -1: cannot be read; vids:
                                 * a Videos folder, its .iff files looked inside (ANIMs) */
BOOL pics_is_anim(const char *path);                    /* an IFF ANIM, whatever its name */
const char *pics_iff_kind(const char *path);            /* an IFF file's FORM ("ILBM", "8SVX".. ) */
/* Pictures in dir, its letter folders' included (-1: unreadable); *ndirs:
 * its other folders; first: the path of its first picture by name. */
LONG pics_scan(const char *dir, LONG *ndirs, char *first, LONG firstmax);
BOOL pics_folder_art(const char *dir, char *out, LONG max);   /* a folder's tile picture */

/* ---------------------------------------------------------------- unpack */
/* Packed files (PowerPacker, XPK, ...) through xfdmaster.library (unpack.c). */
UBYTE *unpack_read_whole(const char *path, ULONG *len);     /* AllocVec, NULL if not */
UBYTE *unpack_buffer(UBYTE *buf, ULONG *len, char *packer, LONG pmax, const char **why);

/* ---------------------------------------------------------------- mods */
/* Folders of modules (mods.c): IT_DIR and IT_MOD rows. */
LONG songs_read_dir(const char *dir, struct ItemList *out);  /* folders with music, music files */
const char *song_format(const char *path);
void songs_can_play(BOOL mp3, BOOL flac, BOOL aac);   /* what the lists show (caps) */
BOOL song_is_aac_name(const char *path);              /* .m4a .m4b .aac .mp4 */
BOOL song_name_ok(const char *name);        /* a music file's name, of a kind played */
/* songinfo.c: what a music file holds */
struct SongInfo {
    char title[100], artist[100], band[100], album[100], year[12], track[12], genre[40];
    char fmt[8];                /* MP3, FLAC, WAV, AIFF, 8SVX */
    ULONG rate, channels, bits, kbps, ms, size;
    BOOL art;                   /* a picture: its folder's or its own */
};
enum { PCM_WAV = 1, PCM_AIFF, PCM_8SVX };
struct PcmFmt {
    UBYTE kind;
    BOOL big, signed8, svx_stereo;  /* big-endian; 8-bit signed; 8SVX's two halves */
    ULONG rate, frames, off, bytes;  /* samples: from off, bytes long */
    UWORD channels, bits, align;
};
BOOL pcm_header(const UBYTE *b, LONG n, struct PcmFmt *f);
BOOL song_info(const char *path, struct SongInfo *si, char *art, LONG artmax, BOOL extract);
BOOL song_folder_art(const char *dir, char *out, LONG max);
int song_lines(const char *path, const struct SongInfo *si, char lines[][96], int max);
int song_dir_lines(const char *dir, char lines[][96], int max, char *art, LONG artmax,
                   BOOL extract);
int song_details(const char *path, char lines[][96], int max, char *art, LONG artmax,
                 char **text);  /* text: album.nfo's review or artist.nfo's biography
                                 * (AllocVec'd, the caller's to FreeVec), else NULL */
BOOL song_art_of(const char *path, char *art, LONG artmax, BOOL extract);

/* Kodi's .nfo files and pictures beside the music (nfo.c): an album
 * folder's album.nfo, the folder above it its artist's artist.nfo; a
 * disc's own folder (CD1, Disc 2) is its album's. */
enum { NFO_NONE, NFO_ALBUM, NFO_ARTIST, NFO_OTHER };
enum { NFO_ART_FANART = 1, NFO_ART_LOGO, NFO_ART_DISC, NFO_ART_ARTIST, NFO_ART_BANNER };
struct Nfo {
    UBYTE kind;                 /* NFO_* (its root element) */
    BOOL born;                  /* formed is a person's birth */
    UWORD rating_max;           /* rating out of this (10, or 5 in old files) */
    char title[100];            /* the album's title, or the artist's name */
    char artist[100];           /* an album's artist */
    char year[8];
    char label[64];
    char genres[100], styles[100], moods[100];  /* ", " between */
    char rating[8];             /* "8.5"; "" none */
    char type[24];              /* an artist's: Person, Group... */
    char formed[32], ended[32]; /* formed or born; disbanded or died */
    char *text;                 /* the review or biography (AllocVec'd), NULL none */
};
BOOL nfo_read(const char *path, struct Nfo *n);     /* one file; nfo_free after, either way */
void nfo_free(struct Nfo *n);
BOOL nfo_album_of(const char *dir, struct Nfo *n);  /* dir: an album's or disc's folder */
BOOL nfo_artist_of(const char *dir, BOOL album, struct Nfo *n);  /* album: dir is an album's */
BOOL nfo_art(const char *dir, int what, BOOL artist, char *out, LONG max);  /* NFO_ART_* */
BOOL nfo_disc_folder(const char *name);
int nfo_album_lines(const struct Nfo *n, char lines[][96], int max);
int nfo_artist_lines(const struct Nfo *n, char lines[][96], int max);
LONG mods_read_dir(const char *dir, struct ItemList *out);  /* -1 if it cannot be read */
BOOL mods_is_module(const char *dir, const char *name);
void mods_label(const char *name, char *out, LONG max);

/* Playing them (modplay.c, ptcore.c): ProTracker modules on Paula, timed
 * by a CIA timer interrupt. Errors come back as text for the user. */
struct MpStatus {
    WORD order, row, songlen, pattern, speed, bpm;
    ULONG elapsed_ms, total_ms;
    UBYTE level[4];             /* the channel meters, 0-64 */
    UWORD level_fine[4];        /* ...the same in 1/256ths (0-16384): drawn to a pixel's part */
    UBYTE sample[4];            /* the sample each channel last started (1-31) */
    WORD sub, subs;             /* subsong (1..) of how many */
    BOOL running, paused;
};
BOOL mp_load(const char *path, char *err, LONG errmax);   /* stops what plays */
BOOL mp_play(char *err, LONG errmax);   /* from where it is (the start once loaded) */
void mp_pause(BOOL on);
void mp_stop(void);                     /* stopped, back at the start */
void mp_rewind(void);
void mp_seek(int pos);                  /* to a position in the song */
void mp_shutdown(void);                 /* hardware and module let go */
void mp_set_volume(int v);              /* 0-64 */
BOOL mp_lend(BOOL on);  /* Paula's channels 2 and 3 lent (an animation's sound), what plays paused */
void mp_hold(BOOL on);  /* a video's or anim's own sound: the mixer let go of AHI or Paula, on after */
int  mp_volume(void);
BOOL mp_loaded(void);
BOOL mp_playing(void);
BOOL mp_paused(void);
BOOL mp_running(void);                  /* playing or paused */
BOOL mp_ended(void);                    /* the song has come round (or F00) */
const char *mp_path(void);
const char *mp_title(void);
const char *mp_tag(void);               /* "M.K.", "ST15"... */
int  mp_samples(void);
const char *mp_sample_name(int i, BOOL *used);
ULONG mp_position_ms(int pos);
void mp_status(struct MpStatus *s);     /* also lets the meters fall: call ~25 a second */
BOOL mp_step(int d);
BOOL mp_can_step(int d);
void mp_tempo_check(void);   /* once a second: the tempo timer's rate, logged if off */                    /* back/on a position: FALSE if it cannot */
void mp_subsongs(int *cur, int *n);
BOOL mp_subsong_step(int d);            /* FALSE: no such subsong */
const char *mp_author(void);
BOOL mp_seek_ms(ULONG ms);
BOOL mp_output_changed(char *err, LONG errmax);   /* Settings > Sound: the mixer's module through it */
/* a station (radio.c's item): its stream played (stream.c) as an engine */
BOOL mp_load_stream(const char *url, const char *name, const char *tag, UWORD cpu, char *err,
                    LONG errmax);
BOOL mp_is_stream(void);            /* a station, or a track (also mp_is_track) */
BOOL mp_load_track(const char *url, const char *title, const char *by, const char *tag,
                   ULONG total_ms, UWORD cpu, ULONG from_ms, ULONG range_from, char *err,
                   LONG errmax);
void mp_track_moved(const char *url, const char *title, const char *by, const char *tag,
                    ULONG total_ms);   /* gapless: the next track heard */
BOOL mp_is_track(void);
const char *mp_track_by(void);
int mp_meter_count(void);

/* Now Playing's visualizations (vis.c): plug-ins drawn in the meters'
 * place, each from what the playing engine can tell (mp_vis_feed). */
enum { VF_LEVELS = 1, VF_VOICES = 2, VF_PCM = 4 };
#define VIS_PCM 128                 /* samples a PCM feed gives */
struct VisVoice {                   /* a Paula voice where it plays now */
    const BYTE *pos, *loop;         /* NULL: silent */
    LONG left, replen;              /* bytes to the end, and of the loop */
    UWORD period;
    UBYTE vol;                      /* 0-64 */
};
struct VisFeed {
    UWORD have;                     /* VF_*: what this engine can give */
    const struct MpStatus *st;      /* the meters' levels and samples (VF_LEVELS) */
    struct VisVoice voice[4];       /* VF_VOICES: Paula's four */
    WORD pcm[VIS_PCM];              /* VF_PCM: the latest played, mono, about 8 kHz */
    UWORD pcm_n;
    ULONG rate;                     /* pcm's rate */
};
UWORD mp_vis_have(void);            /* VF_*: what mp_vis_feed could fill now */
ULONG mp_serial(void);              /* changes with each module, track or station */
void mp_vis_feed(struct VisFeed *f, UWORD want);

struct VisCtx {                     /* where a visualization draws */
    struct Gfx *g;
    WORD x, y, w;                   /* its left, top and width */
    WORD row_h, rows, gap;          /* laid out in rows (the meters'), gap between */
    WORD label_w;                   /* the meters' channel names, left */
};
enum { VIS_METERS, VIS_SPECTRUM, VIS_FLOW, VIS_COUNT };
void vis_set_gfx(struct Gfx *g);    /* the display (whether Flow can be) */
BOOL vis_draw_full(struct Gfx *g, WORD x, WORD y, WORD w, WORD h, BOOL first);
/* amphost.c: AmigaAMP's visual plug-ins, hosted */
BOOL amp_host_start(void);          /* its port (FALSE: AmigaAMP's own is up) */
void amp_host_end(void);            /* (a plug-in asked to go first) */
BOOL amp_launch(const char *path, char *err, LONG errmax);
BOOL amp_attached(void);
BOOL amp_ours(void);                /* attached, and started by Ambiance */
void amp_tick(void);                /* each frame: its messages; the sound, the plug-in told */
void amp_stop(ULONG wait_ms);
/* visflow.c: Flow, on graphics cards */
BOOL vf_possible(const struct Gfx *g);
BOOL vf_draw(struct Gfx *g, WORD x, WORD y, WORD w, WORD h, const WORD *wave, int n, const UBYTE *lev,
             int nlev, BOOL full);
void vf_stop(void);
void vf_clip(WORD bottom);          /* rows shown above this y only (0x7FFF: all) */
void vf_timing(ULONG *frames, ULONG *ms);
const char *vis_name(int v);        /* N_(): translate where shown */
void vis_select(int v);             /* (also lifts a pause for load) */
BOOL vis_paused(void);              /* paused: the music needed the CPU */
int  vis_selected(void);
int  vis_active(void);              /* the one drawn: the selected, or the meters */
BOOL vis_available(int v);          /* the music playing can give what it needs */
int  vis_rows(void);                /* rows the active one wants (0: the meters' own) */
void vis_draw(const struct VisCtx *c, const struct MpStatus *st, BOOL full);
void vis_stop(void);                /* its memory back (a game, quitting) */
int  vis_marker(UBYTE *lev);        /* the playing marker's: VIS_*, lev 0-11 (4 or 2) */
BOOL vis_spectrum(UBYTE *out, int n);  /* n bands, 0-255 (a layout's Now playing) */
void vis_timing(ULONG *frames, ULONG *ms100);  /* spectrum frames, their time (0.1 ms) */
void vis_input(ULONG *peak, ULONG *none, ULONG *top);  /* the spectrum's loudest sample since, frames without sound, its loudest bin's step */
void vis_tables(WORD *sine);        /* vistab.c: the FFT's sine (1024) */
void vis_loud_table(ULONG *t);      /* ...and the 64 loudness steps */
void mp_paula_check(void);          /* once a second: audio DMA left on while stopped */           /* level meters: 4 (Paula's channels), 2 stereo, 1 mono */
const char *mp_stream_name(void);

/* stream.c: internet radio, MP3 over HTTP decoded by mpega.library */
enum { ST_ENDED, ST_CONNECTING, ST_BUFFERING, ST_PLAYING, ST_FAILED };
struct StInfo {
    int state;
    const char *name, *genre;       /* what the station calls itself (icy-name, icy-genre) */
    LONG bitrate, freq, channels, dec_freq, dec_channels;
    ULONG buffer_ms, played_ms, underruns;
    ULONG avg_kbps;                 /* the bitrate on average (3 s on), 0 not yet */
    UBYTE peak_l, peak_r;
    BOOL ahi;                       /* played through AHI, not Paula */
    BOOL mhi;                       /* MP3 decoded and played by an MHI driver */
    BOOL flac;                      /* FLAC, decoded here by flacdec.library */
};
void st_set_buffer(int level);
/* AAC files play (ambaudio.elf on the ZZ9000's ARM: caps.ambaudio) */
void st_can_aac(BOOL on);
void st_can_aac68k(BOOL on);                    /* AAC by the 680x0 (aac68k.c) */
void st_set_emulator(BOOL on);                  /* UAE: its AHI driver allowed */
BOOL st_ahi_mode_ok(char *why, LONG max);       /* AHI's Music unit can play here */
void st_use_ahi(BOOL on);                  /* Settings > Sound: AHI for streams */
BOOL st_secure(void);           /* the stream playing came over HTTPS */
void st_use_https(BOOL on);     /* https: streams played (Settings > Networking > HTTPS, AmiSSL) */
BOOL st_ahi(void);
BOOL st_paula14_wanted(void);       /* Settings > Sound: Paula at 14 bits */
void st_use_mhi(const char *driver);
void st_use_card_mpega(BOOL on);         /* mpega.library is the ZZ9000 SDK's */
void st_use_paula14(BOOL on);            /* Paula at 14 bits, four channels */
void st_mp3_quality(int pref);           /* MPEG audio: 0 by the speed measured, 1 high, 2 medium */
void st_use_own_mpega(BOOL on);          /* MP3 by ambmpega.library, Ambiance's own */
void st_set_stop_url(const char *url);     /* asked before the next stream (Plex: stop) */       /* Settings > Sound: MP3 by MHI ("" mpega) */
BOOL st_mhi(void);      /* 0 short, 1 normal, 2 long: the next stream */
BOOL st_mhi_now(void);  /* the stream playing is decoded by MHI: no samples to see */
UWORD st_pcm(WORD *out, UWORD n, ULONG *rate);  /* the last n played (spectrum), 0 none */
UWORD st_pcm_lr(WORD *lr, UWORD n, ULONG *rate);  /* ...n frames, stereo, at the rate played */
ULONG st_length_ms(void);           /* a track's length as its stream says, 0 not known */
ULONG st_size(void);                /* ...its size in bytes, 0 not known */
BOOL st_start(const char *url, UWORD master, UWORD cpu, BOOL finite, ULONG range_from,
              ULONG skip_ms, char *err, LONG errmax);
void st_stop(void);
struct VProbe;
BOOL st_start_video(const char *path, UWORD master, UWORD cpu, const struct VProbe *v,
                    ULONG range_from, char *err, LONG errmax);  /* MPEG on the ZZ9000 */
struct DvdPlay;
BOOL st_start_dvd(struct DvdPlay *dp, UWORD master, UWORD cpu, const struct VProbe *v, char *err,
                  LONG errmax);   /* a DVD's film (dvdplay.c) */
void st_video_counts(ULONG *shown, ULONG *dropped);
/* A video's playing now, for its information (the "i" key). */
enum { VSD_NONE, VSD_CARD, VSD_CPU_AC3, VSD_MPEGA };   /* who decodes its sound */
struct StVStats {
    ULONG shown, dropped, bskipped, underruns;  /* pictures shown, let go late, B passed over */
    ULONG bytes;                /* the file's (disc's) bytes read so far */
    LONG drift_ms;              /* the last picture's time less the sound's */
    ULONG fifo_ms;              /* its sound decoded ahead */
    ULONG a_hz, out_hz, a_kbps; /* its sound's rate, played at; its bit rate (0: not known) */
    UBYTE a_dec, a_chans, a_lfe;
    BOOL ahi, started;
};
void st_video_stats(struct StVStats *v);
void st_video_show(BOOL shown);     /* its overlay up: pictures shown (else let go unseen) */
/* A video decoded by the CPU: the newest picture taken (FALSE none new),
 * made 24-bit RGB or the overlay's packed YUV (Y0 Cb Y1 Cr); its buffers
 * freed once it is stopped. */
BOOL st_swv_take(ULONG *w, ULONG *h);
/* mpegv.library 2 (PROGDIR:Libs, else LIBS:), which decodes MPEG-1 and
 * MPEG-2 by the CPU: opened by the UI (NULL: not there), let go after each
 * video */
struct Library *st_mpv_open(void);
void st_mpv_close(void);
BOOL st_swv_rgb(UBYTE *dst, ULONG bpr);
struct MpvPicture;
BOOL st_swv_planes(struct MpvPicture *p);  /* its planes */
/* The UI's picture drawn at dst (bpr bytes a row) in a screen's own pixels
 * (cybergraphics' PIXFMT_), scaled to dw x dh: mpegv.library 2.3's
 * MpvToRGBScaled. FALSE: no picture, an older mpegv, a format it does not
 * write. */
BOOL st_swv_draw(UBYTE *dst, ULONG bpr, ULONG pixfmt, ULONG dw, ULONG dh);
/* (pixfmt one st_swv_draw writes, with this mpegv) */
BOOL st_swv_draws(ULONG pixfmt);
BOOL st_swv_yuyv(UBYTE *dst, ULONG bpr);
void st_swv_release(void);
/* the CPU's pictures written straight onto the overlay by the playback
 * process (no copy: TRUE while it shows), and once again on a new one */
void st_video_direct(BOOL on);
void st_video_redraw(void);
/* Half size decoding (mpegv.library 2.6) for the next video by the CPU:
 * never (the default: a picture shown on an overlay or drawn scaled),
 * when behind with every B picture passed over (back again once on time),
 * or always. The AGA screen's alone, which shows it at its whole size. */
#define ST_HALF_NEVER  0
#define ST_HALF_AUTO   1
#define ST_HALF_ALWAYS 2
void st_video_half(int mode);
/* AC3 the card will not decode (Amiberry's emulated card): decoded by the
 * CPU from now on (ac3.library), the card given the video without sound;
 * NULL if the CPU can here, else why not. */
void st_ac3_by_cpu(BOOL on);
BOOL st_ac3_by_cpu_on(void);
const char *st_ac3_cpu_why(void);
void st_pause(BOOL on);
void st_volume(int v);
int st_state(void);
int st_channels(void);
const char *st_error(void);
const char *st_title(void);         /* what plays now (ICY StreamTitle) */
ULONG st_title_seq(void);
BOOL st_wants_next(void);            /* gapless: a list's next track asked for */
BOOL st_give_next(const char *url); /*   ...its address, NULL none */
ULONG st_track_seq(void);           /*   bumped as the next one is heard */
void st_info(struct StInfo *i);
ULONG st_avg_kbps(void);              /* mixed modules only */

/* Modules mixed by modplug.library, streamed to Paula (mixplay.c). */
BOOL mx_available(void);
BOOL mx_load(const char *path, UBYTE *mod, ULONG len, char *err, LONG errmax);  /* mod taken */
BOOL mx_start(UWORD master, char *err, LONG errmax);
void mx_stop(void);
void mx_pause(BOOL on);
BOOL mx_output(void (*between)(void), char *err, LONG errmax);    /* on through the output Settings says now */
void mx_volume(int v);
BOOL mx_ended(void);
void mx_seek_ms(ULONG ms);
BOOL mx_step(int d);
BOOL mx_can_step(void);
void mx_rewind(void);
void mx_status(struct MpStatus *s, UBYTE *lev_l, UBYTE *lev_r);
UWORD mx_pcm(WORD *out, UWORD n, ULONG *rate);  /* the last n played (spectrum), 0 none */
UWORD mx_pcm_lr(WORD *lr, UWORD n, ULONG *rate);
UWORD mp_pcm_lr(WORD *lr, UWORD n, ULONG *rate);  /* the mixer's or a stream's, stereo; 0 none */
UWORD vis_pcm_lr(WORD *lr, UWORD n, ULONG *rate); /* ...or Paula's voices mixed (vis.c) */
BOOL mx_loaded(void);
void mx_unload(void);
const char *mx_title(void);
const char *mx_kind(void);
int mx_names(void);
const char *mx_name(int i);
void mx_close_library(void);
void mp_tick_count(UWORD c);            /* eagle.c: the timer, in CIA counts */
void mp_tick_run(BOOL on);

/* EaglePlayer and DeliTracker players, hosted (eagle.c, eaglehost.s). */
struct EpInfo {
    const char *player, *song, *author;
    WORD sub, subs;             /* 1..subs */
    WORD sub_raw, sub_min, sub_max;
    WORD pos, poslen, row;      /* -1: not known */
};
LONG ep_players(void);
BOOL ep_installed(void);
BOOL ep_load(const char *path, UBYTE *mod, ULONG len, BOOL quick, char *err,
             LONG errmax);  /* mod: AllocVec, taken; quick: only players named like it */
BOOL ep_start(UWORD *count);    /* TRUE: Ambiance's timer calls ep_tick, every *count */
void ep_tick(void);
void ep_stop(void);
void ep_pause(BOOL on);
void ep_unload(void);
BOOL ep_loaded(void);
BOOL ep_own_timer(void);
int ep_note_channels(void);
void ep_note_log(void);
void ep_ff_tick(void);                 /* a tick run silently (a seek) */               /* its first notes, logged once */          /* a note player's channels, 0 not one */
/* A note player's ticks for the 5-8 channel mixer (modplay.c): a slot to
 * fill (NULL: the queue is full), then queued. */
struct PmTick;
BOOL mp_mixing(void);
struct PmTick *mp_mix_slot(void);
void mp_mix_push(void);
BOOL ep_song_ended(void);
void ep_set_volume(int v);
BOOL ep_step_position(int d);
BOOL ep_can_step(int d);
BOOL ep_subsong(int n);
void ep_info(struct EpInfo *in);
/* A Paula voice as an EaglePlayer player last set it (its UPS, or its
 * PokeAdr/PokeLen/PokePer), for the spectrum: a note started (trig) at
 * adr, len words, then its loop. */
struct EpVoice {
    const BYTE *adr, *loop;
    ULONG len;                      /* words (a mixed note player's: past 65535) */
    UWORD replen, per;
    UBYTE vol;
};
/* hit, vol: the meters'; v (or NULL): where the voices are, trig the ones
 * whose notes started since the last call. FALSE: the player says nothing
 * of where its samples are (no UPS, no PokeAdr). */
BOOL ep_levels(UBYTE *hit, UBYTE *vol, struct EpVoice *v, UBYTE *trig);

/* ---------------------------------------------------------------- loader */
/* Work for the loader process (loader.c): a fact sheet and screenshot, a
 * picture, a folder of pictures (its first picture) or an AGS folder's
 * entries, read off the UI's back. The UI owns the job; it comes back marked done. */
#define LJ_FACTS 24
enum { LJ_ENTRY = 1, LJ_PICTURE, LJ_PICFOLDER, LJ_SHOT, LJ_FOLDER, LJ_PICDIR, LJ_WRITE, LJ_SONG,
       LJ_QUIT, LJ_ANIMCOUNT };    /* LJ_ANIMCOUNT: an ANIM's frames counted, into info */              /* LJ_SONG: a music file's (or folder's) details, picture in first */
enum { SHOT_AGS = 1, SHOT_FILE, SHOT_FOLDER, SHOT_SONG };  /* LJ_SHOT: path is an entry base, a
                                 * picture, a folder, a music file or folder (its picture) */
struct LJob {
    struct Message msg;
    UBYTE type;
    volatile UBYTE cancel;      /* not wanted any more: skip it if not started */
    UBYTE remap;                /* decode remapped into scr (true-colour screens) */
    UBYTE want_pic;             /* decode the picture too */
    UBYTE mode;                 /* LJ_SHOT: SHOT_* */
    volatile UBYTE busy, done;
    UBYTE ran;                  /* the loader did it (not skipped) */
    UBYTE orphan;               /* nobody waits for it: freed when back (ldr_orphan) */
    UBYTE spent;                /* its picture was handed to the screen: read again to reuse */
    ULONG stamp;                /* last used (the UI's cache order) */
    struct Screen *scr;
    char path[300];             /* entry base, picture or folder */
    /* results */
    APTR obj;                   /* the decoded picture (gfx_picture_obj), or NULL */
    UWORD tw, th, maxcol;       /* LJ_SHOT on a colour-table screen: made into a */
    UBYTE tall, viewfit;        /*   thumbnail for a tw x th box (pic_fit; viewfit:
                                 *   the viewer's screen, view_fit, and only if it
                                 *   has more colours than maxcol + 1), */
    struct Thumb *thumb;        /*   obj then NULL */
    ULONG ms_decode, ms_thumb;  /* how long each took */
    ULONG ms_parts[4];          /* ...the thumbnail's: reading, counting, choosing, mapping */
    UBYTE own;                  /* read by ilbm.c, not a datatype */
    UBYTE vw, vw_true;          /* the viewer's (read ahead): its own readers first
                                 * (view_own_read), for a vw_w x vw_h screen, true colour */
    UWORD vw_w, vw_h;
    UBYTE urgent;               /* the UI waits for it: run above the read-ahead */
    ULONG t_sent, t_begun;      /* when it was sent, when the loader began it */
    BOOL remapped;
    struct PicInfo info;
    LONG nlines;                /* LJ_ENTRY: the fact sheet (np: 1 if it has a screenshot) */
    char lines[LJ_FACTS][96];
    char *text;                 /* LJ_SONG: after the lines, a review or biography (.nfo),
                                 * paragraphs a line each; AllocVec'd, freed with the job */
    LONG size, days;            /* LJ_PICTURE: file size, date (DateStamp days) */
    LONG np, nd;                /* LJ_PICFOLDER: pictures, folders; its first picture */
    char first[300];
    UBYTE adult;                /* LJ_FOLDER: an AGS folder's entries, sorted, into
                                 * list (LJ_PICDIR: a Pictures folder's, pics.c) */
    struct ItemList list;       /* list (its pool then the caller's); np: count, -1 */
    char cache[300];            /*   from the index cache when cache[0] (off, len), */
    ULONG off, len;             /*   else from the folder, and its date: */
    struct DateStamp date;
    APTR buf;                   /* LJ_WRITE: len bytes into the file path */
};
BOOL ldr_start(void);
void ldr_stop(void);            /* no job may be out */
void ldr_submit(struct LJob *j);
void ldr_submit_first(struct LJob *j);  /* ahead of the queue (or moved there) */
struct LJob *ldr_collect(void); /* one that came back (now done), or NULL */
void ldr_wait(struct LJob *j);  /* until j is back */
void ldr_orphan(struct LJob *j);    /* give it up: freed (results and all) when back */
ULONG ldr_sigmask(void);        /* signalled when one comes back */
LONG ldr_out(void);             /* jobs out now */
void pic_dispose(APTR obj);
/* System Information: which datatype reads each picture format (a line each). */
void pic_datatypes(void (*out)(void *ctx, const char *line), void *ctx);
BOOL pic_on_card(const char *fmt);     /* "JPEG", "PNG": read by the ZZ9000's datatype */

/* ---------------------------------------------------------------- textbox */
struct TextBox {
    BOOL  open, first_white, dragging, drawn;
    BOOL  focused;              /* the keyboard scrolls it: thumb shown brighter */
    BOOL  jump;                 /* scrolls go straight there, no glide (tb_open) */
    WORD  x, y, w, h;           /* text area on screen */
    WORD  bar_x, bar_w;         /* scroll bar column; bar_w 0 when all text fits */
    WORD  line_h, drag_off;
    UBYTE mask;                 /* bitplanes the copy touches */
    LONG  content_h;            /* pixels of text */
    LONG  pos, target;          /* scroll offset in pixels, now and heading to */
    LONG  drawn_pos, thumb_y, thumb_h;
    const struct ItemList *lines;
    struct BitMap *bm;          /* pre-rendered text, 3 planes (all with a picture) */
    struct BitMap *pic;         /* a picture under the text (the caller's; set it
                                 * before tb_open), like the screen's, pic_w x pic_h */
    WORD  pic_w, pic_h, pic_y;  /* pic_y: its top in the content (tb_open) */
    WORD  pic_a, pic_z;         /* the screen rows it covers now (pic_a > pic_z: none) */
};

BOOL tb_open(struct Gfx *g, struct TextBox *tb, WORD x, WORD y, WORD w, WORD h,
             const struct ItemList *lines, BOOL first_white);
void tb_close(struct TextBox *tb);
void tb_draw(struct Gfx *g, struct TextBox *tb);
BOOL tb_animating(const struct TextBox *tb);
void tb_scroll_by(struct TextBox *tb, LONG dpx);
void tb_scroll_frac(struct TextBox *tb, ULONG frac);  /* 65536ths of the way down */
LONG tb_remaining(const struct TextBox *tb, LONG dir);
void tb_step(struct Gfx *g, struct TextBox *tb);
BOOL tb_mouse_down(struct TextBox *tb, WORD mx, WORD my);
void tb_mouse_move(struct TextBox *tb, WORD my);
void tb_mouse_up(struct TextBox *tb);
void tb_refresh_bar(struct Gfx *g, struct TextBox *tb);

/* ---------------------------------------------------------------- art */
extern const UBYTE logo_lo[];
extern const UWORD logo_lo_w, logo_lo_h;
extern const UBYTE plex_lo[];          /* Plex's logo in pens (255: none), for Credits */
extern const UWORD plex_lo_w, plex_lo_h;
extern const UBYTE plex_hi[];          /* ...as coverage (ink << 4 | yellow), for the layouts */
extern const UWORD plex_hi_w, plex_hi_h;
extern const UBYTE jf_hi[];            /* "Jellyfin" (not its logo) as coverage 0-255 */
extern const UWORD jf_hi_w, jf_hi_h;
extern UBYTE lv_mark_kind;             /* the text page's mark: 1 Plex's, 2 Jellyfin's */
extern const UWORD icons16[][16];   /* menu icons, hand-drawn */
extern const UWORD marks16[][11];   /* list row markers (MARK_ARROW..) */
#define MARK_SIZE 11                /* marker icons are 11 x 11 design pixels */
extern ULONG ui_palette32[];
ULONG gfx_ui_rgb(UBYTE pen);                          /* a UI colour's 0xRRGGBB */
ULONG gfx_mix_rgb(ULONG a, ULONG b, LONG num, LONG den);  /* num/den of the way from a to b */
BOOL gfx_rgb_ok(const struct Gfx *g);                 /* gfx_fill_rgb can draw here */
BOOL gfx_fill_rgb(struct Gfx *g, WORD x0, WORD y0, WORD x1, WORD y1, ULONG rgb);  /* a card's screen: any colour */        /* the colours in use (a scheme's: ui_scheme_apply) */
enum { UI_MIDNIGHT, UI_GRAPHITE, UI_WB13, UI_EMERALD, UI_AMETHYST, UI_SCHEMES };
extern const char *const ui_scheme_names[UI_SCHEMES];   /* (N_: translated where shown) */
extern const char *const ui_scheme_keys[UI_SCHEMES];    /* Ambiance/Colours' values */
extern int ui_scheme;
void ui_scheme_apply(int k);        /* its colours into ui_palette32 (before a screen opens) */
enum { ICON_GAMES, ICON_MODS, ICON_DEMOS, ICON_VIDEOS, ICON_PICTURES, ICON_MUSIC,
       ICON_RADIO, ICON_SETTINGS, ICON_ABOUT, ICON_COUNT };

/* ---------------------------------------------------------------- log */
void amb_log_open(BOOL force);     /* force, or PROGDIR:Ambiance.debug exists */
const char *amb_log_path(void);    /* where it is going, or NULL when off */

/* ---------------------------------------------------------------- debug */
BOOL  dbg_cpu_start(void);
void  dbg_cpu_stop(void);
BOOL  dbg_tasks_report(char *out, LONG max, LONG *busy);  /* the tasks' shares since (Debug's log) */
LONG  dbg_cpu_sample(void);         /* 0..100 once a second, -1 at first */
void  dbg_set_timer(struct Device *timer);
LONG st_busy_sample(void);         /* stream.c: the playback process, % busy (debug) */
ULONG time_ms(void);                /* E-clock milliseconds, 0 without a timer */
ULONG time_ticks(ULONG *hz);        /* E-clock ticks (their rate at *hz): measuring */
void  dbg_sleep_begin(void);        /* around every Wait / WaitTOF */
void  dbg_sleep_end(void);
LONG  dbg_app_sample(void);         /* Ambiance's own CPU share, 0..100, -1 at first */
void  dbg_mem_baseline(void);
void  dbg_mem_report(void);     /* (quitting: what is not back, logged) */
ULONG dbg_mem_used(ULONG *chip);
void amb_log(const char *what, const char *detail);
const char *fmt_khz(ULONG hz, char *out);    /* "44.1kHz" (out: 16 bytes) */
void amb_log_close(void);

/* ---------------------------------------------------------------- index */
/* The index cache of long lists (index.c). */
struct IdxLetter {
    struct DateStamp date;      /* its folder's date when it was read */
    LONG  count;
    ULONG off, len;             /* its block in the file; len 0: only the count */
    char  name[56];             /* its folder's name */
};
struct Idx { LONG n; struct IdxLetter *l; };
struct IdxOut { UBYTE *buf; LONG len, cap, n; };
void idx_name(const char *menu, BOOL adult, char *out, LONG max);   /* its file */
BOOL idx_date(const char *dir, struct DateStamp *ds);
BOOL idx_load(const char *file, struct Idx *ix);    /* the table only */
void idx_free(struct Idx *ix);
LONG idx_read_block(const char *file, ULONG off, ULONG len, const char *dir,
                    struct ItemList *out);          /* a letter's entries; -1 on error */
BOOL idx_begin(struct IdxOut *o, LONG letters);
BOOL idx_letter(struct IdxOut *o, LONG k, const struct DateStamp *date, const char *name,
                LONG count, const struct Item *items, const UBYTE *block, ULONG blen);
void idx_abandon(struct IdxOut *o);
BOOL idx_save(const char *file, const UBYTE *buf, LONG len);
UBYTE *idx_block(const char *file, ULONG off, ULONG len);  /* FreeVec it */

/* ---------------------------------------------------------------- dirscan */
/* Every entry of dir, a buffer full per file-system call (ExAll); fn is
 * given each name and whether it is a folder. -1 if dir cannot be read. */
typedef void (*DirFn)(void *ctx, const char *name, BOOL isdir);
LONG dir_scan(const char *dir, DirFn fn, void *ctx);

/* beets.c: a beets music library in MUSIC: as Music pages ("beets:...") */
BOOL beets_there(void);                 /* MUSIC:musiclibrary.db (or library.db) */
BOOL beets_page(const char *path);      /* a "beets:" page's path */
LONG beets_read(const char *path, struct ItemList *out);    /* -1: beets_error() */
const char *beets_error(void);
void beets_forget(void);
extern void (*dir_tick)(void);  /* called as entries come, in dir_tick_task only */
extern struct Task *dir_tick_task;

/* ---------------------------------------------------------------- util */
int  amb_stricmp(const char *a, const char *b);
int  amb_strnicmp(const char *a, const char *b, LONG n);

/* ---------------------------------------------------------------- HTTPS
 * tls.c: TLS by AmiSSL 6 or 5, opened by each process that uses it, for itself
 * (with its own bsdsocket.library); calls on a non-blocking socket say
 * when they would wait. */
struct TlsLib {
    struct Library *master, *ssl, *ext;
    struct Library *sock;       /* the process's bsdsocket.library (the bytes moved here) */
    APTR ctx;                   /* NULL: not open */
    BOOL tried;
    BYTE certs;                 /* root certificates: 0 not loaded yet, 1 in, -1 none */
    UBYTE v;                    /* the AmiSSL opened: 6 or 5 (0: none) */
    LONG err;                   /* the socket calls' errno: the stack's and AmiSSL's both */
    char ver[44];               /* OpenSSL's version, for the log */
    char why[128];              /* the last failure */
};
#define TLS_WANT_READ  (-2)
#define TLS_WANT_WRITE (-3)
BOOL tls_open(struct TlsLib *t, struct Library *socketbase);   /* FALSE: no AmiSSL (t->why) */
void tls_set_certs(const char *path);   /* the root certificates' file (main: PROGDIR:Certs) */
void tls_close(struct TlsLib *t);
APTR tls_new(struct TlsLib *t, LONG sock, const char *host, BOOL verify);
int  tls_handshake(struct TlsLib *t, APTR c);  /* 1 done, TLS_WANT_*, -1 failed */
LONG tls_read(struct TlsLib *t, APTR c, APTR buf, LONG n);     /* > 0, 0 closed, TLS_WANT_*, -1 */
LONG tls_write(struct TlsLib *t, APTR c, const void *buf, LONG n);
LONG tls_pending(struct TlsLib *t, APTR c);     /* bytes read already, to be had at once */
void tls_free(struct TlsLib *t, APTR c);

/* ---------------------------------------------------------------- network
 * net.c: a process of its own does HTTP requests (bsdsocket.library);
 * the UI sends a job and collects it when its signal comes. */
struct NetJob {
    struct Message msg;
    volatile UBYTE cancel;      /* given up: it stops at its next wait */
    UBYTE busy, done, quit, orphan;
    UBYTE gdm;                  /* not a request: Plex servers looked for on the network */
    UBYTE tls;                  /* HTTPS (port 0: 443), AmiSSL's certificate check */
    UBYTE post;                 /* POST, with no body (or send's), rather than GET; 2 DELETE */
    const char *send;           /* a POST's body (JSON), the caller's while the job is out */
    UBYTE jf;                   /* a Jellyfin job of the UI's own (JFJ_*): not a list */
    UBYTE jfdisc;               /* not a request: Jellyfin servers looked for on the network */
    UBYTE wait_s;               /* seconds without a byte before giving up (0: 20) */
    ULONG upto;                 /* not 0: read only so many bytes (headers and all) and
                                 * stop there, a success (a stream's start, probed) */
    ULONG t_sub, t_start;       /* time_ms when sent, and when the process began it (log) */
    char extra[320];            /* more request headers ("Name: value\r\n" each) */
    UWORD port;                 /* 0: 80 */
    char host[80];              /* "" the radio-browser.info API (found by DNS) */
    char path[400];
    ULONG seq;                  /* the UI's, to know whose answer it is */
    /* results */
    LONG status;                /* HTTP status (200), 0 none */
    char err[96];               /* why not, "" if fine */
    UBYTE *body;                /* AllocVec'd, 0-terminated, len bytes; NULL on error */
    ULONG len, ms;
    char server[64];            /* the server that answered */
    /* a Plex list (parse set): read into list in the network process, so
     * the UI goes on (its spinner turning) meanwhile; radio_done takes it */
    UBYTE parse, parsed;
    char pkey[300];             /* the key it was asked by */
    struct ItemList list;
    LONG n, total;              /* entries read (-1 not Plex's XML), the server's total */
    LONG start;                 /* a long list's later part: from this entry (0 its first) */
    ULONG ms_read;
    /* a download (file set): a 200's body written to that file as it comes,
     * not kept (body then holds the headers alone, len 0); any size */
    char file[160];
    volatile ULONG got, size;   /* bytes written so far; Content-Length (0 not given) */
};
BOOL net_start(void);
void net_stop(void);            /* waits for jobs out (cancel them first) */
void net_submit(struct NetJob *j);
struct NetJob *net_collect(void);
BOOL net_wait(struct NetJob *j, ULONG timeout_ms);
void net_cancel(struct NetJob *j);
/* The network interfaces (Settings > Networking): the stack's own list
 * (Roadshow's interface API, else SIOCGIFCONF), without loopback. */
struct NetIf {
    char  name[20];
    char  dev[40];              /* its SANA-II device (Roadshow), "" not known */
    LONG  unit;
    ULONG ip;                   /* 0: no address yet */
    BOOL  up;
};
int net_interfaces(struct NetIf *out, int max, const char *toward, ULONG *in_use);
                                /* -1: the stack lists none; in_use: the address used
                                 * toward that host (a UDP connect: nothing is sent) */
struct NetMirror { char name[64]; ULONG addr; LONG ms; };
int net_radio_mirrors(struct NetMirror *out, int max);  /* -1: not found (DNS) */
void net_radio_server(const char *name);    /* the station-list server asked first; "" any */
void net_bind_to(ULONG ip);     /* connections from this address; 0 the stack's choice */
void net_use_https(BOOL on);    /* Settings > Networking > HTTPS (with AmiSSL): https: followed */
/* Proxies (UpdateKit's uk_proxy.c): ENV:https_proxy, http_proxy, all_proxy
 * and no_proxy as curl reads them; local addresses never through one.
 * net_proxy_for: TRUE the proxy for a request to host (px), logged for who */
struct UkProxy;
BOOL net_proxy_for(BOOL tls, const char *host, struct UkProxy *px, const char *who);
BOOL net_proxied(BOOL tls, const char *host);
ULONG net_sigmask(void);

/* radio.c: radio-browser.info's lists into pages */
#define RADIO_TAGS      "#tags"
#define RADIO_COUNTRIES "#countries"
void radio_request(const char *query, BOOL https, char *out, LONG max);
void radio_set_max_kbps(UWORD kbps);    /* the highest bitrate listed; 0 any */
void radio_set_home(const char *iso);   /* this Amiga's country, first in Countries */
LONG radio_fill(const char *query, UBYTE *body, ULONG len, struct ItemList *l, BOOL https,
                LONG *skipped);
char *radio_field(const struct Item *it, int i, char *out, LONG max);

/* plex.c: a Plex Media Server's music */
struct PlexConf {
    char host[64];              /* "" none chosen */
    UWORD port;
    char name[64], token[64], cid[40];
    char account[64], user[64]; /* plex.tv: the account's token, its name ("" not signed in) */
    BOOL convert;               /* every track converted for this Amiga by the server */
    BOOL on;                    /* Settings > Plex */
    UWORD cpu;                  /* caps.cpu (plex_load) */
    BOOL flac;                  /* flacdec.library installed: FLAC plays as stored too */
    BOOL aac;                   /* the ZZ9000's ARM decodes AAC (caps.ambaudio): as stored too */
    BOOL mhi;                   /* MP3 by an MHI driver: no decoding here, any quality */
    BOOL mp3_card;              /* MP3 by the ZZ9000 SDK's mpega.library: on the card, any quality */
    BOOL jpeg_card;             /* JPEG read by the ZZ9000's datatype: covers and photos as JPEG */
    char library[16];           /* the music library used ("" not known yet) */
    UWORD libraries;            /*   of how many on the server */
};
extern struct PlexConf plex;

/* jellyfin.c: a Jellyfin server (its keys begin with '~': plex.c hands
 * them there; the rows are Plex's kinds, with Plex's fields) */
struct JfConf {
    BOOL on;                    /* Settings > Networking > Jellyfin */
    char host[64];              /* "" none chosen */
    UWORD port;
    char name[64], sid[40];     /* the server's name and id */
    char user[64], uid[40];     /* signed in as ("" not) */
    char token[80], dev[40];    /* the sign-in's token; this Amiga's device id */
    UBYTE vsize;                /* films: 0 by the decoder, 1 small (CPU), 2 large (ZZ9000) */
};
enum { JFJ_SIGNIN = 1, JFJ_SIGNOUT, JFJ_FIND, JFJ_INFO, JFJ_VIDEO, JFJ_STREAMS };
extern struct JfConf jf;
void jf_load(void);
void jf_set_on(BOOL on);
void jf_set_server(const char *address, const char *name, const char *sid);
void jf_signed_in(const char *user, const char *uid, const char *token);
void jf_set_vsize(int v);
BOOL jf_ready(void);            /* on, a server, signed in */
static inline BOOL jf_key(const char *k) { return k && k[0] == '~'; }
void jf_headers(char *out, LONG max);
const char *jf_cpu_name(void);
void jf_request(const char *key, LONG start, char *out, LONG max);
void jf_job(struct NetJob *j, const char *key, LONG start);
void jf_menu(const char *key, struct ItemList *l);
BOOL jf_is_menu(const char *key);
LONG jf_fill(const char *key, UBYTE *body, ULONG len, struct ItemList *l, LONG *total);
void jf_track_url(const struct Item *it, BOOL convert, int tier, ULONG from_ms, char *out, LONG max);
int jf_film_plan(BOOL zz, int tier, int *top, int *bottom);
void jf_film_keep(BOOL zz, int tier, int level);
void jf_level_text(int level, BOOL zz, char *out);
ULONG jf_level_area(int level);
void jf_level_dims(int level, UWORD *w, UWORD *h);
void jf_level_sound(int level, ULONG *hz, UBYTE *chans);
void jf_video_url(const char *key, int level, BOOL zz, int audio, ULONG from_ms, char *out, LONG max);
void jf_streams_request(const char *key, char *out, LONG max);
int jf_pick_audio(char *body, ULONG len, char *why, LONG max, int *list, char (*titles)[48], int *n);
int jf_sound_kept(const char *key, const int *list, int n);
void jf_sound_keep(const char *key, int index);
void jf_video_seek(char *out, LONG max);
void jf_stop_request(const char *session, char *out, LONG max);
void jf_art_request(const char *thumb, WORD w, WORD h, char *req, LONG max);
void jf_signin_job(struct NetJob *j, const char *user, const char *password, char *body, LONG max);
BOOL jf_signin_came(struct NetJob *j, const char *user, char *why, LONG max);
void jf_signout_job(struct NetJob *j);
/* plex.c, for either server: a list job for key (host, port, path,
 * headers), and whether key's server is known */
void plex_job(struct NetJob *j, const char *key, LONG start);
BOOL plex_server_for(const char *key);
const char *plex_server_name(const char *key);
void plex_load(UWORD cpu);
void plex_set_server(const char *host, UWORD port, const char *name);
void plex_request(const char *key, char *out, LONG max);
void plex_request_from(const char *key, LONG start, char *out, LONG max);
void plex_track_url(const struct Item *it, UWORD cpu, ULONG from_ms, char *out, LONG max);
ULONG plex_track_byte(const struct Item *it, ULONG from_ms);
BOOL plex_converts(const struct Item *it);
void plex_set_convert(BOOL on);
void plex_set_on(BOOL on);
void plex_set_library(const char *key, UWORD count);
const char *plex_photo_libs(void);
void plex_set_photo_libs(const char *v);
BOOL plex_photo_sections(const char *key);
int plex_tier(void);
UWORD plex_decoder_cpu(void);
void plex_section_menu(const char *sec, struct ItemList *l);
BOOL plex_summary(UBYTE *body, ULONG len, char *out, LONG max);  /* an item's own answer */
LONG plex_fill(const char *key, UBYTE *body, ULONG len, struct ItemList *l, LONG *total);
LONG plex_fill_servers(UBYTE *body, ULONG len, struct ItemList *l);
const char *plex_why(const struct Item *it);
/* plex.tv (HTTPS): signing in by a code entered at plex.tv/link */
#define PLEX_TV "plex.tv"
void plex_tv_headers(char *out, LONG max, BOOL token);  /* who asks (and the account's token) */
void plex_set_account(const char *token, const char *user);    /* "" signed out */
void plex_set_token(const char *token);     /* the chosen server's */
/* plex_tv_value, plex_resource_lines: plexxml.h */
ULONG plex_stream_rate(UBYTE *body, ULONG len);
BOOL plex_art(const char *thumb, WORD w, WORD h, char *req, LONG rmax, char *file, LONG fmax);
void plex_art_file(const char *thumb, WORD w, WORD h, char *file);  /* its file alone */
BOOL plex_art_save(const char *file, const UBYTE *body, ULONG len);
void plex_art_forget(void);          /* quitting: RAM:Ambiance-art emptied */
void amb_strlcpy(char *d, const char *s, LONG n);
void amb_strlcat(char *d, const char *s, LONG n);

/* Small helpers, one copy each (util.c): */
BOOL amb_ends_with(const char *s, const char *ext);            /* case aside */
BOOL amb_contains_nocase(const char *hay, const char *needle);  /* Latin-1 case aside */
LONG amb_num(const char *s);           /* the digits at s (0: none, or s NULL) */
void amb_join_path(char *out, LONG max, const char *dir, const char *name);  /* dir/name, dir: */
BOOL amb_exists(const char *path);     /* a file or drawer there (no requester asked) */
void amb_time_text(char *out, ULONG ms);   /* "m:ss" */
/* the ZZ9000, one task at a time (util.c): around each call that reaches it */
void amb_card_init(void);
void amb_card_lock(void);
void amb_card_unlock(void);
/* One of Ambiance's own libraries, from its Libs (else LIBS:): an older
 * copy left in memory, unused, put out first; logged (ownlib.c) */
struct Library *amb_open_own_lib(const char *name, ULONG version);
void amb_close_own_lib(struct Library **base);     /* closed, and out of memory if unused */
void amb_flush_own_lib(const char *name);  /* out of memory now, if unused (at quitting) */
/* Numbers stored a byte at a time, big-endian (IFF, MP3, the index) or
 * little (WAV): read wherever they lie (no alignment). */
static inline ULONG amb_be32(const UBYTE *p)
{
    return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) | ((ULONG)p[2] << 8) | p[3];
}
static inline UWORD amb_be16(const UBYTE *p)
{
    return (UWORD)((p[0] << 8) | p[1]);
}
static inline ULONG amb_le32(const UBYTE *p)
{
    return ((ULONG)p[3] << 24) | ((ULONG)p[2] << 16) | ((ULONG)p[1] << 8) | p[0];
}
static inline UWORD amb_le16(const UBYTE *p)
{
    return (UWORD)((p[1] << 8) | p[0]);
}

#endif
