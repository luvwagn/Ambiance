# AHIAuto

Sets AHI's output for the machine a disk image boots on, so the same image
plays sound on a ZZ9000 with its AX module, in UAE (Amiberry, WinUAE,
FS-UAE) and on a plain Amiga. Put it in `S:User-Startup`, before anything
opens AHI:

    C:AHIAuto QUIET

| Found | Mode | Music unit |
|---|---|---|
| ZZ9000 with its AX fitted (the board's AX strap, read as the ZZ9000 SDK's board probe reads it) and `zz9000ax.audio` | `ZZ9000AX:16 bit Stereo++` | 48000 Hz |
| UAE (its boards, or `uaehf.device`) and `uae.audio` | UAE's `Stereo++` mode | 44100 Hz |
| otherwise | `Paula:14 bit stereo++` (68020 or better), `Paula:8 bit stereo++` below | 22050 Hz |

Only units on Paula's, UAE's or the AX's driver that are not this machine's
(or on a mode AHI doesn't have) change; a unit already on this machine's
driver keeps its mode, and other drivers (sound cards, Filesave) are left
alone. `FORCE` sets every unit. It writes `ENV:Sys/ahi.prefs` only when
something changed; `SAVE` also writes `ENVARC:Sys/ahi.prefs` whenever it
differs (ENV: may be right already from an earlier run). It never opens
audio.

Arguments: `TEST/S` (show, write nothing), `SAVE/S`, `FORCE/S`, `QUIET/S`,
`MODE/K` (part of a mode's name, e.g. `MODE="HiFi 14 bit"`), `FREQ/N/K`
(the Music unit's frequency).

Build: `m68k-amigaos-gcc -Os -m68000 -noixemul -s -o AHIAuto ahiauto.c`.
Test (PC): `cc -o /tmp/t tests/test_prefsedit.c && /tmp/t tests/a3000-uae.prefs`.
