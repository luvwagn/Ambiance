/*
 * Ambiance - radio-browser.info's answers: CSV, UTF-8, URL encoding
 * Copyright (c) 2026 Brian King
 *
 * Plain C and nothing of the Amiga's, so the tests build it on the host
 * (tests/radio_host.c). The API answers in CSV when asked for it (one row
 * a station, the first row the column names, RFC 4180 quoting): far less
 * to parse than JSON on a 68000. Names come in UTF-8; the screen's fonts
 * are Latin-1, so they are converted (what Latin-1 lacks becomes '?', and
 * a few common punctuation marks their nearest ASCII).
 */
#include "radiocsv.h"

#include <string.h>

/* Every row of buf (len bytes, changed in place: fields end in 0) to
 * row(ctx, fields, n); it returns 0 to stop. Rows with more than
 * CSV_MAX_FIELDS fields keep the first ones. Returns the rows seen. */
long csv_parse(char *buf, unsigned long len, int (*row)(void *ctx, char **f, int n), void *ctx)
{
    char *f[CSV_MAX_FIELDS];
    char *p = buf, *end = buf + len, *o;
    long rows = 0;
    while (p < end) {
        int n = 0;
        BOOLISH last = 0;
        if (*p == '\r' || *p == '\n') {     /* an empty line */
            p++;
            continue;
        }
        while (!last) {
            char *start = p;
            if (p < end && *p == '"') {
                /* quoted: "" is a quote, and commas and line ends are text */
                o = p;
                start = p;
                p++;
                while (p < end) {
                    if (*p == '"') {
                        if (p + 1 < end && p[1] == '"') {
                            *o++ = '"';
                            p += 2;
                            continue;
                        }
                        p++;
                        break;
                    }
                    *o++ = *p++;
                }
                while (p < end && *p != ',' && *p != '\n' && *p != '\r')
                    p++;                    /* anything after the closing quote */
                if (p >= end || *p != ',')
                    last = 1;
                if (p < end)
                    p++;
                if (last && p < end && p[-1] == '\r' && *p == '\n')
                    p++;
                *o = 0;
            } else {
                while (p < end && *p != ',' && *p != '\n' && *p != '\r')
                    p++;
                if (p >= end || *p != ',')
                    last = 1;
                if (p < end) {
                    if (*p == '\r' && p + 1 < end && p[1] == '\n')
                        *p++ = 0;
                    *p++ = 0;
                } else {
                    *end = 0;               /* the caller left a byte for it */
                }
            }
            if (n < CSV_MAX_FIELDS)
                f[n++] = start;
        }
        rows++;
        if (!row(ctx, f, n))
            break;
    }
    return rows;
}

/* The column called name in the header row, or -1. */
int csv_col(char **hdr, int n, const char *name)
{
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(hdr[i], name))
            return i;
    return -1;
}

/* Japanese, Chinese and Korean characters Ambiance keeps (cjk.c draws
 * them; keep in step with tools/mkcjk.py's RANGES). */
static int cjk_wanted(unsigned long c)
{
    return (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3000 && c <= 0x30FF) ||
           (c >= 0x3130 && c <= 0x318F) || (c >= 0x31F0 && c <= 0x31FF) ||
           (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) ||
           (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xFF00 && c <= 0xFFEF);
}

/* UTF-8 to Latin-1, in place (it only gets shorter). Japanese, Chinese
 * and Korean characters stay, as three bytes no Latin-1 text has (cjk.c);
 * their UTF-8 is three bytes too. Greek stays as two (its UTF-8's two). */
