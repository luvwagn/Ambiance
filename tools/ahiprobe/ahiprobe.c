/* ahiprobe: which audio mode each AHI unit is set to, and its driver,
 * read from AHI's prefs file and AHI's mode database only. It never
 * allocates audio, so a driver whose card is missing cannot hang it.
 *   ahiprobe [FILE]   (default ENV:Sys/ahi.prefs) */
#include <exec/types.h>
#include <devices/ahi.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/ahi.h>
#include <stdio.h>
#include <string.h>

struct Library *AHIBase;

static void describe(ULONG id)
{
    char name[80], drv[40];
    name[0] = drv[0] = 0;
    if (!AHI_GetAudioAttrs(id, NULL, AHIDB_BufferLen, sizeof(name), AHIDB_Name, (ULONG)name,
                           TAG_DONE))
        strcpy(name, "(no such mode in AHI's database)");
    AHI_GetAudioAttrs(id, NULL, AHIDB_BufferLen, sizeof(drv), AHIDB_Driver, (ULONG)drv, TAG_DONE);
    printf("mode %08lx  \"%s\"  driver %s.audio\n", (unsigned long)id, name, drv[0] ? drv : "?");
}

int main(int argc, char **argv)
{
    const char *file = argc > 1 ? argv[1] : "ENV:Sys/ahi.prefs";
    static UBYTE buf[4096];
    struct MsgPort *port;
    struct AHIRequest *io;
    LONG n, i;
    BPTR fh;
    ULONG id;
    if (!(port = CreateMsgPort()) ||
        !(io = (struct AHIRequest *)CreateIORequest(port, sizeof(struct AHIRequest))))
        return 20;
    io->ahir_Version = 4;
    if (OpenDevice((CONST_STRPTR)AHINAME, AHI_NO_UNIT, (struct IORequest *)io, 0)) {
        printf("ahi.device 4 would not open\n");
        return 20;
    }
    AHIBase = (struct Library *)io->ahir_Std.io_Device;
    printf("ahi.device %ld.%ld\n", (long)AHIBase->lib_Version, (long)AHIBase->lib_Revision);
    if (!(fh = Open((CONST_STRPTR)file, MODE_OLDFILE))) {
        printf("%s: not found\n", file);
    } else {
        n = Read(fh, buf, sizeof(buf));
        Close(fh);
        printf("%s, %ld bytes:\n", file, (long)n);
        for (i = 12; i + 8 + (LONG)sizeof(struct AHIUnitPrefs) <= n; ) {
            ULONG ckid = *(ULONG *)(buf + i), len = *(ULONG *)(buf + i + 4);
            if (ckid == ID_AHIU) {
                struct AHIUnitPrefs *u = (struct AHIUnitPrefs *)(buf + i + 8);
                if (u->ahiup_Unit == AHI_NO_UNIT)
                    printf("  Music unit: ");
                else
                    printf("  unit %ld:     ", (long)u->ahiup_Unit);
                printf("%lu Hz, %ld channels, ", (unsigned long)u->ahiup_Frequency,
                       (long)u->ahiup_Channels);
                describe(u->ahiup_AudioMode);
            }
            i += 8 + ((len + 1) & ~1UL);
        }
    }
    printf("AHI_DEFAULT_ID: ");
    describe(AHI_DEFAULT_ID);
    printf("all modes:\n");
    for (id = AHI_NextAudioID(AHI_INVALID_ID); id != AHI_INVALID_ID; id = AHI_NextAudioID(id)) {
        printf("  ");
        describe(id);
    }
    CloseDevice((struct IORequest *)io);
    DeleteIORequest((struct IORequest *)io);
    DeleteMsgPort(port);
    return 0;
}
