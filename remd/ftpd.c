/* ftpd.c - the FTP half of remd: a small FTP server for OS/2 Warp 3 and later (IBM TCP/IP 3.0+).
 * Runs in its own thread, one client at a time. Any user name; the password is remd's /P: if one is
 * set, otherwise anything. Passive and active (PORT) data connections, binary and ASCII types.
 * Paths: drive letters as /C:/DIR/FILE (C:\DIR\FILE also accepted); "/" lists the drives.
 *
 * SPDX-License-Identifier: BSD-3-Clause   Copyright (c) 2026 csulaguy */
#define INCL_DOS
#define INCL_DOSERRORS
#include <os2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <process.h>

#define AF_INET     2
#define SOCK_STREAM 1
#define SOL_SOCKET  0xFFFF
#define SO_REUSEADDR 0x0004
struct in_sockaddr { unsigned short sin_family, sin_port; unsigned long sin_addr; char sin_zero[8]; };
int _System SOCKET(int, int, int);
int _System BIND(int, void *, int);
int _System LISTEN(int, int);
int _System ACCEPT(int, void *, int *);
int _System CONNECT(int, void *, int);
int _System SEND(int, const void *, int, int);
int _System RECV(int, void *, int, int);
int _System SOCLOSE(int);
int _System SOCK_ERRNO(void);
int _System SELECT(int *, int, int, int, long);
int _System SETSOCKOPT(int, int, int, char *, int);
int _System GETSOCKNAME(int, void *, int *);

static unsigned short hton16(unsigned short v) { return (unsigned short)((v >> 8) | (v << 8)); }

static int fport = 21;
static const char *fpw;
static int cc = -1;                  /* control connection */
static char cwd[CCHMAXPATH];         /* "" = the virtual root (drive list), else e.g. "C:\AIROMON" */
static int binary = 1;
static unsigned long localaddr;      /* our address on the control connection (network order) */
static int pasv = -1;                /* listening data socket after PASV */
static struct in_sockaddr portaddr;  /* after PORT */
static int haveport;
static char rnfr[CCHMAXPATH];
static long restpos;

static int csend(const char *fmt, ...)
{
    char b[600];
    va_list ap;
    int n, k = 0;
    va_start(ap, fmt);
    vsprintf(b, fmt, ap);
    va_end(ap);
    strcat(b, "\r\n");
    n = (int)strlen(b);
    while (k < n) {
        int r = SEND(cc, b + k, n - k, 0);
        if (r <= 0) return -1;
        k += r;
    }
    return 0;
}

static char lbuf[1024];
static int llen, lpos;

static int cline(char *o, int max)
{
    int n = 0;
    for (;;) {
        char c;
        if (lpos >= llen) {
            int s = cc, r = SELECT(&s, 1, 0, 0, 30L * 60 * 1000);
            if (r <= 0) return -1;
            r = RECV(cc, lbuf, sizeof lbuf, 0);
            if (r <= 0) return -1;
            llen = r; lpos = 0;
        }
        c = lbuf[lpos++];
        if (c == '\n') break;
        if (c != '\r' && n < max - 1) o[n++] = c;
    }
    o[n] = 0;
    return n;
}

/* ---------------------------------------------------------------- paths */
/* FTP path (absolute or relative to cwd) -> OS/2 path in out. Returns 0 = file system path,
 * 1 = the virtual root, -1 = bad. */
