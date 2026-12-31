# ambaudio.elf (prebuilt) and its protocol header

- `ambaudio.elf` 0.4: an AAR app (A32, the ZZ9000's Cortex-A9) that decodes
  AAC (AAC-LC and HE-AAC, from MP4/M4A or ADTS files) with FAAD2 2.11.2.
  Built from github.com/luvwagn/aarambaudio at `ef51152` (protocol 4) with
  the Arm GNU Toolchain 15.3.Rel2 and AAR `c89a1f4`; bit-identical to that
  repository's CI build. sha256
  `385adbcaf31f9f4a4d97ddfeaa82a556396a163ce60e8ab149f8b811382a0112`.
  GPL-3.0-or-later (FAAD2 is GPL-2.0-or-later): its source is that
  repository. Ambiance only loads it at run time, through aar.library, as a
  separate program; it is shipped in the archive's `Libs/` drawer with
  `Licences/ambaudio.txt`.
- `ambaudio.h`: the protocol between Ambiance and the app (MIT, from the
  same repository).
