/* prefsedit.h: AHI's prefs file (IFF FORM PREF) read and changed in place,
 * with no AmigaOS calls, so the same code is tested on a PC
 * (tests/test_prefsedit.c). Only the AHIU chunks' mode and frequency are
 * touched; every other byte is kept. MIT. */
#ifndef PREFSEDIT_H
#define PREFSEDIT_H

#define PE_MUSIC_UNIT 255           /* AHI_NO_UNIT: the "Music" unit */
#define PE_MAX_UNITS  8

struct PeUnit {
    unsigned char *p;               /* the chunk's data (AHIUnitPrefs) */
    int unit;                       /* 0..3, or PE_MUSIC_UNIT */
};

static unsigned long pe_get32(const unsigned char *p)
{
    return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
}

static void pe_put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

/* AHIUnitPrefs: unit (1), pad (1), channels (2), audio mode (4),
 * frequency (4), then volumes and the input and output (older files stop
 * after OutputVolume) */
#define PE_OFF_MODE 4
#define PE_OFF_FREQ 8
#define PE_MIN_LEN  12

static unsigned long pe_mode(const struct PeUnit *u) { return pe_get32(u->p + PE_OFF_MODE); }
static unsigned long pe_freq(const struct PeUnit *u) { return pe_get32(u->p + PE_OFF_FREQ); }
static void pe_set(struct PeUnit *u, unsigned long mode, unsigned long freq)
{
    pe_put32(u->p + PE_OFF_MODE, mode);
    pe_put32(u->p + PE_OFF_FREQ, freq);
}

/* The units in buf (len bytes): how many, or -1 if it is not AHI's prefs
 * file (a FORM PREF whose chunks fit). */
static int pe_units(unsigned char *buf, long len, struct PeUnit *out, int max)
{
    long i, form;
    int n = 0;
    if (len < 12 || pe_get32(buf) != 0x464F524DUL /* FORM */ || pe_get32(buf + 8) != 0x50524546UL)
        return -1;
    form = (long)pe_get32(buf + 4);
    if (form < 4 || form > len - 8)
        return -1;
    for (i = 12; i + 8 <= 8 + form; ) {
        unsigned long id = pe_get32(buf + i), n_ = pe_get32(buf + i + 4);
        if (n_ > (unsigned long)(8 + form - i - 8))
            return -1;
        if (id == 0x41484955UL /* AHIU */ && n_ >= PE_MIN_LEN && n < max) {
            out[n].p = buf + i + 8;
            out[n].unit = buf[i + 8];
            n++;
        }
        i += 8 + (long)n_ + (long)(n_ & 1);
    }
    return n;
}

/* A file with only the Music unit, for a machine without one: its length
 * (66 bytes) written into buf. */
static long pe_new(unsigned char *buf, unsigned long mode, unsigned long freq)
{
    static const unsigned char head[] = {
        'F', 'O', 'R', 'M', 0, 0, 0, 58, 'P', 'R', 'E', 'F',
        'P', 'R', 'H', 'D', 0, 0, 0, 6, 0, 0, 0, 0, 0, 0,
        'A', 'H', 'I', 'U', 0, 0, 0, 32 };
    long i;
    for (i = 0; i < (long)sizeof(head); i++)
        buf[i] = head[i];
    for (i = 0; i < 32; i++)
        buf[sizeof(head) + i] = 0;
    buf[sizeof(head)] = PE_MUSIC_UNIT;
    pe_put32(buf + sizeof(head) + PE_OFF_MODE, mode);
    pe_put32(buf + sizeof(head) + PE_OFF_FREQ, freq);
    pe_put32(buf + sizeof(head) + 16, 0x10000UL);  /* input gain 1.0 */
    pe_put32(buf + sizeof(head) + 20, 0x10000UL);  /* output volume 1.0 */
    return (long)sizeof(head) + 32;
}

#endif