void utf8_to_latin1(char *s)
{
    unsigned char *p = (unsigned char *)s, *o = (unsigned char *)s;
    while (*p) {
        unsigned long c = *p;
        int more = 0;
        if (c < 0x80) {
            *o++ = *p++;
            continue;
        }
        if ((c & 0xE0) == 0xC0) {
            c &= 0x1F;
            more = 1;
        } else if ((c & 0xF0) == 0xE0) {
            c &= 0x0F;
            more = 2;
        } else if ((c & 0xF8) == 0xF0) {
            c &= 0x07;
            more = 3;
        } else {
            *o++ = (unsigned char)c;        /* not UTF-8 after all: as it is */
            p++;
            continue;
        }
        p++;
        while (more && (*p & 0xC0) == 0x80) {
            c = (c << 6) | (*p++ & 0x3F);
            more--;
        }
        if (more) {
            *o++ = '?';
            continue;
        }
        if (c >= 0xA0 && c <= 0xFF)
            *o++ = (unsigned char)c;
        else if (c >= 0x380 && c <= 0x3FF) {
            *o++ = (unsigned char)(0x80 | ((c - 0x380) >> 6));
            *o++ = (unsigned char)(0x80 | (c & 63));
        }
        else if (cjk_wanted(c)) {
            *o++ = (unsigned char)(0x80 | (c >> 11));
            *o++ = (unsigned char)(0xA0 | ((c >> 6) & 31));
            *o++ = (unsigned char)(0x80 | (c & 63));
        }
        else if (c == 0x2018 || c == 0x2019 || c == 0x2032)
            *o++ = '\'';
        else if (c == 0x201C || c == 0x201D || c == 0x2033)
            *o++ = '"';
        else if ((c >= 0x2010 && c <= 0x2015) || c == 0x2212)
            *o++ = '-';
        else if (c == 0x2026) {
            *o++ = '.';                     /* fits: the source was 3 bytes */
            *o++ = '.';
            *o++ = '.';
        } else if (c == 0x2022 || c == 0x00B7)
            *o++ = 0xB7;
        else if (c >= 0xFE00 && c <= 0xFE0F)
            ;                               /* variation selectors: nothing */
        else if (c == 0x200B || c == 0x200D || c == 0xFEFF)
            ;                               /* zero width */
        else if (c < 0x20 || (c >= 0x80 && c < 0xA0))
            *o++ = ' ';
        else
            *o++ = '?';
    }
    *o = 0;
}

/* in, made safe for a URL's query (out max bytes). */
void url_encode(const char *in, char *out, long max)
{
    static const char hex[] = "0123456789ABCDEF";
    long n = 0;
    for (; *in && n < max - 4; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out[n++] = (char)c;
        } else {
            out[n++] = '%';
            out[n++] = hex[c >> 4];
            out[n++] = hex[c & 15];
        }
    }
    out[n] = 0;
}

/* Spaces at both ends gone, and runs of them inside made one. */
void squeeze_spaces(char *s)
{
    char *p = s, *o = s;
    int sp = 1;
    for (; *p; p++) {
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            if (!sp)
                *o++ = ' ';
            sp = 1;
        } else {
            *o++ = *p;
            sp = 0;
        }
    }
    if (o > s && o[-1] == ' ')
        o--;
    *o = 0;
}

/* ---- the same station listed with http: and https: (radio.c) */

/* After the scheme: "x/s" for "http://x/s" or "https://x/s"; u if neither */
static const char *after_scheme(const char *u)
{
    if (!strncmp(u, "http://", 7))
        return u + 7;
    if (!strncmp(u, "https://", 8))
        return u + 8;
    return u;
}

static int is_https(const char *u)
{
    return !strncmp(u, "https://", 8);
}

static int same_nocase(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        char y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (x != y)
            return 0;
    }
    return *a == *b;
}

/* A row (url, name, country code, bitrate) against a station already
 * listed: RS_OTHER another station; RS_DROP the same stream again, or the
 * station by https: when it is listed by http: (the row left out); RS_HTTP
 * the station by http: when it is listed by https: (the row takes its
 * place, where it stands). The same station: the same address but for the
 * scheme, or by the other scheme with the same name, country and bitrate
 * (radio-browser lists many stations once for each). Plain http: is
 * preferred because an https: stream's decryption is the CPU's, on top of
 * decoding the MP3. */
int radio_same_station(const char *url, const char *name, const char *cc, long br,
                       const char *l_url, const char *l_name, const char *l_cc, long l_br)
{
    int same;
    if (!strcmp(url, l_url))
        return RS_DROP;
    same = !strcmp(after_scheme(url), after_scheme(l_url)) ||
           (is_https(url) != is_https(l_url) && br > 0 && br == l_br && same_nocase(name, l_name) &&
            same_nocase(cc, l_cc));
    if (!same)
        return RS_OTHER;
    return is_https(l_url) && !is_https(url) ? RS_HTTP : RS_DROP;
}
