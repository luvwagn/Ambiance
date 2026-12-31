# AAR client SDK (vendored)

The Amiga side of AAR (Amiga ARM Runtime, github.com/BlitterStudio/aar),
copied unchanged at commit `c89a1f4` (API 0.6, the commit ZZ9000 firmware
v3.0.0-rc2 pins), MIT licensed (LICENSE here):

- `client/include`: `aar.library`'s headers (`proto/aar.h`, `libraries/aar.h`,
  `libraries/aar_serve.h`, ...);
- `client/serve`: `aar_serve`, the MIT serving loop (files, console, ...);
  Ambiance builds `aar_serve.c` and `aar_serve_core.c` (the others are
  included by `aar_serve.c`);
- `include/aar`: the transport and app headers those use.

Ambiance uses it to run `ambaudio.elf` (AAC on the ZZ9000's ARM:
`extras/ambaudio`), serving the app's file reads only (`src/aarplay.c`).
