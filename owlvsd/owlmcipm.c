/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlmcipm.c - a FOREGROUND PM MCI tester. Unlike mciplay.exe (which runs
 * detached under remd and so is never the active audio instance -> play fails
 * "Instance inactive"), this creates a real PM window, takes focus, and only
 * then drives mciSendString: open -> play -> status -> close. Every result is
 * appended to C:\OWLWAVE\MCIPM.LOG so we can read it over the net, and the VSD
 * trace in OWLVSD.LOG then shows the genuine play-time path (DDCMD, etc.).
 * Launch it from the desktop (double-click) so it is the foreground app. */

#define INCL_WIN
#define INCL_DOS
#define INCL_MCIOS2
#define INCL_MMIOOS2
#include <os2.h>
#include <os2me.h>

#define WMU_RUN   (WM_USER + 1)

static void logline( const char *s )
{
    HFILE h; ULONG act, dummy;
    if( DosOpen( (PSZ)"C:\\OWLWAVE\\MCIPM.LOG", &h, &act, 0L, FILE_NORMAL,
                 OPEN_ACTION_OPEN_IF_EXISTS | OPEN_ACTION_CREATE_IF_NEW,
                 OPEN_ACCESS_WRITEONLY | OPEN_SHARE_DENYNONE, 0L ) )
        return;
    DosSetFilePtr( h, 0L, FILE_END, &dummy );
    { const char *p = s; ULONG n = 0; while( p[n] ) n++;
      DosWrite( h, (PVOID)s, n, &act ); }
    DosWrite( h, (PVOID)"\r\n", 2, &act );
    DosClose( h );
}

/* run one mci string command, log "cmd -> rc [ret] [err]" */
static ULONG mci( const char *cmd )
{
    char ret[128], err[128], line[384];
    ULONG rc, i = 0, j;
    const char *p;

    ret[0] = 0;
    rc = mciSendString( (PSZ)cmd, (PSZ)ret, sizeof ret, (HWND)0, 0 );

    p = cmd;        while( *p && i < 200 ) line[i++] = *p++;
    line[i++] = ' '; line[i++] = '-'; line[i++] = '>'; line[i++] = ' ';
    line[i++] = 'r'; line[i++] = 'c'; line[i++] = '=';
    {   /* decimal rc */
        char tmp[16]; int k = 0; ULONG v = rc;
        if( !v ) tmp[k++] = '0';
        while( v ) { tmp[k++] = (char)('0' + (v % 10)); v /= 10; }
        while( k ) line[i++] = tmp[--k];
    }
    line[i++] = ' '; line[i++] = '[';
    p = ret; while( *p && i < 330 ) line[i++] = *p++;
    line[i++] = ']';
    if( rc ) {
        err[0] = 0;
        mciGetErrorString( rc, (PSZ)err, sizeof err );
        line[i++] = ' '; line[i++] = '{';
        p = err; while( *p && i < 370 ) line[i++] = *p++;
        line[i++] = '}';
    }
    line[i] = 0;
    (void)j;  /* silence unused */
    logline( line );
    return rc;
}

