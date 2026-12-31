/* Ambiance - AAC decoded by the 680x0 (aac68k.c). MIT, (c) 2026 Brian King. */
#ifndef AMB_AAC68K_H
#define AMB_AAC68K_H

#include <exec/types.h>
#include <libraries/ambaac.h>

/* Once a run, main task: whether this Amiga decodes AAC itself in time
 * (why says which library and how fast, or why not). */
extern BOOL aac68k_forced;      /* debug only: used even if too slow, ARM or not */
BOOL aac68k_probe(char *why, LONG max);
const char *aac68k_lib(void);       /* the library chosen, NULL if none */
BOOL aac68k_core_only(void);        /* HE-AAC at its core rate (AACF_SBR_CORE) */

/* The stream process: a track. NULL: err says why. */
APTR aac68k_open(const char *path, ULONG flags, struct AacStreamInfo *info, char *err, LONG errmax);
APTR aac68k_open_hook(const char *path, struct Hook *hook, APTR handle, ULONG flags,
                      struct AacStreamInfo *info, char *err, LONG errmax);
LONG aac68k_read(APTR dec, WORD *buf, LONG frames);    /* frames, 0 end, <0 error */
LONG aac68k_seek(APTR dec, ULONG ms);                  /* the time reached, <0 error */
void aac68k_close(APTR dec);

#endif