static int ospath(const char *in, char *out)
{
    char t[CCHMAXPATH * 2], *p, *seg[64];
    int n = 0, i, drv;
    size_t k;
    if (strlen(in) > CCHMAXPATH) return -1;
    strcpy(t, in);
    for (p = t; *p; p++) if (*p == '/') *p = '\\';
    p = t;
    /* "\C:\x" or "C:\x" or "\" or relative */
    if (p[0] == '\\' && isalpha((unsigned char)p[1]) && p[2] == ':') p++;
    if (isalpha((unsigned char)p[0]) && p[1] == ':') {
        drv = toupper((unsigned char)p[0]);
        p += 2;
        sprintf(out, "%c:", drv);
    } else if (p[0] == '\\') {
        out[0] = 0;                 /* absolute from the virtual root */
        if (!p[1]) return 1;
    } else {
        strcpy(out, cwd);           /* relative */
        if (!out[0]) {
            /* relative to the virtual root: first segment must be a drive */
            if (isalpha((unsigned char)p[0]) && (p[1] == ':' || p[1] == 0 || p[1] == '\\')) {
                sprintf(out, "%c:", toupper((unsigned char)p[0]));
                p += p[1] == ':' ? 2 : 1;
            } else if (!*p || !strcmp(p, ".")) return 1;
            else return -1;
        }
    }
    /* collect the existing segments of out after "X:" plus the new ones, then normalize */
    {
        static char work[CCHMAXPATH * 3];
        char *q, *tok;
        strcpy(work, out + 2);
        strcat(work, "\\");
        strcat(work, p);
        drv = out[0];
        for (tok = strtok(work, "\\"); tok; tok = strtok(NULL, "\\")) {
            if (!strcmp(tok, ".") || !*tok) continue;
            if (!strcmp(tok, "..")) {
                if (n) n--;
                else return 1;      /* above a drive's root: the virtual root */
                continue;
            }
            if (n < 64) seg[n++] = tok;
        }
        q = out;
        q += sprintf(q, "%c:", drv);
        if (!n) strcpy(q, "\\");
        for (i = 0; i < n; i++) {
            k = strlen(seg[i]);
            if ((size_t)(q - out) + k + 2 >= CCHMAXPATH) return -1;
            *q++ = '\\';
            memcpy(q, seg[i], k);
            q += k;
            *q = 0;
        }
    }
    return 0;
}

static void ftppath(const char *os, char *o)
{
    char *p;
    if (!os[0]) { strcpy(o, "/"); return; }
    sprintf(o, "/%s", os);
    for (p = o; *p; p++) if (*p == '\\') *p = '/';
    if (strlen(o) > 4 && o[strlen(o) - 1] == '/') o[strlen(o) - 1] = 0;
}

/* ---------------------------------------------------------------- data connection */
static int data_open(void)
{
    int s;
    if (pasv >= 0) {
        struct in_sockaddr a;
        int al = sizeof a, l = pasv, r = SELECT(&l, 1, 0, 0, 30000L);
        if (r <= 0) { SOCLOSE(pasv); pasv = -1; return -1; }
        s = ACCEPT(pasv, &a, &al);
        SOCLOSE(pasv); pasv = -1;
        return s;
    }
    if (haveport) {
        haveport = 0;
        s = SOCKET(AF_INET, SOCK_STREAM, 0);
        if (s < 0) return -1;
        if (CONNECT(s, &portaddr, sizeof portaddr) < 0) { SOCLOSE(s); return -1; }
        return s;
    }
    return -1;
}

static int dsend(int s, const char *b, int n)
{
    while (n > 0) {
        int r = SEND(s, b, n > 16384 ? 16384 : n, 0);
        if (r <= 0) return -1;
        b += r; n -= r;
    }
    return 0;
}

