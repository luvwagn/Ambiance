/* Host test of update.c: versions compared, GitHub's and Aminet's answers read. */
#include "../src/update.h"
#include <stdio.h>
#include <string.h>

static int fails;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char gh[] =
    "{\"url\":\"https://api.github.com/repos/luvwagn/Ambiance/releases/1\",\"tag_name\":\"v1.0.1\","
    "\"name\":\"Ambiance 1.0.1\",\"draft\":false,\"prerelease\":false,"
    "\"published_at\":\"2027-01-15T21:03:12Z\",\"assets\":["
    "{\"name\":\"AmbianceMC.lha\",\"browser_download_url\":"
    "\"https://github.com/luvwagn/Ambiance/releases/download/v1.0.1/AmbianceMC.lha\"},"
    "{\"name\":\"ambiance-1.0.1.lha\",\"browser_download_url\":"
    "\"https://github.com/luvwagn/Ambiance/releases/download/v1.0.1/ambiance-1.0.1.lha\"}],"
    "\"body\":\"Ambiance 1.0.1 fixes things.\\r\\n\\r\\n## Fixed\\r\\n- **FLAC** with an ID3v2 "
    "tag plays.\\r\\n- See [the issue](https://github.com/x/y/issues/36) \\u2014 `flac_io`.\\r\\n"
    "* Caf\\u00e9 \\\"quoted\\\"\"}";

static const char readme[] =
    "Short:        Media centre: music, pictures, video\n"
    "Author:       Brian King\n"
    "Uploader:     someone\n"
    "Type:         mus/play\n"
    "Version:      1.0.0\n"
    "Architecture: m68k-amigaos >= 3.0.0\n"
    "\n"
    "Version: 9.9.9 (in the text: not the header's)\n";

int main(void)
{
    struct UpdInfo u;
    char host[80], path[200];
    int tls, port;

    CHECK(upd_vercmp("1.0.0", "1.0.0") == 0);
    CHECK(upd_vercmp("v1.0.1", "1.0.0") > 0);
    CHECK(upd_vercmp("1.0.0", "1.0.1") < 0);
    CHECK(upd_vercmp("1.0.0-3-gabcdef-dirty", "1.0.0") == 0);
    CHECK(upd_vercmp("1.0.0-3-gabcdef", "1.0.1") < 0);
    CHECK(upd_vercmp("1.1.0-beta1", "1.1.0") < 0);
    CHECK(upd_vercmp("1.1.0-rc2", "1.0.9") > 0);
    CHECK(upd_vercmp("0.9.10", "0.9.9") > 0);
    CHECK(upd_vercmp("1.0", "1.0.0") == 0);
    CHECK(upd_vercmp("2.0.0", "10.0.0") < 0);

    CHECK(upd_from_github(gh, &u));
    CHECK(!strcmp(u.version, "1.0.1"));
    CHECK(!strcmp(u.date, "2027-01-15"));
    CHECK(!strcmp(u.url, "https://github.com/luvwagn/Ambiance/releases/download/v1.0.1/ambiance-1.0.1.lha"));
    printf("notes: [%s]\n", u.notes);
    CHECK(strstr(u.notes, "Ambiance 1.0.1 fixes things.\n\nFixed\n- FLAC with an ID3v2 tag plays.") == u.notes);
    CHECK(strstr(u.notes, "- See the issue - flac_io.") != NULL);
    CHECK(strstr(u.notes, "- Caf\xe9 \"quoted\"") != NULL);
    CHECK(!strchr(u.notes, '\r') && !strstr(u.notes, "**") && !strchr(u.notes, '`'));

    /* only AmbianceMC.lha: that one */
    {
        static const char g2[] = "{\"tag_name\":\"v1.0.2\",\"assets\":[{\"browser_download_url\":"
                                 "\"https://x/AmbianceMC.lha\"}],\"body\":null}";
        CHECK(upd_from_github(g2, &u) && !strcmp(u.url, "https://x/AmbianceMC.lha") && !u.notes[0]);
    }
    CHECK(!upd_from_github("{\"message\":\"Not Found\"}", &u));
    CHECK(!upd_from_github("", &u));

    CHECK(upd_from_aminet(readme, &u));
    CHECK(!strcmp(u.version, "1.0.0"));
    CHECK(!strcmp(u.url, UPD_AMINET_LHA));
    CHECK(!upd_from_aminet("<html>404</html>\n", &u));

    CHECK(upd_split_url("https://github.com/luvwagn/Ambiance/releases/download/v1.0.1/a.lha", &tls, host,
                        sizeof(host), &port, path, sizeof(path)));
    CHECK(tls == 1 && port == 0 && !strcmp(host, "github.com") &&
          !strcmp(path, "/luvwagn/Ambiance/releases/download/v1.0.1/a.lha"));
    CHECK(upd_split_url("http://aminet.net:8080", &tls, host, sizeof(host), &port, path, sizeof(path)));
    CHECK(tls == 0 && port == 8080 && !strcmp(host, "aminet.net") && !strcmp(path, "/"));
    CHECK(!upd_split_url("ftp://x/y", &tls, host, sizeof(host), &port, path, sizeof(path)));

    {
        /* cut at a whole line */
        char out[40];
        upd_plain("one line here\nsecond line is long enough\nthird", out, sizeof(out));
        CHECK(!strcmp(out, "one line here"));
    }

    if (fails)
        printf("%d failed\n", fails);
    else
        printf("update: all passed\n");
    return fails != 0;
}
