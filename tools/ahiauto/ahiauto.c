/* AHIAuto: AHI's output set for the machine it boots on, so one disk image
 * plays sound on a ZZ9000 with its AX module, in UAE (Amiberry, WinUAE,
 * FS-UAE) and on a plain Amiga. For S:User-Startup, before anything opens
 * AHI:
 *
 *   C:AHIAuto QUIET
 *
 * What it finds, first that fits:
 *   1. a ZZ9000 whose AX module is fitted (the board's AX strap, read as
 *      the ZZ9000 SDK's own board probe reads it) and zz9000ax.audio
 *      installed: the AX's "16 bit Stereo++" mode, 48000 Hz;
 *   2. UAE (its boards, manufacturer 2011, or uaehf.device) and
 *      uae.audio installed: UAE's "Stereo++" mode, 44100 Hz;
 *   3. otherwise Paula: "14 bit stereo++" on a 68020 or better, "8 bit
 *      stereo++" below, 22050 Hz.
 *
 * Which units change: a unit (the Music unit and units 0-3) whose mode is
 * Paula's, UAE's or the AX's but not this machine's, or a mode AHI does
 * not have, is set to this machine's; a unit already on this machine's
 * driver keeps the mode chosen for it (8-bit or 14-bit, say), and a unit
 * on another driver (a sound card's, Filesave) is left alone. FORCE sets
 * them all. A unit that changes keeps its frequency where the new mode
 * plays it; the Music unit takes the default above (FREQ to choose).
 *
 * ENV:Sys/ahi.prefs is written (ENVARC: is read when ENV: has none), only
 * if something changed; SAVE also writes ENVARC:Sys/ahi.prefs, whenever it
 * differs (ENV: may already be right from an earlier run). TEST shows
 * what would change and writes nothing. MODE picks the mode by part of its
 * name, among the chosen driver's ("MODE=HiFi 14 bit"). It never opens
 * audio, so a driver whose hardware is missing cannot hang it.
 *
 * Kickstart 3.0+, AHI 4. MIT, (c) 2026 Brian King. */
#include <exec/types.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <libraries/configvars.h>
#include <devices/ahi.h>
#include <dos/dos.h>
#include <dos/rdargs.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/expansion.h>
#include <proto/ahi.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

#include "prefsedit.h"

static const char ver[] __attribute__((used)) = "$VER: AHIAuto 1.2 (30.12.2026)";

struct Library *AHIBase;
struct ExpansionBase *ExpansionBase;
extern struct ExecBase *SysBase;

#define ZZ_MANUFACTURER 0x6d6e      /* the ZZ9000 SDK's abi.h */
#define ZZ_PRODUCT_Z2   3
#define ZZ_PRODUCT_Z3   4
#define ZZ_REG_MAGIC    0x0100      /* reads 0x5a39 where the SDK's firmware runs */
#define ZZ_MAGIC        0x5a39
#define ZZ_REG_AUDIO    0x00f4      /* REG_ZZ_AUDIO_CONFIG: bit 0, the AX strap */
#define ZZ_AX_STRAP     0x0001
#define UAE_MANUFACTURER 2011

enum { T_AX, T_UAE, T_PAULA };
static const char *const t_driver[] = { "zz9000ax", "uae", "paula" };
static const char *const t_what[] = { "a ZZ9000 with its AX module", "UAE", "an Amiga for Paula" };

static BOOL quiet;

static void out_(BOOL always, const char *fmt, va_list ap)
{
    char line[256];
    if (quiet && !always)
        return;
    vsnprintf(line, sizeof(line), fmt, ap);
    PutStr((CONST_STRPTR)line);
}

static void say(const char *fmt, ...)       /* not with QUIET */
{
    va_list ap;
    va_start(ap, fmt);
    out_(FALSE, fmt, ap);
    va_end(ap);
}

static void complain(const char *fmt, ...)  /* always */
{
    va_list ap;
    va_start(ap, fmt);
    out_(TRUE, fmt, ap);
    va_end(ap);
}

