/*
 * Ambiance - is there a newer release (update.c): the version compared,
 * GitHub's release API and Aminet's readme read. Plain C, host-tested
 * (tests/update_host.c); the asking, the download and the installer are
 * main.c's (Settings > General > Updates).
 */
#ifndef AMB_UPDATE_H
#define AMB_UPDATE_H

#define UPD_REPO        "luvwagn/Ambiance"
#define UPD_API_HOST    "api.github.com"
#define UPD_API_PATH    "/repos/" UPD_REPO "/releases/latest"
#define UPD_AMINET_HOST "aminet.net"
#define UPD_AMINET_README "/mus/play/AmbianceMC.readme"
#define UPD_AMINET_LHA  "http://aminet.net/mus/play/AmbianceMC.lha"

struct UpdInfo {
    char version[32];       /* "1.0.1": the newest release's, "" not found */
    char date[12];          /* "2026-12-31", "" not known */
    char url[300];          /* its archive (http or https), "" none */
    char notes[1600];       /* its release notes, plain text, "" none */
};

/* Versions compared: "1.0.1", "v1.0.1", "1.0.0-3-gabcdef-dirty" (a build
 * after 1.0.0 counts as 1.0.0), "1.1.0-beta1" (before 1.1.0). < 0 a older,
 * 0 the same, > 0 a newer. */
int upd_vercmp(const char *a, const char *b);

/* GitHub's /releases/latest answer (JSON) read into u: tag_name, the date
 * of published_at, the release archive among its assets (ambiance-*.lha,
 * else AmbianceMC.lha) and its notes as plain text. FALSE: no tag_name. */
int upd_from_github(const char *json, struct UpdInfo *u);

/* Aminet's readme (mus/play/AmbianceMC.readme) read into u: its
 * "Version:" line; the archive is Aminet's. FALSE: no Version line. */
int upd_from_aminet(const char *readme, struct UpdInfo *u);

/* An URL split: http or https, host, port (0 the scheme's), path. */
int upd_split_url(const char *url, int *tls, char *host, int hmax, int *port, char *path, int pmax);

/* Markdown (GitHub's release notes) to plain text: "**", "`", "## " and
 * links dropped, "- " kept, at most max bytes (cut at a line). */
void upd_plain(const char *md, char *out, int max);

#endif
