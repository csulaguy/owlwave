/* remd.c - tiny LAN remote-command server for OS/2 Warp 3 and later (IBM TCP/IP 3.0+).
 *
 *   remd [/PORT:n] [/FTP:n] [/P:password]   commands on 2323, FTP on 21 (/FTP:0 = no FTP), no password
 *
 * One client at a time. Line protocol (client -> server lines end in \n):
 *   PASS <pw>                    only when started with /P:
 *   RUN <timeout_s> <cmdline>    runs  CMD /C cmdline  (stdin = NUL, stdout+stderr to the client)
 *                                -> "O <n>\n"<n bytes> ...  then  "X <rc>\n"   (rc -1 = killed by timeout)
 *   PUT <size> <path>            followed by <size> bytes          -> "OK\n" | "ERR msg\n"
 *   GET <path>                   -> "OK <size>\n"<bytes> | "ERR msg\n"
 *   REBOOT                       -> "OK\n", then flushes the disks and restarts the machine
 *   QUIT
 * LAN use only: anyone who can reach the port can run anything.
 *
 * SPDX-License-Identifier: BSD-3-Clause   Copyright (c) 2026 csulaguy */
#define INCL_DOS
#define INCL_DOSERRORS
#include <os2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <process.h>
#include <stdarg.h>

#define VERSION "1.1"

void ftpd_start(int port, const char *pw);     /* ftpd.c */

/* ---------------------------------------------------------------- IBM TCP/IP 3.0+ (4.3BSD layout) */
#define AF_INET     2
#define SOCK_STREAM 1
#define SOL_SOCKET  0xFFFF
#define SO_REUSEADDR 0x0004
struct in_sockaddr { unsigned short sin_family, sin_port; unsigned long sin_addr; char sin_zero[8]; };
int _System SOCK_INIT(void);
int _System SOCKET(int, int, int);
int _System BIND(int, void *, int);
int _System LISTEN(int, int);
int _System ACCEPT(int, void *, int *);
int _System SEND(int, const void *, int, int);
int _System RECV(int, void *, int, int);
int _System SOCLOSE(int);
int _System SOCK_ERRNO(void);
int _System SELECT(int *, int, int, int, long);
int _System SETSOCKOPT(int, int, int, char *, int);

static unsigned short hton16(unsigned short v) { return (unsigned short)((v >> 8) | (v << 8)); }

static int cs = -1;                  /* the client socket */
static char password[64];

/* ---------------------------------------------------------------- socket helpers */
static int sendall(const void *p, int n)
{
    const char *b = (const char *)p;
    while (n > 0) {
        int r = SEND(cs, b, n > 16384 ? 16384 : n, 0);
        if (r <= 0) return -1;
        b += r; n -= r;
    }
    return 0;
}

static int sendf(const char *fmt, ...)
{
    char b[400];
    va_list ap;
    va_start(ap, fmt);
    vsprintf(b, fmt, ap);
    va_end(ap);
    return sendall(b, (int)strlen(b));
}

static char rbuf[4096];
static int rlen, rpos;

/* idle clients are dropped after 15 minutes */
static int fill(void)
{
    int s = cs, r;
    r = SELECT(&s, 1, 0, 0, 15L * 60 * 1000);
    if (r <= 0) return -1;
    r = RECV(cs, rbuf, sizeof rbuf, 0);
    if (r <= 0) return -1;
    rlen = r; rpos = 0;
    return 0;
}

static int rdline(char *o, int max)
{
    int n = 0;
    for (;;) {
        char c;
        if (rpos >= rlen && fill()) return -1;
        c = rbuf[rpos++];
        if (c == '\n') break;
        if (c != '\r' && n < max - 1) o[n++] = c;
    }
    o[n] = 0;
    return n;
}

static int getbytes(char *o, long n, FILE *f)
{
    while (n > 0) {
        int k;
        if (rpos >= rlen && fill()) return -1;
        k = rlen - rpos;
        if (k > n) k = (int)n;
        if (f) { if (fwrite(rbuf + rpos, 1, k, f) != (size_t)k) f = NULL, o = NULL; }
        else if (o) { memcpy(o, rbuf + rpos, k); o += k; }
        rpos += k; n -= k;
    }
    return 0;
}

/* ---------------------------------------------------------------- RUN */
static volatile PID runpid;
static volatile ULONG deadline;      /* ms since boot, 0 = none */
static volatile int killed, running;

static ULONG now_ms(void)
{
    ULONG t;
    DosQuerySysInfo(QSV_MS_COUNT, QSV_MS_COUNT, &t, sizeof t);
    return t;
}