static void runseq( const char *wav )
{
    char open[256], ret[64], line[96]; ULONG i = 0; const char *p;
    ULONG rc; USHORT devid; MCI_GENERIC_PARMS gp;

    p = "open \""; while( *p ) open[i++] = *p++;
    p = wav;       while( *p ) open[i++] = *p++;
    p = "\" alias w shareable wait";  while( *p ) open[i++] = *p++;
    open[i] = 0;

    logline( "=== owlmcipm run (foreground, has focus) ===" );
    ret[0] = 0;
    rc = mciSendString( (PSZ)open, (PSZ)ret, sizeof ret, (HWND)0, 0 );
    { char l[320]; ULONG k=0; p=open; while(*p&&k<250)l[k++]=*p++;
      p=" -> rc="; while(*p)l[k++]=*p++;
      { char t[12]; int m=0; ULONG v=rc; if(!v)t[m++]='0'; while(v){t[m++]=(char)('0'+v%10);v/=10;} while(m)l[k++]=t[--m]; }
      l[k++]=' '; l[k++]='['; p=ret; while(*p&&k<310)l[k++]=*p++; l[k++]=']'; l[k]=0;
      logline(l); }
    if( rc ) { logline( "=== done (open failed) ===" ); return; }

    /* parse device id from the open return string ("1") */
    devid = 0; p = ret; while( *p==' ' ) p++;
    while( *p>='0' && *p<='9' ) { devid = (USHORT)(devid*10 + (*p - '0')); p++; }

    /* become the ACTIVE instance - a shareable open is inactive until acquired,
       and play fails "Instance inactive" otherwise. */
    gp.hwndCallback = 0;
    rc = mciSendCommand( devid, MCI_ACQUIREDEVICE,
                         MCI_WAIT | MCI_ACQUIRE_QUEUE,
                         (PVOID)&gp, 0 );
    { ULONG k=0; p="acquire (msg23) -> rc="; while(*p)line[k++]=*p++;
      { char t[12]; int m=0; ULONG v=rc; if(!v)t[m++]='0'; while(v){t[m++]=(char)('0'+v%10);v/=10;} while(m)line[k++]=t[--m]; }
      line[k]=0; logline(line); }

    mci( "play w wait" );
    mci( "status w position" );
    mci( "close w wait" );
    logline( "=== done ===" );
}

static char g_wav[256];

MRESULT EXPENTRY ClientProc( HWND hwnd, ULONG msg, MPARAM mp1, MPARAM mp2 )
{
    switch( msg ) {
    case WM_CREATE:
        WinPostMsg( hwnd, WMU_RUN, 0, 0 );   /* defer until window is up */
        return (MRESULT)FALSE;
    case WMU_RUN:
        runseq( g_wav );
        WinPostMsg( hwnd, WM_QUIT, 0, 0 );
        return (MRESULT)0;
    }
    return WinDefWindowProc( hwnd, msg, mp1, mp2 );
}

int main( int argc, char **argv )
{
    HAB   hab;
    HMQ   hmq;
    HWND  hwndFrame, hwndClient;
    QMSG  qmsg;
    ULONG fl = FCF_TITLEBAR | FCF_SYSMENU | FCF_SIZEBORDER | FCF_MINMAX |
               FCF_TASKLIST;
    const char *w = (argc > 1) ? argv[1] : "C:\\OWLWAVE\\TEST.WAV";
    ULONG i = 0;
    while( w[i] && i < 255 ) { g_wav[i] = w[i]; i++; }  g_wav[i] = 0;

    logline( "owlmcipm: started, about to init PM" );
    hab = WinInitialize( 0 );
    hmq = WinCreateMsgQueue( hab, 0 );
    if( !hmq ) {              /* launched from a non-PM (detached) context */
        logline( "owlmcipm: no PM msg queue - running MCI anyway (will likely be inactive)" );
        runseq( g_wav );
        WinTerminate( hab );
        return 1;
    }
    logline( "owlmcipm: PM queue ok, creating window" );
    WinRegisterClass( hab, (PSZ)"OwlMci", (PFNWP)ClientProc, CS_SIZEREDRAW, 0 );
    hwndFrame = WinCreateStdWindow( HWND_DESKTOP, WS_VISIBLE, &fl,
                                    (PSZ)"OwlMci", (PSZ)"OwlWave MCI test",
                                    0L, 0, 0, &hwndClient );
    WinSetWindowPos( hwndFrame, HWND_TOP, 100, 100, 360, 160,
                     SWP_SIZE | SWP_MOVE | SWP_SHOW | SWP_ACTIVATE | SWP_ZORDER );
    WinSetActiveWindow( HWND_DESKTOP, hwndFrame );

    while( WinGetMsg( hab, &qmsg, 0, 0, 0 ) )
        WinDispatchMsg( hab, &qmsg );

    WinDestroyWindow( hwndFrame );
    WinDestroyMsgQueue( hmq );
    WinTerminate( hab );
    return 0;
}
