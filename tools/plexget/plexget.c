/* plexget: one GET from the Plex server Ambiance uses, its body to stdout.
 *   plexget PATH        e.g. plexget "/search?query=Show%20Your%20Bones"
 * The server and token come from ENV:Ambiance/PlexServer ("address:port")
 * and ENV:Ambiance/PlexToken; the token goes in a header, never printed.
 * A test tool (not shipped). MIT, (c) 2026 Brian King. */
#include <exec/types.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/bsdsocket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

struct Library *SocketBase;

int main(int argc, char **argv)
{
    char server[128], token[128], host[128], req[1200];
    static char buf[4096];
    struct sockaddr_in sa;
    struct hostent *h;
    char *colon;
    long s, n, port = 32400, sent, len;
    int rc = 20, in_head = 1, hl = 0;
    static char head[4096];
    if (argc < 2) {
        printf("usage: plexget PATH\n");
        return 10;
    }
    if (GetVar((STRPTR)"Ambiance/PlexServer", (STRPTR)server, sizeof(server), 0) <= 0) {
        printf("plexget: ENV:Ambiance/PlexServer is not set\n");
        return 20;
    }
    token[0] = 0;
    GetVar((STRPTR)"Ambiance/PlexToken", (STRPTR)token, sizeof(token), 0);
    strncpy(host, server, sizeof(host) - 1);
    host[sizeof(host) - 1] = 0;
    if ((colon = strrchr(host, ':'))) {
        *colon = 0;
        port = atol(colon + 1);
    }
    if (!(SocketBase = OpenLibrary((STRPTR)"bsdsocket.library", 4))) {
        printf("plexget: no TCP/IP stack\n");
        return 20;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    if ((sa.sin_addr.s_addr = inet_addr((STRPTR)host)) == 0xffffffffUL) {
        if (!(h = gethostbyname((STRPTR)host))) {
            printf("plexget: %s not found\n", host);
            goto out;
        }
        memcpy(&sa.sin_addr, h->h_addr, 4);
    }
    if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0)
        goto out;
    if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        printf("plexget: could not connect to %s:%ld\n", host, port);
        CloseSocket(s);
        goto out;
    }
    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s:%ld\r\nAccept: application/xml\r\n"
             "X-Plex-Client-Identifier: plexget-test\r\n%s%s%s\r\n",
             argv[1], host, port, token[0] ? "X-Plex-Token: " : "", token, token[0] ? "\r\n" : "");
    len = (long)strlen(req);
    for (sent = 0; sent < len; sent += n)
        if ((n = send(s, (UBYTE *)req + sent, len - sent, 0)) <= 0)
            break;
    memset(req, 0, sizeof(req));            /* (the token gone from memory) */
    while ((n = recv(s, (UBYTE *)buf, sizeof(buf), 0)) > 0) {
        char *p = buf;
        if (in_head) {
            /* the status line kept, the rest of the head dropped */
            long i;
            for (i = 0; i < n && in_head; i++) {
                if (hl < (int)sizeof(head) - 1)
                    head[hl++] = buf[i];
                if (hl >= 4 && !memcmp(head + hl - 4, "\r\n\r\n", 4)) {
                    char *e = strchr(head, '\r');
                    if (e)
                        *e = 0;
                    fprintf(stderr, "%s\n", head);
                    in_head = 0;
                    p = buf + i + 1;
                    n -= i + 1;
                }
            }
            if (in_head)
                continue;
        }
        fwrite(p, 1, (size_t)n, stdout);
    }
    CloseSocket(s);
    rc = 0;
out:
    CloseLibrary(SocketBase);
    return rc;
}