static void do_list(const char *arg, int names_only)
{
    char path[CCHMAXPATH], pat[CCHMAXPATH + 4], line[400];
    static const char *mon[] = { "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec" };
    int s, kind;
    while (*arg == '-') { while (*arg && *arg != ' ') arg++; while (*arg == ' ') arg++; }   /* ls flags */
    kind = ospath(*arg ? arg : ".", path);
    if (kind < 0) { csend("550 No such directory."); return; }
    csend("150 Here comes the listing.");
    if ((s = data_open()) < 0) { csend("425 Can't open the data connection."); return; }
    if (kind == 1) {
        ULONG d, map;
        int i;
        DosQueryCurrentDisk(&d, &map);
        for (i = 2; i < 26; i++) if (map & (1UL << i)) {
            if (names_only) sprintf(line, "%c:\r\n", 'A' + i);
            else sprintf(line, "drwxr-xr-x   1 os2      os2             0 Jan  1 00:00 %c:\r\n", 'A' + i);
            dsend(s, line, (int)strlen(line));
        }
    } else {
        HDIR h = HDIR_CREATE;
        FILEFINDBUF3 f;
        ULONG cnt = 1;
        FILESTATUS3 st;
        strcpy(pat, path);
        if (!DosQueryPathInfo((PSZ)path, FIL_STANDARD, &st, sizeof st) && !(st.attrFile & FILE_DIRECTORY)) ;
        else { if (pat[strlen(pat) - 1] != '\\') strcat(pat, "\\"); strcat(pat, "*"); }
        if (!DosFindFirst((PSZ)pat, &h, FILE_DIRECTORY | FILE_READONLY | FILE_HIDDEN | FILE_SYSTEM | FILE_ARCHIVED,
                          &f, sizeof f, &cnt, FIL_STANDARD)) {
            do {
                if (!strcmp(f.achName, ".") || !strcmp(f.achName, "..")) continue;
                if (names_only) sprintf(line, "%s\r\n", f.achName);
                else sprintf(line, "%c%s   1 os2      os2      %10lu %s %2u %4u %s\r\n",
                             (f.attrFile & FILE_DIRECTORY) ? 'd' : '-',
                             (f.attrFile & FILE_READONLY) ? "r--r--r--" : "rw-r--r--", f.cbFile,
                             mon[(f.fdateLastWrite.month + 11) % 12], f.fdateLastWrite.day,
                             f.fdateLastWrite.year + 1980, f.achName);
                if (dsend(s, line, (int)strlen(line))) break;
                cnt = 1;
            } while (!DosFindNext(h, &f, sizeof f, &cnt));
            DosFindClose(h);
        }
    }
    SOCLOSE(s);
    csend("226 Done.");
}

static void do_retr(const char *arg)
{
    char path[CCHMAXPATH];
    static char buf[16384];
    FILE *f;
    int s;
    size_t n;
    if (ospath(arg, path) != 0 || !(f = fopen(path, "rb"))) { csend("550 Can't open %s.", arg); restpos = 0; return; }
    if (restpos) { fseek(f, restpos, SEEK_SET); restpos = 0; }
    csend("150 Sending %s.", arg);
    if ((s = data_open()) < 0) { fclose(f); csend("425 Can't open the data connection."); return; }
    /* ASCII or binary alike: OS/2 text files already end their lines in CRLF */
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        if (dsend(s, buf, (int)n)) break;
    fclose(f);
    SOCLOSE(s);
    csend("226 Transfer complete.");
}

static void do_stor(const char *arg, int append)
{
    char path[CCHMAXPATH];
    static char buf[16384];
    FILE *f;
    int s, r, ok = 1;
    if (ospath(arg, path) != 0) { csend("553 Bad file name."); return; }
    f = fopen(path, append ? "ab" : (restpos ? "r+b" : "wb"));
    if (!f) { csend("553 Can't write %s.", arg); restpos = 0; return; }
    if (restpos) { fseek(f, restpos, SEEK_SET); restpos = 0; }
    csend("150 Ready for %s.", arg);
    if ((s = data_open()) < 0) { fclose(f); csend("425 Can't open the data connection."); return; }
    while ((r = RECV(s, buf, sizeof buf, 0)) > 0)
        if (fwrite(buf, 1, (size_t)r, f) != (size_t)r) { ok = 0; break; }
    SOCLOSE(s);
    if (fclose(f)) ok = 0;
    if (ok) csend("226 Transfer complete."); else csend("452 Write failed (disk full?).");
}

