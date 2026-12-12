/*
 * jdec_cpu.c - jdec's functions, each calling the copy of jdec built for
 * this CPU (jdec_cpu.h): the 68060's (AttnFlags' AFF_68060, which
 * 68060.library sets) or the 68020/030/040's. The choice is made once and
 * is the same for every call, so a JDec is only ever used by the copy that
 * opened it. Copyright (c) 2026 Brian King, MIT
 */
#include <exec/execbase.h>
#include <proto/exec.h>
#include "jdec.h"
#include "jdec_cpu.h"

#define JD_API(p)                                                              \
    int p##_open(JDec **pd, const JDecIO *io, JDecInfo *info);                 \
    int p##_scale_for(const JDecInfo *info, int32_t maxw, int32_t maxh);       \
    void p##_out_size(const JDecInfo *info, int scale, int32_t *w, int32_t *h); \
    int p##_decode(JDec *d, int scale);                                        \
    int p##_damaged(const JDec *d);                                            \
    void p##_close(JDec *d);
JD_API(jd060)
JD_API(jd020)

static signed char on060 = -1;

static int is060(void)
{
    if (on060 < 0)
        on060 = (SysBase->AttnFlags & AFF_68060) != 0;
    return on060;
}

const char *jd_build(void)
{
    return is060() ? "68060" : "68020-68040";
}

int jd_open(JDec **pd, const JDecIO *io, JDecInfo *info)
{
    return is060() ? jd060_open(pd, io, info) : jd020_open(pd, io, info);
}

int jd_scale_for(const JDecInfo *info, int32_t maxw, int32_t maxh)
{
    return is060() ? jd060_scale_for(info, maxw, maxh) : jd020_scale_for(info, maxw, maxh);
}

void jd_out_size(const JDecInfo *info, int scale, int32_t *w, int32_t *h)
{
    if (is060())
        jd060_out_size(info, scale, w, h);
    else
        jd020_out_size(info, scale, w, h);
}

int jd_decode(JDec *d, int scale)
{
    return is060() ? jd060_decode(d, scale) : jd020_decode(d, scale);
}

int jd_damaged(const JDec *d)
{
    return is060() ? jd060_damaged(d) : jd020_damaged(d);
}

void jd_close(JDec *d)
{
    if (is060())
        jd060_close(d);
    else
        jd020_close(d);
}