static void watchdog(void *arg)
{
    (void)arg;
    for (;;) {
        DosSleep(250);
        if (running && deadline && (long)(now_ms() - deadline) >= 0 && runpid) {
            killed = 1;
            DosKillProcess(DKP_PROCESSTREE, runpid);
            deadline = 0;
        }
    }
}

static void do_run(char *arg)
{
    char *sp, args[1100], fail[128], *comspec;
    HFILE hr, hw, s0 = (HFILE)-1, s1 = (HFILE)-1, s2 = (HFILE)-1, nul, h;
    ULONG act, got, timeout;
    RESULTCODES res;
    PID pid;
    APIRET rc;
    static char buf[4096];
    timeout = strtoul(arg, &sp, 10);
    while (*sp == ' ') sp++;
    if (!*sp) { sendf("X 1\n"); return; }
    if (DosScanEnv((PSZ)"COMSPEC", (PSZ *)&comspec)) comspec = "CMD.EXE";
    sprintf(args, "%s%c/c %s%c%c", comspec, 0, sp, 0, 0);
    if (DosCreatePipe(&hr, &hw, 8192)) { sendf("O 20\npipe creation fail\nX 1\n"); return; }
    DosSetFHState(hr, OPEN_FLAGS_NOINHERIT);
    DosOpen((PSZ)"NUL", &nul, &act, 0, 0, OPEN_ACTION_OPEN_IF_EXISTS, OPEN_ACCESS_READONLY | OPEN_SHARE_DENYNONE, NULL);
    /* the child inherits 0/1/2: point them at NUL and the pipe, then put ours back */
    DosDupHandle(0, &s0); DosDupHandle(1, &s1); DosDupHandle(2, &s2);
    DosSetFHState(s0, OPEN_FLAGS_NOINHERIT); DosSetFHState(s1, OPEN_FLAGS_NOINHERIT); DosSetFHState(s2, OPEN_FLAGS_NOINHERIT);
    h = 0; DosDupHandle(nul, &h);
    h = 1; DosDupHandle(hw, &h);
    h = 2; DosDupHandle(hw, &h);
    /* only 0/1/2 may reach the child: an extra inherited copy of the pipe's write end would keep
     * it open in anything the command detaches, and RUN would never see EOF */
    DosClose(hw); DosClose(nul);
    killed = 0;
    rc = DosExecPgm((PSZ)fail, sizeof fail, EXEC_ASYNCRESULT, (PSZ)args, NULL, &res, (PSZ)comspec);
    h = 0; DosDupHandle(s0, &h);
    h = 1; DosDupHandle(s1, &h);
    h = 2; DosDupHandle(s2, &h);
    DosClose(s0); DosClose(s1); DosClose(s2);   /* the child now holds the only write ends */
    if (rc) {
        DosClose(hr);
        sprintf(buf, "cannot start %s (rc %lu)\n", comspec, rc);
        sendf("O %d\n", (int)strlen(buf)); sendall(buf, (int)strlen(buf)); sendf("X 1\n");
        return;
    }
    runpid = res.codeTerminate;
    deadline = timeout ? now_ms() + timeout * 1000 : 0;
    running = 1;
    for (;;) {
        if (DosRead(hr, buf, sizeof buf, &got) || !got) break;
        if (sendf("O %lu\n", got) || sendall(buf, (int)got)) {
            /* client gone: stop the command */
            DosKillProcess(DKP_PROCESSTREE, runpid);
            killed = 1;
            break;
        }
    }
    DosClose(hr);
    DosWaitChild(DCWA_PROCESS, DCWW_WAIT, &res, &pid, runpid);
    running = 0; deadline = 0; runpid = 0;
    sendf("X %ld\n", killed ? -1L : (long)res.codeResult);
}

/* ---------------------------------------------------------------- files, reboot */
static void do_put(char *arg)
{
    char *path;
    long size = strtol(arg, &path, 10);
    FILE *f;
    while (*path == ' ') path++;
    f = *path ? fopen(path, "wb") : NULL;
    if (getbytes(NULL, size, f)) { if (f) fclose(f); return; }
    if (!f) { sendf("ERR cannot write %s\n", path); return; }
    if (fclose(f)) { sendf("ERR write failed (disk full?)\n"); return; }
    sendf("OK\n");
}

static void do_get(char *path)
{
    FILE *f = fopen(path, "rb");
    long size;
    static char buf[16384];
    size_t n;
    if (!f) { sendf("ERR cannot read %s\n", path); return; }
    fseek(f, 0, SEEK_END); size = ftell(f); fseek(f, 0, SEEK_SET);
    sendf("OK %ld\n", size);
    while (size > 0 && (n = fread(buf, 1, size > (long)sizeof buf ? sizeof buf : (size_t)size, f)) > 0) {
        if (sendall(buf, (int)n)) break;
        size -= (long)n;
    }
    while (size-- > 0) { char z = 0; if (sendall(&z, 1)) break; }   /* file shrank: keep the framing */
    fclose(f);
}

