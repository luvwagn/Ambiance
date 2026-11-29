/* The few exec.library calls vprobe.c makes, on the host (tests/tscard_host.c). */
#ifndef PROTO_EXEC_H
#define PROTO_EXEC_H
#include <stdlib.h>
#include <string.h>
#include <exec/types.h>
#define AllocVec(n, f) calloc(1, (n))
#define FreeVec(p) free(p)
#define CopyMem(s_, d_, n_) memcpy((d_), (s_), (n_))
#define MEMF_ANY 0
#endif
