/* The few dos.library calls vprobe.c makes, on the host (tests/tscard_host.c):
 * a file as stdio's, Seek giving the place before as AmigaDOS's does. */
#ifndef PROTO_DOS_H
#define PROTO_DOS_H
#include <stdio.h>
#include <exec/types.h>
typedef FILE *BPTR;
#define MODE_OLDFILE 1005
#define OFFSET_BEGINNING (-1)
#define OFFSET_CURRENT 0
#define OFFSET_END 1
static BPTR Open(CONST_STRPTR name, LONG mode)
{
    (void)mode;
    return fopen((const char *)name, "rb");
}
static void Close(BPTR f)
{
    fclose(f);
}
static LONG Read(BPTR f, void *b, LONG n)
{
    size_t got = fread(b, 1, (size_t)n, f);
    return ferror(f) ? -1 : (LONG)got;
}
static LONG Seek(BPTR f, LONG at, LONG mode)
{
    long was = ftell(f);
    if (fseek(f, at, mode == OFFSET_BEGINNING ? SEEK_SET : mode == OFFSET_END ? SEEK_END : SEEK_CUR))
        return -1;
    return (LONG)was;
}
#endif
