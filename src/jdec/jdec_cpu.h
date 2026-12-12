/*
 * jdec_cpu.h - jdec built twice in Ambiance (Makefile: build/jdec060.o and
 * build/jdec020.o), each copy's names prefixed by its JD_CPU, forced into
 * jdec.c with -include; jdec_cpu.c's jd_* call the copy for this CPU.
 *   JD_CPU 60: -m68020-60, which GCC 16.2-rc28 tunes for the 68060
 *   JD_CPU 20: -m68030, for the 68020, 68030 and 68040 (rc28's 68060
 *              tuning multiplies where adds are quicker on those)
 * Copyright (c) 2026 Brian King, MIT
 */
#ifndef JDEC_CPU_H
#define JDEC_CPU_H

#define JD_CAT2(a, b) a##b
#define JD_CAT(a, b) JD_CAT2(a, b)

#if JD_CPU == 60
#define JD_PFX(n) JD_CAT(jd060_, n)
#elif JD_CPU == 20
#define JD_PFX(n) JD_CAT(jd020_, n)
#endif

#ifdef JD_PFX
#define jd_open JD_PFX(open)
#define jd_scale_for JD_PFX(scale_for)
#define jd_out_size JD_PFX(out_size)
#define jd_decode JD_PFX(decode)
#define jd_damaged JD_PFX(damaged)
#define jd_close JD_PFX(close)
#define jd_ycc_row JD_PFX(ycc_row)
#endif

/* which copy jdec_cpu.c calls here, "68060" or "68020-68040" (for logs) */
const char *jd_build(void);

#endif
