# ambaudio.elf (prebuilt) and its protocol header

- `ambaudio.elf` 0.5: an AAR app (A32, the ZZ9000's Cortex-A9) that decodes
  AAC (AAC-LC and HE-AAC, from MP4/M4A or ADTS files) with FAAD2 2.11.2,
  from a file it reads itself or (protocol 5, push mode) from the bytes
  Ambiance fetches from a Plex or Jellyfin server. Built from
  github.com/luvwagn/aarambaudio at `d2ed123` (branch `push`) with the Arm
  GNU Toolchain 15.3.Rel2 and AAR `c89a1f4`; a rebuild is bit-identical.
  sha256 `879b1d7ed4c2e3f49987924bed22ccb2d64530af186f6fffa56aa1ec95f13b7b`.
  GPL-3.0-or-later (FAAD2 is GPL-2.0-or-later): its source is that
  repository. Ambiance only loads it at run time, through aar.library, as a
  separate program; it is shipped in the archive's `Libs/` drawer with
  `Licences/ambaudio.txt`.
- `ambaudio.h`: the protocol between Ambiance and the app (MIT, from the
  same repository).