static void do_reboot(void)
{
    HFILE h;
    ULONG act;
    printf("remd: reboot requested\n");
    fflush(stdout);
    sendf("OK\n");
    SOCLOSE(cs);
    DosSleep(500);
    if (DosOpen((PSZ)"DOS$", &h, &act, 0, 0, OPEN_ACTION_OPEN_IF_EXISTS, OPEN_ACCESS_READWRITE | OPEN_SHARE_DENYNONE, NULL)) {
        printf("remd: cannot open DOS$ (DOS.SYS not loaded?)\n");
        return;
    }
    DosShutdown(0);
    DosDevIOCtl(h, 0xD5, 0xAB, NULL, 0, NULL, NULL, 0, NULL);
}

/* ---------------------------------------------------------------- session */
static void session(void)
{
    static char line[1200];
    int authed = password[0] == 0;
    rlen = rpos = 0;
    sendf("REMD %s%s\n", VERSION, authed ? "" : " PASS");
    while (rdline(line, sizeof line) >= 0) {
        if (!strncmp(line, "PASS ", 5)) {
            if (!password[0] || !strcmp(line + 5, password)) { authed = 1; sendf("OK\n"); }
            else { sendf("ERR bad password\n"); DosSleep(2000); return; }
        } else if (!authed) { sendf("ERR password first\n"); return; }
        else if (!strncmp(line, "RUN ", 4)) do_run(line + 4);
        else if (!strncmp(line, "PUT ", 4)) do_put(line + 4);
        else if (!strncmp(line, "GET ", 4)) do_get(line + 4);
        else if (!strcmp(line, "REBOOT")) { do_reboot(); return; }
        else if (!strcmp(line, "QUIT")) return;
        else sendf("ERR unknown command\n");
    }
}

int main(int argc, char **argv)
{
    int ls, i, port = 2323, ftpport = 21, one = 1;
    struct in_sockaddr sa;
    for (i = 1; i < argc; i++) {
        if (!strnicmp(argv[i], "/PORT:", 6) || !strnicmp(argv[i], "-PORT:", 6)) port = atoi(argv[i] + 6);
        else if (!strnicmp(argv[i], "/FTP:", 5) || !strnicmp(argv[i], "-FTP:", 5)) ftpport = atoi(argv[i] + 5);
        else if (!strnicmp(argv[i], "/P:", 3) || !strnicmp(argv[i], "-P:", 3)) strncpy(password, argv[i] + 3, sizeof password - 1);
        else { printf("usage: remd [/PORT:n] [/FTP:n] [/P:password]\n"); return 1; }
    }
    /* started from RUN= in CONFIG.SYS, TCP/IP may not be up yet: keep trying */
    for (i = 0; SOCK_INIT(); i++) {
        if (i == 0) { printf("remd: waiting for TCP/IP...\n"); fflush(stdout); }
        DosSleep(5000);
    }
    if (ftpport) ftpd_start(ftpport, password);
    for (i = 0;; i++) {
        ls = SOCKET(AF_INET, SOCK_STREAM, 0);
        if (ls >= 0) {
            SETSOCKOPT(ls, SOL_SOCKET, SO_REUSEADDR, (char *)&one, sizeof one);
            memset(&sa, 0, sizeof sa);
            sa.sin_family = AF_INET;
            sa.sin_port = hton16((unsigned short)port);
            if (BIND(ls, &sa, sizeof sa) == 0) break;
            SOCLOSE(ls);
        }
        if (i == 0) { printf("remd: can't listen on port %d yet (%d), retrying\n", port, SOCK_ERRNO()); fflush(stdout); }
        DosSleep(5000);
    }
    LISTEN(ls, 2);
    _beginthread(watchdog, NULL, 16384, NULL);
    printf("remd %s listening on port %d%s\n", VERSION, port, password[0] ? " (password set)" : " (NO PASSWORD - LAN only!)");
    fflush(stdout);
    for (;;) {
        struct in_sockaddr from;
        int fl = sizeof from;
        unsigned long a;
        cs = ACCEPT(ls, &from, &fl);
        if (cs < 0) { DosSleep(1000); continue; }
        a = from.sin_addr;
        printf("remd: connection from %lu.%lu.%lu.%lu\n", a & 255, (a >> 8) & 255, (a >> 16) & 255, a >> 24);
        fflush(stdout);
        session();
        SOCLOSE(cs);
        cs = -1;
    }
}
