/* Host test of prefsedit.h: cc -I.. -o /tmp/t tests/test_prefsedit.c && /tmp/t tests/a3000-uae.prefs */
#include <stdio.h>
#include <string.h>
#include "../prefsedit.h"

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)

int main(int argc, char **argv)
{
    unsigned char buf[4096], orig[4096], fresh[128];
    struct PeUnit u[PE_MAX_UNITS];
    long len, i, diff = 0;
    int n;
    FILE *f = fopen(argv[1], "rb");
    if (!f)
        return 2;
    len = (long)fread(buf, 1, sizeof(buf), f);
    fclose(f);
    memcpy(orig, buf, (size_t)len);
    (void)argc;

    n = pe_units(buf, len, u, PE_MAX_UNITS);
    CHECK(n == 5, "five units read");
    CHECK(u[0].unit == PE_MUSIC_UNIT && pe_mode(&u[0]) == 0x001a0000UL && pe_freq(&u[0]) == 44100,
          "the Music unit: UAE's mode, 44100 Hz");
    CHECK(u[1].unit == 0 && pe_mode(&u[1]) == 0x0002000cUL && pe_freq(&u[1]) == 8000,
          "unit 0: Paula fast 8-bit mono, 8000 Hz");
    pe_set(&u[0], 0x00020001UL, 22050);
    for (i = 0; i < len; i++)
        diff += buf[i] != orig[i];
    CHECK(pe_mode(&u[0]) == 0x00020001UL && pe_freq(&u[0]) == 22050, "the Music unit set to Paula 14-bit");
    CHECK(diff > 0 && diff <= 8, "only the mode and frequency bytes changed");
    CHECK(pe_units(buf, len, u, PE_MAX_UNITS) == 5, "still five units after");

    CHECK(pe_units(buf, 11, u, PE_MAX_UNITS) < 0, "a short file refused");
    buf[8] = 'X';
    CHECK(pe_units(buf, len, u, PE_MAX_UNITS) < 0, "not FORM PREF refused");
    memcpy(buf, orig, (size_t)len);
    buf[7] = 0xff;
    CHECK(pe_units(buf, len, u, PE_MAX_UNITS) < 0, "a FORM longer than the file refused");
    memcpy(buf, orig, (size_t)len);
    buf[12 + 4 + 3] = 0xf0;          /* PRHD's length past the end */
    CHECK(pe_units(buf, len, u, PE_MAX_UNITS) < 0, "a chunk longer than the FORM refused");

    len = pe_new(fresh, 0xcafe0000UL, 48000);
    CHECK(len == 66, "a new file is 66 bytes");
    n = pe_units(fresh, len, u, PE_MAX_UNITS);
    CHECK(n == 1 && u[0].unit == PE_MUSIC_UNIT && pe_mode(&u[0]) == 0xcafe0000UL && pe_freq(&u[0]) == 48000,
          "a new file: the Music unit only, as asked");
    printf(fails ? "%d FAILED\n" : "all prefsedit tests passed\n", fails);
    return fails ? 1 : 0;
}
