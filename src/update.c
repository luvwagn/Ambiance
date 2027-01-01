/*
 * Ambiance - is there a newer release: the version compared, GitHub's
 * release API and Aminet's readme read (update.h). Plain C, no Amiga
 * calls: host-tested by tests/update_host.c.
 * Copyright (c) 2026 Brian King
 */
#include "update.h"

#include <string.h>
#include <stdio.h>

static void copy(char *to, const char *from, int max)
{
    int n = 0;
    while (from[n] && n < max - 1) {
        to[n] = from[n];
        n++;
    }
    to[n] = 0;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* "1.0.1-beta2" into its numbers (4 at most) and its kind: 0 a pre-release
 * ("-beta", "-rc", "-alpha": below the release), 1 the release, or a build
 * after it ("-3-gabcdef"), which counts as the release itself. */
static void ver_parse(const char *s, long n[4], int *final)
{
    int i = 0;
    n[0] = n[1] = n[2] = n[3] = 0;
    *final = 1;
    while (*s == ' ' || *s == 'v' || *s == 'V')
        s++;
    while (i < 4 && *s >= '0' && *s <= '9') {
        long v = 0;
        while (*s >= '0' && *s <= '9')
            v = v * 10 + (*s++ - '0');
        n[i++] = v;
        if (*s != '.')
            break;
        s++;
    }
    if (*s == '-' || *s == '_' || *s == ' ') {
        const char *t = s + 1;
        if (lower(*t) == 'a' || lower(*t) == 'b' || lower(*t) == 'r' || lower(*t) == 'p')
            *final = 0;             /* alpha, beta, rc, pre */
    }
}

int upd_vercmp(const char *a, const char *b)
{
    long na[4], nb[4];
    int fa, fb, i;
    ver_parse(a, na, &fa);
    ver_parse(b, nb, &fb);
    for (i = 0; i < 4; i++)
        if (na[i] != nb[i])
            return na[i] < nb[i] ? -1 : 1;
    return fa - fb;
}

/* A JSON string's value after "key": from p, unescaped into out (\n kept
 * as a newline, \uXXXX as '?' unless ASCII). NULL: not found; else where
 * reading stopped. */
static const char *json_str(const char *p, const char *key, char *out, int max)
{
    char pat[48];
    const char *q;
    int n = 0;
    sprintf(pat, "\"%.40s\"", key);
    for (;;) {
        if (!(q = strstr(p, pat)))
            return NULL;
        q += strlen(pat);
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')
            q++;
        if (*q == ':')
            break;
        p = q;                          /* the same word as a value: on */
    }
    q++;
    while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')
        q++;
    if (*q != '"') {
        if (max)
            out[0] = 0;                 /* null, a number: no string */
        return q;
    }
    q++;
    while (*q && *q != '"') {
        int c = (unsigned char)*q++;
        if (c == '\\' && *q) {
            c = *q++;
            switch (c) {
            case 'n': c = '\n'; break;
            case 'r': c = 0; break;
            case 't': c = ' '; break;
            case 'b': case 'f': c = 0; break;
            case 'u': {
                int k, v = 0;
                for (k = 0; k < 4 && *q; k++, q++) {
                    int d = lower((unsigned char)*q);
                    v = v * 16 + (d >= 'a' ? d - 'a' + 10 : d - '0');
                }
                c = v >= 32 && v < 127 ? v : v == 0x2013 || v == 0x2014 ? '-' :
                    v == 0x2019 || v == 0x2018 ? '\'' : v == 0x201c || v == 0x201d ? '"' :
                    v == 0xd7 ? 'x' : v >= 0xa0 && v <= 0xff ? v : '?';
                if (v >= 0xd800 && v <= 0xdbff && q[0] == '\\' && q[1] == 'u')
                    q += 6;             /* (a surrogate pair: one '?') */
                break;
            }
            default: break;             /* \" \\ \/ themselves */
            }
        } else if (c >= 0x80) {
            /* UTF-8 as such: a Latin-1 letter where it is one, else '?' */
            int v = -1;
            if ((c & 0xe0) == 0xc0 && (*q & 0xc0) == 0x80) {
                v = ((c & 0x1f) << 6) | (*q++ & 0x3f);
            } else {
                while ((*q & 0xc0) == 0x80)
                    q++;
                if (c == 0xe2)
                    v = '-';            /* (dashes, quotes, arrows: near enough) */
            }
            c = v == 0xd7 ? 'x' : v >= 0xa0 && v <= 0xff ? v : v > 0 && v < 0x80 ? v : '?';
        }
        if (c && n < max - 1)
            out[n++] = (char)c;
    }
    if (max)
        out[n] = 0;
    return *q ? q + 1 : q;
}

/* An asset's name (the URL's last part) is the release archive: ambiance-
 * and a digit, .lha; (Aminet's AmbianceMC.lha, the same archive, only if
 * there is no other: want 2 for that one). */
static int asset_is(const char *url, int want)
{
    const char *nm = strrchr(url, '/');
    size_t n;
    nm = nm ? nm + 1 : url;
    n = strlen(nm);
    if (n < 5 || lower(nm[n - 4]) != '.' || lower(nm[n - 3]) != 'l' || lower(nm[n - 2]) != 'h' ||
        lower(nm[n - 1]) != 'a')
        return 0;
    if (want == 1) {
        const char *k = "ambiance-";
        int i;
        for (i = 0; k[i]; i++)
            if (lower((unsigned char)nm[i]) != k[i])
                return 0;
        return nm[i] >= '0' && nm[i] <= '9';
    }
    return n == 14 && !strncmp(nm, "AmbianceMC", 10);
}

int upd_from_github(const char *json, struct UpdInfo *u)
{
    static char tmp[300];
    static char notes[6000];
    const char *p, *a;
    int want;
    memset(u, 0, sizeof(*u));
    if (!json || !json_str(json, "tag_name", tmp, sizeof(tmp)) || !tmp[0])
        return 0;
    copy(u->version, tmp[0] == 'v' || tmp[0] == 'V' ? tmp + 1 : tmp, sizeof(u->version));
    if (json_str(json, "published_at", tmp, sizeof(tmp)) && strlen(tmp) >= 10) {
        memcpy(u->date, tmp, 10);
        u->date[10] = 0;
    }
    /* the archive: each asset's browser_download_url */
    for (want = 1; want <= 2 && !u->url[0]; want++) {
        p = json;
        while ((a = json_str(p, "browser_download_url", tmp, sizeof(tmp))) != NULL) {
            p = a;
            if (asset_is(tmp, want)) {
                copy(u->url, tmp, sizeof(u->url));
                break;
            }
        }
    }
    if (json_str(json, "body", notes, sizeof(notes)))
        upd_plain(notes, u->notes, sizeof(u->notes));
    return 1;
}

int upd_from_aminet(const char *readme, struct UpdInfo *u)
{
    const char *p = readme;
    memset(u, 0, sizeof(*u));
    while (p && *p) {
        if (!strncmp(p, "Version:", 8)) {
            int n = 0;
            p += 8;
            while (*p == ' ' || *p == '\t')
                p++;
            while (*p && *p != '\r' && *p != '\n' && *p != ' ' && n < (int)sizeof(u->version) - 1)
                u->version[n++] = *p++;
            u->version[n] = 0;
            if (!n)
                return 0;
            strcpy(u->url, UPD_AMINET_LHA);
            return 1;
        }
        if (!strncmp(p, "Short:", 6) || !strncmp(p, "Author:", 7) || !strncmp(p, "Uploader:", 9) ||
            !strncmp(p, "Type:", 5) || !strncmp(p, "Architecture:", 13) || !strncmp(p, "Kurz:", 5) ||
            !strncmp(p, "Replaces:", 9) || !strncmp(p, "Requires:", 9) || !strncmp(p, "Distribution:", 13)) {
            /* (the header's lines: on to the next) */
        } else if (*p == '\r' || *p == '\n') {
            break;                      /* the header ends at its first empty line */
        }
        p = strchr(p, '\n');
        if (p)
            p++;
    }
    return 0;
}

int upd_split_url(const char *url, int *tls, char *host, int hmax, int *port, char *path, int pmax)
{
    const char *h, *e, *c;
    int n;
    *port = 0;
    if (!strncmp(url, "https://", 8)) {
        *tls = 1;
        h = url + 8;
    } else if (!strncmp(url, "http://", 7)) {
        *tls = 0;
        h = url + 7;
    } else {
        return 0;
    }
    e = strchr(h, '/');
    if (!e)
        e = h + strlen(h);
    c = memchr(h, ':', (size_t)(e - h));
    n = (int)((c ? c : e) - h);
    if (n <= 0 || n >= hmax)
        return 0;
    memcpy(host, h, (size_t)n);
    host[n] = 0;
    if (c) {
        const char *d = c + 1;
        int v = 0;
        while (d < e && *d >= '0' && *d <= '9')
            v = v * 10 + (*d++ - '0');
        *port = v;
    }
    if (!*e) {
        if (pmax < 2)
            return 0;
        strcpy(path, "/");
    } else {
        if ((int)strlen(e) >= pmax)
            return 0;
        strcpy(path, e);
    }
    return 1;
}

void upd_plain(const char *md, char *out, int max)
{
    int n = 0, line_start = 0;
    const char *p = md;
    if (max <= 0)
        return;
    while (*p) {
        int bol = p == md || p[-1] == '\n';
        if (bol) {
            line_start = n;
            while (*p == '#')
                p++;                    /* a heading: its words */
            if (p != md && p[-1] == '#' && *p == ' ')
                p++;
            if (*p == '*' && p[1] == ' ') {
                if (n < max - 2) {      /* a "* " bullet as "- " */
                    out[n++] = '-';
                    out[n++] = ' ';
                }
                p += 2;
                continue;
            }
        }
        if (*p == '*' && p[1] == '*') {
            p += 2;                     /* bold */
            continue;
        }
        if (*p == '`' || *p == '\r') {
            p++;
            continue;
        }
        if (*p == '[') {
            /* a link: its text alone */
            const char *close = strchr(p, ']');
            if (close && close[1] == '(' && strchr(close, ')')) {
                int k = (int)(close - p - 1);
                if (n + k >= max - 1)
                    break;
                memcpy(out + n, p + 1, (size_t)k);
                n += k;
                p = strchr(close, ')') + 1;
                continue;
            }
        }
        if (*p == '\n' && n > 0 && out[n - 1] == '\n' && n > 1 && out[n - 2] == '\n') {
            p++;                        /* (no more than one empty line) */
            continue;
        }
        if (n >= max - 1) {
            n = line_start;             /* cut at the last whole line */
            break;
        }
        out[n++] = *p++;
    }
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == ' '))
        n--;
    out[n] = 0;
}