static int lc(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int same_n(const char *a, const char *b, LONG n)   /* 0: the same, case ignored */
{
    for (; n > 0; n--, a++, b++) {
        if (lc((unsigned char)*a) != lc((unsigned char)*b))
            return 1;
        if (!*a)
            return 0;
    }
    return 0;
}

static int same(const char *a, const char *b)
{
    return same_n(a, b, 0x7fffffff);
}

/* 0: no ZZ9000; 1: one without an AX; 2: one with its AX */
static int zz_ax(void)
{
    static const UWORD prods[] = { ZZ_PRODUCT_Z3, ZZ_PRODUCT_Z2 };
    struct ConfigDev *cd;
    int i, found = 0;
    for (i = 0; i < 2 && found < 2; i++)
        for (cd = NULL; (cd = FindConfigDev(cd, ZZ_MANUFACTURER, prods[i])) != NULL; ) {
            volatile UBYTE *base = (volatile UBYTE *)cd->cd_BoardAddr;
            if ((cd->cd_Flags & CDF_SHUTUP) || !base || cd->cd_BoardSize < 0x200)
                continue;
            if (*(volatile UWORD *)(base + ZZ_REG_MAGIC) != ZZ_MAGIC)
                continue;           /* firmware without the SDK: the strap is not known */
            found = 1;
            if (*(volatile UWORD *)(base + ZZ_REG_AUDIO) & ZZ_AX_STRAP) {
                found = 2;
                break;
            }
        }
    return found;
}

static BOOL uae(void)
{
    BOOL r = FindConfigDev(NULL, UAE_MANUFACTURER, -1) != NULL;
    if (!r) {
        Forbid();
        r = FindName(&SysBase->DeviceList, (CONST_STRPTR)"uaehf.device") != NULL;
        Permit();
    }
    return r;
}

static void mode_info(ULONG id, char *name, LONG nmax, char *drv, LONG dmax)
{
    name[0] = drv[0] = 0;
    if (id == AHI_INVALID_ID)
        return;
    AHI_GetAudioAttrs(id, NULL, AHIDB_BufferLen, nmax, AHIDB_Name, (ULONG)name, TAG_DONE);
    AHI_GetAudioAttrs(id, NULL, AHIDB_BufferLen, dmax, AHIDB_Driver, (ULONG)drv, TAG_DONE);
}

static BOOL has_text(const char *s, const char *part)
{
    LONG n = (LONG)strlen(part);
    for (; *s; s++)
        if (!same_n(s, part, n))
            return TRUE;
    return FALSE;
}

/* The driver's mode whose name ends with want (or holds pick, if given):
 * else its first; AHI_INVALID_ID if the driver has none */
static ULONG find_mode(const char *driver, const char *want, const char *pick)
{
    ULONG id, first = AHI_INVALID_ID;
    char name[80], drv[40];
    for (id = AHI_NextAudioID(AHI_INVALID_ID); id != AHI_INVALID_ID; id = AHI_NextAudioID(id)) {
        LONG n, w;
        mode_info(id, name, sizeof(name), drv, sizeof(drv));
        if (same(drv, driver))
            continue;
        if (first == AHI_INVALID_ID)
            first = id;
        if (pick) {
            if (has_text(name, pick))
                return id;
            continue;
        }
        n = (LONG)strlen(name);
        w = (LONG)strlen(want);
        if (n >= w && !same(name + n - w, want))
            return id;
    }
    return pick ? AHI_INVALID_ID : first;
}

static ULONG clamp_freq(ULONG id, ULONG f)
{
    ULONG lo = 0, hi = 0;
    AHI_GetAudioAttrs(id, NULL, AHIDB_MinMixFreq, (ULONG)&lo, AHIDB_MaxMixFreq, (ULONG)&hi, TAG_DONE);
    if (hi && f > hi)
        f = hi;
    if (lo && f < lo)
        f = lo;
    return f;
}

static LONG read_file(const char *path, UBYTE *buf, LONG max)
{
    BPTR fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    LONG n;
    if (!fh)
        return -1;
    n = Read(fh, buf, max);
    Close(fh);
    return n;
}

static BOOL write_file(const char *dir, const char *path, const UBYTE *buf, LONG len)
{
    BPTR fh = Open((CONST_STRPTR)path, MODE_NEWFILE);
    BOOL ok;
    if (!fh) {
        BPTR l = CreateDir((CONST_STRPTR)dir);    /* (its Sys drawer not there yet) */
        if (l)
            UnLock(l);
        if (!(fh = Open((CONST_STRPTR)path, MODE_NEWFILE)))
            return FALSE;
    }
    ok = Write(fh, (APTR)buf, len) == len;
    Close(fh);
    return ok;
}

int main(void)
{
    enum { A_TEST, A_SAVE, A_FORCE, A_QUIET, A_MODE, A_FREQ, A_N };
    LONG args[A_N];
    struct RDArgs *rd;
    struct MsgPort *port = NULL;
    struct AHIRequest *io = NULL;
    static UBYTE buf[4096];
    struct PeUnit u[PE_MAX_UNITS];
    LONG len, i, n;
    int t, zz, changed = 0, rc = RETURN_FAIL;
    ULONG mode, freq;
    BOOL fresh = FALSE;
    char name[80], drv[40], oname[80], odrv[40];
    const char *want;

    memset(args, 0, sizeof(args));
    if (!(rd = ReadArgs((CONST_STRPTR)"TEST/S,SAVE/S,FORCE/S,QUIET/S,MODE/K,FREQ/N/K", args, NULL))) {
        PrintFault(IoErr(), (CONST_STRPTR)"AHIAuto");
        return RETURN_FAIL;
    }
    quiet = args[A_QUIET] && !args[A_TEST];
    if (!(ExpansionBase = (struct ExpansionBase *)OpenLibrary((CONST_STRPTR)"expansion.library", 36)))
        goto out;
    if (!(port = CreateMsgPort()) ||
        !(io = (struct AHIRequest *)CreateIORequest(port, sizeof(struct AHIRequest))))
        goto out;
    io->ahir_Version = 4;
    if (OpenDevice((CONST_STRPTR)AHINAME, AHI_NO_UNIT, (struct IORequest *)io, 0)) {
        complain("AHIAuto: ahi.device 4 is not installed\n");
        DeleteIORequest((struct IORequest *)io);
        io = NULL;
        goto out;
    }
    AHIBase = (struct Library *)io->ahir_Std.io_Device;

    /* the machine */
    zz = zz_ax();
    mode = AHI_INVALID_ID;
    t = T_PAULA;
    if (zz == 2 && (mode = find_mode("zz9000ax", "16 bit Stereo++", (char *)args[A_MODE])) != AHI_INVALID_ID)
        t = T_AX;
    else if (uae() && (mode = find_mode("uae", "Stereo++", (char *)args[A_MODE])) != AHI_INVALID_ID)
        t = T_UAE;
    else {
        want = (SysBase->AttnFlags & AFF_68020) ? ":14 bit stereo++" : ":8 bit stereo++";
        mode = find_mode("paula", want, (char *)args[A_MODE]);
        t = T_PAULA;
    }
    if (mode == AHI_INVALID_ID) {
        complain("AHIAuto: %s found, but AHI has no %s mode%s\n", t_what[t], t_driver[t],
               args[A_MODE] ? " by that name" : "");
        goto out;
    }
    freq = args[A_FREQ] ? *(ULONG *)args[A_FREQ] : t == T_AX ? 48000 : t == T_UAE ? 44100 : 22050;
    freq = clamp_freq(mode, freq);
    mode_info(mode, name, sizeof(name), drv, sizeof(drv));
    say("AHIAuto: this is %s%s; its mode: %s\n", t_what[t],
        zz == 1 && t != T_AX ? " (its ZZ9000 has no AX module)" : "", name);

    /* the prefs */
    if ((len = read_file("ENV:Sys/ahi.prefs", buf, sizeof(buf))) <= 0)
        len = read_file("ENVARC:Sys/ahi.prefs", buf, sizeof(buf));
    n = len > 0 ? pe_units(buf, len, u, PE_MAX_UNITS) : -1;
    if (n < 0) {
        if (len > 0) {
            complain("AHIAuto: ahi.prefs is not AHI's prefs file: left as it is\n");
            goto out;
        }
        len = pe_new(buf, mode, freq);
        n = pe_units(buf, len, u, PE_MAX_UNITS);
        fresh = TRUE;
        changed = 1;
        say("  Music unit: was not set\n              now %s, %lu Hz\n", name, (unsigned long)freq);
    }
    for (i = 0; i < n && !fresh; i++) {
        ULONG om = pe_mode(&u[i]), of = pe_freq(&u[i]), nf;
        BOOL ours, known;
        mode_info(om, oname, sizeof(oname), odrv, sizeof(odrv));
        known = oname[0] != 0;
        ours = !same(odrv, drv);
        if (!args[A_FORCE]) {
            if (ours)
                continue;           /* this machine's driver: the mode chosen kept */
            if (known && same(odrv, "paula") && same(odrv, "uae") && same(odrv, "zz9000ax"))
                continue;           /* another card's, or Filesave: not ours to change */
        }
        nf = u[i].unit == PE_MUSIC_UNIT ? freq : clamp_freq(mode, of);
        if (om == mode && of == nf)
            continue;
        if (u[i].unit == PE_MUSIC_UNIT)
            say("  Music unit: ");
        else
            say("  unit %d:     ", u[i].unit);
        say("was %s, %lu Hz\n              now %s, %lu Hz\n",
            known ? oname : "(a mode AHI does not have)", (unsigned long)of, name, (unsigned long)nf);
        pe_set(&u[i], mode, nf);
        changed++;
    }
    /* ENV: when something changed; ENVARC: with SAVE whenever it is not
     * already the same (ENV: may have been set by an earlier run) */
    {
        static UBYTE arc[4096];
        LONG alen = args[A_SAVE] ? read_file("ENVARC:Sys/ahi.prefs", arc, sizeof(arc)) : 0;
        BOOL arc_due = args[A_SAVE] && (alen != len || memcmp(arc, buf, (size_t)len) != 0);
        if (!changed && !arc_due) {
            say(args[A_SAVE] ? "  AHI already set for it, ENV: and ENVARC: alike: nothing changed\n"
                             : "  AHI already set for it: nothing changed\n");
            rc = RETURN_OK;
            goto out;
        }
        if (args[A_TEST]) {
            say("  (TEST: nothing written%s)\n", arc_due && !changed ? "; SAVE would write ENVARC:" : "");
            rc = RETURN_OK;
            goto out;
        }
        if (changed && !write_file("ENV:Sys", "ENV:Sys/ahi.prefs", buf, len)) {
            complain("AHIAuto: ENV:Sys/ahi.prefs could not be written\n");
            goto out;
        }
        if (arc_due && !write_file("ENVARC:Sys", "ENVARC:Sys/ahi.prefs", buf, len)) {
            complain("AHIAuto: ENVARC:Sys/ahi.prefs could not be written\n");
            goto out;
        }
        say("  written to %s\n", changed && arc_due ? "ENV:Sys/ahi.prefs and ENVARC:Sys/ahi.prefs"
                                : changed ? "ENV:Sys/ahi.prefs" : "ENVARC:Sys/ahi.prefs (ENV: was already set)");
    }
    rc = RETURN_OK;
out:
    if (io) {
        CloseDevice((struct IORequest *)io);
        DeleteIORequest((struct IORequest *)io);
    }
    if (port)
        DeleteMsgPort(port);
    if (ExpansionBase)
        CloseLibrary((struct Library *)ExpansionBase);
    FreeArgs(rd);
    return rc;
}