static void do_pasv(void)
{
    struct in_sockaddr a;
    int al = sizeof a;
    unsigned long ip = localaddr;
    unsigned short p;
    if (pasv >= 0) SOCLOSE(pasv);
    pasv = SOCKET(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    if (pasv < 0 || BIND(pasv, &a, sizeof a) < 0 || LISTEN(pasv, 1) < 0 || GETSOCKNAME(pasv, &a, &al) < 0) {
        if (pasv >= 0) SOCLOSE(pasv);
        pasv = -1;
        csend("425 Can't open a passive port.");
        return;
    }
    p = hton16(a.sin_port);
    csend("227 Entering Passive Mode (%lu,%lu,%lu,%lu,%u,%u).", ip & 255, (ip >> 8) & 255, (ip >> 16) & 255,
          ip >> 24, p >> 8, p & 255);
}

static void do_port(const char *arg)
{
    unsigned h1, h2, h3, h4, p1, p2;
    if (sscanf(arg, "%u,%u,%u,%u,%u,%u", &h1, &h2, &h3, &h4, &p1, &p2) != 6) { csend("501 Bad PORT."); return; }
    memset(&portaddr, 0, sizeof portaddr);
    portaddr.sin_family = AF_INET;
    portaddr.sin_addr = (unsigned long)h1 | ((unsigned long)h2 << 8) | ((unsigned long)h3 << 16) | ((unsigned long)h4 << 24);
    portaddr.sin_port = hton16((unsigned short)(p1 << 8 | p2));
    haveport = 1;
    if (pasv >= 0) { SOCLOSE(pasv); pasv = -1; }
    csend("200 PORT ok.");
}

/* ---------------------------------------------------------------- session */
static void fsession(void)
{
    static char line[CCHMAXPATH + 20], path[CCHMAXPATH], fp[CCHMAXPATH + 4];
    char *arg;
    int logged = 0, user = 0;
    FILESTATUS3 st;
    llen = lpos = 0;
    strcpy(cwd, "C:\\");
    binary = 1; haveport = 0; restpos = 0; rnfr[0] = 0;
    {
        struct in_sockaddr a;
        int al = sizeof a;
        localaddr = GETSOCKNAME(cc, &a, &al) == 0 ? a.sin_addr : 0;
    }
    csend("220 remd FTP on OS/2 ready.");
    while (cline(line, sizeof line) >= 0) {
        arg = line;
        while (*arg && *arg != ' ') { *arg = (char)toupper((unsigned char)*arg); arg++; }
        if (*arg) *arg++ = 0;
        if (!strcmp(line, "USER")) { user = 1; logged = 0; csend("331 Password, please (anything goes%s).", fpw && *fpw ? " but remd's /P:" : ""); continue; }
        if (!strcmp(line, "PASS")) {
            if (!user) { csend("503 USER first."); continue; }
            if (fpw && *fpw && strcmp(arg, fpw)) { csend("530 Wrong password."); continue; }
            logged = 1; csend("230 Logged in."); continue;
        }
        if (!strcmp(line, "QUIT")) { csend("221 Bye."); return; }
        if (!strcmp(line, "NOOP")) { csend("200 Ok."); continue; }
        if (!strcmp(line, "SYST")) { csend("215 UNIX Type: L8"); continue; }
        if (!strcmp(line, "FEAT")) { csend("211-Features:"); csend(" SIZE"); csend(" REST STREAM"); csend(" PASV"); csend("211 End"); continue; }
        if (!logged) { csend("530 Log in first."); continue; }
        if (!strcmp(line, "PWD") || !strcmp(line, "XPWD")) { ftppath(cwd, fp); csend("257 \"%s\" is the current directory.", fp); }
        else if (!strcmp(line, "CWD") || !strcmp(line, "XCWD") || !strcmp(line, "CDUP") || !strcmp(line, "XCUP")) {
            int k = (!strcmp(line, "CDUP") || !strcmp(line, "XCUP")) ? ospath("..", path) : ospath(arg, path);
            if (k == 1) { cwd[0] = 0; csend("250 Ok."); }
            else if (k == 0 && (strlen(path) == 3 || (!DosQueryPathInfo((PSZ)path, FIL_STANDARD, &st, sizeof st) && (st.attrFile & FILE_DIRECTORY)))) {
                if (strlen(path) == 3) {
                    ULONG d, map;
                    DosQueryCurrentDisk(&d, &map);
                    if (!(map & (1UL << (path[0] - 'A')))) { csend("550 No such drive."); continue; }
                }
                strcpy(cwd, path); csend("250 Ok.");
            } else csend("550 No such directory.");
        }
        else if (!strcmp(line, "TYPE")) { binary = toupper((unsigned char)arg[0]) != 'A'; csend("200 Type %s.", binary ? "I" : "A"); }
        else if (!strcmp(line, "MODE") || !strcmp(line, "STRU")) csend("200 Ok.");
        else if (!strcmp(line, "PASV")) do_pasv();
        else if (!strcmp(line, "PORT")) do_port(arg);
        else if (!strcmp(line, "LIST")) do_list(arg, 0);
        else if (!strcmp(line, "NLST")) do_list(arg, 1);
        else if (!strcmp(line, "RETR")) do_retr(arg);
        else if (!strcmp(line, "STOR")) do_stor(arg, 0);
        else if (!strcmp(line, "APPE")) do_stor(arg, 1);
        else if (!strcmp(line, "REST")) { restpos = atol(arg); csend("350 Restarting at %ld.", restpos); }
        else if (!strcmp(line, "SIZE")) {
            if (ospath(arg, path) == 0 && !DosQueryPathInfo((PSZ)path, FIL_STANDARD, &st, sizeof st) && !(st.attrFile & FILE_DIRECTORY))
                csend("213 %lu", st.cbFile);
            else csend("550 No such file.");
        }
        else if (!strcmp(line, "DELE")) {
            if (ospath(arg, path) == 0 && !DosDelete((PSZ)path)) csend("250 Deleted."); else csend("550 Can't delete %s.", arg);
        }
        else if (!strcmp(line, "MKD") || !strcmp(line, "XMKD")) {
            if (ospath(arg, path) == 0 && !DosCreateDir((PSZ)path, NULL)) { ftppath(path, fp); csend("257 \"%s\" created.", fp); }
            else csend("550 Can't create %s.", arg);
        }
        else if (!strcmp(line, "RMD") || !strcmp(line, "XRMD")) {
            if (ospath(arg, path) == 0 && !DosDeleteDir((PSZ)path)) csend("250 Removed."); else csend("550 Can't remove %s.", arg);
        }
        else if (!strcmp(line, "RNFR")) {
            if (ospath(arg, rnfr) == 0) csend("350 Ready for RNTO."); else { rnfr[0] = 0; csend("550 Bad name."); }
        }
        else if (!strcmp(line, "RNTO")) {
            if (rnfr[0] && ospath(arg, path) == 0 && !DosMove((PSZ)rnfr, (PSZ)path)) csend("250 Renamed."); else csend("550 Can't rename.");
            rnfr[0] = 0;
        }
        else if (!strcmp(line, "SITE")) csend("202 Use remd's command port for that.");
        else csend("502 %s not implemented.", line);
    }
}

static void ftp_thread(void *arg)
{
    int ls, one = 1, i;
    struct in_sockaddr sa;
    (void)arg;
    for (i = 0;; i++) {
        ls = SOCKET(AF_INET, SOCK_STREAM, 0);
        if (ls >= 0) {
            SETSOCKOPT(ls, SOL_SOCKET, SO_REUSEADDR, (char *)&one, sizeof one);
            memset(&sa, 0, sizeof sa);
            sa.sin_family = AF_INET;
            sa.sin_port = hton16((unsigned short)fport);
            if (BIND(ls, &sa, sizeof sa) == 0) break;
            SOCLOSE(ls);
        }
        if (i == 0) {
            printf("remd: FTP port %d is taken (IBM's ftpd running?), retrying every 5 s\n", fport);
            fflush(stdout);
        }
        DosSleep(5000);
    }
    LISTEN(ls, 2);
    printf("remd: FTP listening on port %d\n", fport);
    fflush(stdout);
    for (;;) {
        struct in_sockaddr from;
        int fl = sizeof from;
        unsigned long a;
        cc = ACCEPT(ls, &from, &fl);
        if (cc < 0) { DosSleep(1000); continue; }
        a = from.sin_addr;
        printf("remd: FTP connection from %lu.%lu.%lu.%lu\n", a & 255, (a >> 8) & 255, (a >> 16) & 255, a >> 24);
        fflush(stdout);
        fsession();
        if (pasv >= 0) { SOCLOSE(pasv); pasv = -1; }
        SOCLOSE(cc);
        cc = -1;
    }
}

void ftpd_start(int port, const char *pw)
{
    fport = port;
    fpw = pw;
    _beginthread(ftp_thread, NULL, 32768, NULL);
}
