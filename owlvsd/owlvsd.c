/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlvsd.c - OwlWave MMPM/2 audio VSD.  A ring-3 DLL exporting VSDEntry @1;
 * the amp-mixer MCD / Sync-Stream Manager drive it to route OS/2 multimedia
 * (system sounds, the media player, MCI apps, video) to our OWLMW$ driver.
 *
 * Talks to OWLMW$ exactly as owlplay does: DosOpen "OWLMW$", DosWrite 44.1 kHz
 * 16-bit stereo PCM, DosDevIOCtl cat 0x90 func 0x0a for volume.  Uses only Dos*
 * APIs + local helpers (no stdio/heap), so it stays light as a system DLL; the
 * Watcom DLL runtime supplies _DLL_InitTerm.  See docs/MMPM.md for the plan.
 *
 * STATUS: milestone 1 - loads, dispatches every VSDEntry command, opens/closes
 * OWLMW$, sets volume, and streams DDCMD_WRITE buffers.  The SSM buffer-
 * completion report (SpiSendMsg) is stubbed and logged - wired in milestone 3
 * with hardware to test against. */

#define INCL_DOSFILEMGR
#define INCL_DOSPROCESS
#define INCL_DOSDEVICES
#define INCL_DOSDEVIOCTL
#define INCL_DOSMEMMGR
#define INCL_DOSMODULEMGR
#define INCL_DOSSEMAPHORES
#define INCL_DOSDATETIME
#include <os2.h>
#include "owlvsd.h"

/* ---- OWLMW$ ioctl contract (see dd/mwdd.h) ---- */
#define MWDD_CAT      0x90
#define MWDD_RESET    0x04
#define MWDD_STATUS   0x09
#define MWDD_VOLUME   0x0a
#define MWDD_SILENCE  0x0f
#define MWDD_DAC      0x10
/* Mwave I/O base.  OWLMW$ overwrites its internal mw_base with x.base on every
   non-DMA ioctl, so a 0 here would make it drive port 0x0000 and the reset/
   volume would miss the hardware entirely (DSP never halts -> stuck tone).
   0x4e30 is OWLMWDD.SYS's own default for this board (MWBD0400 BUS=1150000). */
#define MWDD_IOBASE   0x4e30
typedef struct { USHORT base; USHORT addr; USHORT count; } MWDD_XFER;

/* ---- per-open instance ---- */
typedef struct {
    HFILE   hdev;          /* OWLMW$ handle, 0 if closed */
    ULONG   opened;
    ULONG   active;        /* between RESTORE and SAVE */
    HSTREAM hStream;       /* registered stream, 0 if none */
    HID     hid;           /* stream-handler id, for SpiSendMsg */
    PVOID   pSHD;          /* SSM report entry (ring-0) - unused at ring 3 */
    ULONG   rate, bits, chan;
    ULONG   volume;        /* 0..100 */
    ULONG   streamTime;    /* ms played, for DDCMD_STATUS */
    ULONG   devtype;       /* VSD_DEVTYPE_* from VSD_OPEN ulCategory */
    ULONG   phase;         /* 16.16 resample accumulator, carried across buffers */
    /* Background drain: a dedicated thread, woken every ~1 tick by a repeating
       DosStartTimer event sem, tops up the small (~0.07 s) DSP ring from a host FIFO.
       DDCMD_WRITE just converts + appends to the FIFO and returns, so the SSM keeps
       feeding us. The thread BLOCKS on the timer sem between ticks (zero CPU), so it
       never starves the converter the way an earlier spin/time-critical poll did; the
       timer clock - not DosSleep jitter - is what reliably keeps the tiny ring from
       underrunning (and thrashing) on this single-CPU box. */
    UCHAR  *fifo;          /* host PCM FIFO (already native 44.1/16/2), 0 if none */
    ULONG   fifoSize;      /* power of two */
    volatile ULONG fHead;  /* producer (DDCMD_WRITE) write offset */
    volatile ULONG fTail;  /* consumer (drain thread) read offset */
    TID     tid;           /* drain thread, 0 if none */
    HEV     hev;           /* event sem the timer posts / the drain thread waits on */
    HTIMER  htim;          /* repeating ~1-tick timer that posts hev, 0 if none */
    volatile int run;      /* drain thread runs while 1 */
    volatile int eos;      /* set at end-of-stream: flush silence when FIFO empties */
} OWLINST;

/* The DSP ring is hardwired to 44.1 kHz / 16-bit / stereo (see dd/owlpcm.c), so
   anything else (every system sound is 11.025 kHz/8-bit/mono) must be converted
   before it hits OWLMW$ or it plays as garbage. */
#define OWL_DSP_RATE  44100L
/* A *cushion*, not a deep buffer: ~0.18 s at 44.1/16/2. Enough slack for the producer
   to ride a few timer ticks of scheduling jitter, small enough that DDCMD_WRITE
   completion stays close to real playback - so the MCD does not tear the stream down
   early and stop/close is responsive (no seconds of backlog draining as a long tone). */
#define OWL_FIFO_SIZE ( 32L * 1024L )    /* power of 2 */

static void APIENTRY owl_drain_thread( ULONG arg );
static ULONG fifo_used( OWLINST *in );
static USHORT dev_unders( OWLINST *in );

/* The DSP's DAC input is a single global resource (one DAC).  We empty it at end of
   stream / on STOP for a clean stop (no tail thrash), but we no longer track or
   reconnect it here: this DLL's data is per-process, so a flag set in the player's
   process can't be cleared by a system sound playing in PMSHELL, and vice-versa.
   Reconnection now lives in the driver (owlpcm.c owl_pcm_write), which is the one
   place the state is truly global and covers direct OWLMW$ players too. */

/* Logging.  OFF by default and COMPILED OUT: vlog/vlogs become no-ops and the
   per-buffer data-path calls are dead-code-eliminated, so the shipped DLL never
   opens, seeks, writes OR even *tries* to open the log - no disk I/O and no CPU on
   the audio thread at all (a read-only log file would otherwise make vlog's DosOpen
   fail ~129x/second, which still burns cycles).
   The data path used to emit 3 lines per 4 KB buffer = ~129 synchronous
   DosOpen+seek+DosWrite+DosClose per second on the SSM feed thread - that is what
   thrashed the drive the whole time audio played.
   To debug in the field, rebuild with -DOWL_LOG=1 (build.sh: LOG=1 ./build.sh) and
   put a 7th int in C:\OWLWAVE\OWLVSD.CFG: 0 = silent, 1 = control path only
   (open/resource/close/FEEDER/FEEDTRC - safe during playback), >=2 = include every
   DDCMD_WRITE.  The level is read once (log_init), never on the hot path. */
#ifndef OWL_LOG
#define OWL_LOG 0
#endif
#if OWL_LOG
static ULONG g_log      = 0;
static int   g_log_init = 0;
#else
#define g_log 0              /* makes "if( g_log >= 2 )" dead code the compiler drops */
#endif

/* ---- tiny CRT-free helpers ---- */
static void owl_memset( void *p, int v, ULONG n )
{
    UCHAR *b = (UCHAR *)p;
    while( n-- ) *b++ = (UCHAR)v;
}

static void owl_memcpy( void *d, const void *s, ULONG n )
{
    UCHAR *db = (UCHAR *)d; const UCHAR *sb = (const UCHAR *)s;
    while( n-- ) *db++ = *sb++;
}

/* append "tag hhhhhhhh hhhhhhhh\n" to C:\OWLWAVE\OWLVSD.LOG (best-effort) */
#if !OWL_LOG
static void vlog( const char *tag, ULONG a, ULONG b ) { (void)tag; (void)a; (void)b; }
static void vlogs( const char *tag, const char *s )   { (void)tag; (void)s; }
#else
static void vlog( const char *tag, ULONG a, ULONG b )
{
    static const char hexd[] = "0123456789abcdef";
    HFILE  h;
    ULONG  act, dummy;
    char   line[80];
    ULONG  i = 0, j;
    const char *t = tag;

    if( !g_log ) return;
    while( *t && i < 24 ) line[i++] = *t++;
    line[i++] = ' ';
    for( j = 0; j < 8; j++ ) line[i++] = hexd[ (a >> ((7-j)*4)) & 0xf ];
    line[i++] = ' ';
    for( j = 0; j < 8; j++ ) line[i++] = hexd[ (b >> ((7-j)*4)) & 0xf ];
    line[i++] = '\r'; line[i++] = '\n';

    if( DosOpen( (PSZ)"C:\\OWLWAVE\\OWLVSD.LOG", &h, &act, 0L, FILE_NORMAL,
                 OPEN_ACTION_OPEN_IF_EXISTS | OPEN_ACTION_CREATE_IF_NEW,
                 OPEN_ACCESS_WRITEONLY | OPEN_SHARE_DENYNONE, 0L ) )
        return;
    DosSetFilePtr( h, 0L, FILE_END, &dummy );
    DosWrite( h, line, i, &act );
    DosClose( h );
}

/* append "tag <string>\n" (up to ~40 chars of s) to the log */
static void vlogs( const char *tag, const char *s )
{
    HFILE  h;
    ULONG  act, dummy;
    char   line[64];
    ULONG  i = 0;
    const char *t = tag;

    if( !g_log ) return;
    if( !s ) s = "(null)";
    while( *t && i < 16 ) line[i++] = *t++;
    line[i++] = ' ';
    while( *s && i < 60 ) line[i++] = *s++;
    line[i++] = '\r'; line[i++] = '\n';
    if( DosOpen( (PSZ)"C:\\OWLWAVE\\OWLVSD.LOG", &h, &act, 0L, FILE_NORMAL,
                 OPEN_ACTION_OPEN_IF_EXISTS | OPEN_ACTION_CREATE_IF_NEW,
                 OPEN_ACCESS_WRITEONLY | OPEN_SHARE_DENYNONE, 0L ) )
        return;
    DosSetFilePtr( h, 0L, FILE_END, &dummy );
    DosWrite( h, line, i, &act );
    DosClose( h );
}
#endif /* OWL_LOG */

/* Read up to `max` unsigned decimal ints from C:\OWLWAVE\OWLVSD.CFG into v[],
   returning the count parsed.  Any run of non-digits separates numbers.  Used by
   VSD_RESOURCE so the resource-unit / class values it reports can be swept on the
   box WITHOUT a reboot (each VSDEntry call re-reads the file).  Missing file or a
   read error -> returns 0 and v[] is left as the caller's defaults. */
static ULONG read_cfg_ints( ULONG *v, ULONG max )
{
    HFILE h; ULONG act, n = 0, i, cur = 0; int inNum = 0; UCHAR buf[96];
    if( DosOpen( (PSZ)"C:\\OWLWAVE\\OWLVSD.CFG", &h, &act, 0L, FILE_NORMAL,
                 OPEN_ACTION_OPEN_IF_EXISTS,
                 OPEN_ACCESS_READONLY | OPEN_SHARE_DENYNONE, 0L ) )
        return 0;
    act = 0;
    if( DosRead( h, buf, sizeof buf, &act ) ) act = 0;
    DosClose( h );
    for( i = 0; i < act && n < max; i++ ) {
        UCHAR c = buf[i];
        if( c >= '0' && c <= '9' ) { cur = cur * 10 + (ULONG)( c - '0' ); inNum = 1; }
        else if( inNum ) { v[n++] = cur; cur = 0; inNum = 0; }
    }
    if( inNum && n < max ) v[n++] = cur;
    return n;
}

/* Read the logging level ONCE from OWLVSD.CFG's 7th int and latch it into g_log.
   Called at the top of every VSDEntry but does its single disk read only the first
   time, so the hot data path never re-opens the cfg.  Layout stays
   "ampU ampC wavU wavC seqU seqC [logLevel]"; a missing 7th int (or no file) leaves
   logging off - the correct default for the shipped release. */
#if OWL_LOG
static void log_init( void )
{
    ULONG cfg[7];
    if( g_log_init ) return;
    g_log_init = 1;
    cfg[6] = 0;                     /* default: silent */
    read_cfg_ints( cfg, 7 );
    g_log = cfg[6];
}
#endif

#define DATATYPE_WAVEFORM  0x0001L   /* os2medef.h: WAVEFORM (PCM) stream data type */

/* Map a PCM format to its MMPM WAVE_FORMAT_* subtype (os2medef.h): the SSM
   stream protocol key is {DATATYPE_WAVEFORM, this}. A 0 subtype makes the key
   invalid ("Invalid Stream Protocol Key", 71047) so no stream is created.
   Tiers: 8k=0xd, 11k=0x1, 22k=0x5, 44k=0x9 base; +1 stereo, +2 16-bit. */
static ULONG wave_subtype( ULONG rate, ULONG bits, ULONG chan )
{
    ULONG base, off;
    off = ( chan >= 2 ? 1 : 0 ) + ( bits >= 16 ? 2 : 0 );
    if(      rate >= 33075 ) base = 0x9;   /* 44.1 kHz */
    else if( rate >= 16538 ) base = 0x5;   /* 22.05 kHz */
    else if( rate >=  9513 ) base = 0x1;   /* 11.025 kHz */
    else                     base = 0xd;   /* 8 kHz */
    return base + off;
}

/* 1 if needle occurs in hay */
static int strhas( const char *hay, const char *needle )
{
    const char *a, *b;
    if( !hay ) return 0;
    for( ; *hay; hay++ ) {
        a = hay; b = needle;
        while( *b && *a == *b ) { a++; b++; }
        if( !*b ) return 1;
    }
    return 0;
}

/* ---- OWLMW$ access ---- */
static ULONG dev_open( OWLINST *in )
{
    ULONG action;
    if( in->opened ) return VSDERR_SUCCESS;
    if( DosOpen( (PSZ)"OWLMW$", &in->hdev, &action, 0L, FILE_NORMAL,
                 OPEN_ACTION_OPEN_IF_EXISTS,
                 OPEN_ACCESS_READWRITE | OPEN_SHARE_DENYNONE, 0L ) )
        return VSDERR_NO_DEVICE_DRIVER;
    in->opened = 1;
    vlog( "BUILD_VSQ", 0x5651L, 0 );   /* build stamp: proves which VSD the box loaded */
    /* Bring up the host FIFO + timer-paced drain thread. If any step fails, write_pcm
       falls back to draining inline on the SSM thread (fine for short sounds). */
    in->fifoSize = OWL_FIFO_SIZE;
    in->fHead = in->fTail = 0;
    in->eos = 0; in->hev = 0; in->htim = 0; in->tid = 0;
    if( DosAllocMem( (PPVOID)&in->fifo, in->fifoSize,
                     PAG_COMMIT | PAG_READ | PAG_WRITE ) )
        in->fifo = 0;
    if( in->fifo ) {
        ULONG trc = 0xffffffffL;           /* DosCreateThread rc; stays ~0 if we
                                              never reached the call (sem/timer failed) */
        in->run = 1;
        if( DosCreateEventSem( 0, &in->hev, 0, FALSE ) )
            in->hev = 0;
        if( in->hev && DosStartTimer( 16L, (HSEM)in->hev, &in->htim ) )
            in->htim = 0;
        if( in->hev && in->htim )
            trc = DosCreateThread( &in->tid, (PFNTHREAD)owl_drain_thread,
                                   (ULONG)in, 2 /*STACK_COMMITTED*/, 0x8000L );
        if( in->hev && in->htim && trc == 0 ) {
            /* feeder up: FIFO + repeating timer + thread */
        } else {
            in->tid = 0; in->run = 0;          /* inline-drain fallback */
            if( in->htim ) { DosStopTimer( in->htim ); in->htim = 0; }
            if( in->hev )  { DosCloseEventSem( in->hev ); in->hev = 0; }
        }
        /* diag (logging on only): why inline vs thread - rc 0xffffffff means the
           event-sem or timer failed before the thread call, else it is the
           DosCreateThread rc itself.  The 755 showed tid 0 on every open. */
        vlog( "FEEDTRC", trc, (ULONG)in->hev );
    }
    vlog( "FEEDER", (ULONG)in->tid, (ULONG)in->fifo );   /* diag: thread mode vs inline */
    return VSDERR_SUCCESS;
}

static void dev_close( OWLINST *in )
{
    if( in->opened ) {
        /* Just close the handle. OWLMW$ stops output cleanly on RP_CLOSE via
           owl_dsp_stop(): it zeros the ring, stops taking PCM, and unlinks the
           CDDAC000 playback task so the DAC goes silent, leaving the DSP booted
           for an instant restart on the next open.

           Do NOT send MWDD_RESET here: that is the hard image-swap reset
           (hw_reset_halted) meant for owlsyn/owlmidi taking the DSP, and it (a)
           leaves the codec screaming a sustained tone and (b) sets
           owl_bootrc=OWLB_NOSTART, which makes the following RP_CLOSE *skip* the
           graceful owl_dsp_stop() - the exact opposite of a clean stop. */

        /* Drain-thread shutdown: let it empty the FIFO and flush its silence tail,
           then stop the timer, wake it, and join it before we free and close. */
        if( in->tid ) {
            ULONG i;
            in->eos = 1;
            for( i = 0; i < 200 && fifo_used( in ) > 0; i++ ) DosSleep( 5 );
            in->run = 0;
            if( in->hev ) DosPostEventSem( in->hev );   /* wake it to see run=0 */
            DosWaitThread( &in->tid, 0 /*DCWW_WAIT*/ );
            in->tid = 0;
        }
        if( in->htim ) { DosStopTimer( in->htim ); in->htim = 0; }
        if( in->hev )  { DosCloseEventSem( in->hev ); in->hev = 0; }
        if( in->fifo ) { DosFreeMem( in->fifo ); in->fifo = 0; }

        vlog( "UNDERS", dev_unders( in ), 0 );  /* diag: ring-starve count this session */
        DosClose( in->hdev );
        in->opened = 0; in->hdev = 0;
    }
}

static void dev_volume( OWLINST *in, ULONG pct )
{
    MWDD_XFER x;
    ULONG plen = sizeof x, dlen = 0;
    if( !in->opened ) return;
    if( pct > 100 ) pct = 100;
    x.base = MWDD_IOBASE; x.addr = 0; x.count = (USHORT)pct;
    DosDevIOCtl( in->hdev, MWDD_CAT, MWDD_VOLUME, &x, sizeof x, &plen,
                 0L, 0L, &dlen );
    in->volume = pct;
}

/* Connect (on=1) or empty (on=0) CDDAC000's DAC input list via OWLMW$. Emptying it at
   end of stream is the clean stop ported from the Linux driver: the DAC task keeps
   running but has no input, so it clocks silence to the codec no matter what is in the
   ring or where the free-running DPTR wandered - which is what the tail thrash was. */
static void dev_dac( OWLINST *in, USHORT on )
{
    MWDD_XFER x;
    ULONG plen = sizeof x, dlen = 0;
    if( !in->opened ) return;
    x.base = MWDD_IOBASE; x.addr = 0; x.count = on;
    DosDevIOCtl( in->hdev, MWDD_CAT, MWDD_DAC, &x, sizeof x, &plen, 0L, 0L, &dlen );
}

/* diag: read OWLMW$'s near-empty (underrun) counter so we can see if the DSP ring is
   starving at the tail of a stream (the source of the residual tail thrash). */
typedef struct { USHORT ctrl, bootrc, up, words, base, boots, unders; } MWDD_STAT;
static USHORT dev_unders( OWLINST *in )
{
    MWDD_STAT s;
    ULONG plen = 0, dlen = sizeof s;
    if( !in->opened ) return 0;
    owl_memset( &s, 0, sizeof s );
    if( DosDevIOCtl( in->hdev, MWDD_CAT, MWDD_STATUS, 0L, 0L, &plen,
                     &s, sizeof s, &dlen ) ) return 0;
    return s.unders;
}

/* ---- VSDEntry sub-handlers ---- */

static ULONG do_open( ULONG ulFlags, PVOID pReq )
{
    PVSD_OPEN_PARMS p = (PVSD_OPEN_PARMS)pReq;
    OWLINST *in;
    (void)ulFlags;
    if( !p ) return VSDERR_MISSING_PARAMETER;

    if( DosAllocMem( (PPVOID)&in, sizeof(OWLINST),
                     PAG_READ | PAG_WRITE | PAG_COMMIT ) )
        return VSDERR_INSUFFICIENT_MEMORY;
    owl_memset( in, 0, sizeof(OWLINST) );
    in->rate = 44100; in->bits = 16; in->chan = 2; in->volume = 100;

    /* ulCategory comes through 0, so classify by the MCD install name
       (MwaveAmpMixer01 / MwaveWaveAudio01 / MwaveSequencer01). */
    vlogs( "INAME", p->szInstallName );
    vlogs( "PDD",   p->szPDDName );
    if(      strhas( p->szInstallName, "Mix" ) ) in->devtype = VSD_DEVTYPE_AMPMIX;
    else if( strhas( p->szInstallName, "Seq" ) ) in->devtype = VSD_DEVTYPE_SEQUENCER;
    else                                          in->devtype = VSD_DEVTYPE_WAVEAUDIO;

    /* default PCM format + parm-string cross-check from the audio-open block */
    if( p->pDevInfo ) {
        PVSD_AUDIOOPEN_PARMS a = (PVSD_AUDIOOPEN_PARMS)p->pDevInfo;
        if( a->ulSamplingRate )  in->rate = a->ulSamplingRate;
        if( a->ulBitsPerSample ) in->bits = a->ulBitsPerSample;
        if( a->ulChannels )      in->chan = a->ulChannels;
        if( a->pParmString ) {
            vlogs( "PARM", a->pParmString );
            if( strhas( a->pParmString, "TREBLE" ) ||
                strhas( a->pParmString, "GAIN" ) )
                in->devtype = VSD_DEVTYPE_AMPMIX;
        }
        a->ulDataSubType = wave_subtype( in->rate, in->bits, in->chan );
        vlog( "SUBTYPE", a->ulDataSubType, (in->rate) );
    }
    p->hvsd = (HVSD)in;            /* hand the instance back as the handle */
    vlog( "OPEN", (ULONG)in, in->devtype );
    return VSDERR_SUCCESS;
}

static ULONG do_getdevcaps( OWLINST *in, ULONG ulFlags, PVOID pReq )
{
    PVSD_GETDEVCAPS_PARMS p = (PVSD_GETDEVCAPS_PARMS)pReq;
    ULONG dt = in ? in->devtype : 0;
    if( !p ) return VSDERR_MISSING_PARAMETER;
    /* bSupports[] indexed by DC_* (os2medef.h). The role depends on the device
       category: an amp-mixer (9) must report DC_CAN_MIX or the amp-mixer MCD
       aborts the open; a waveaudio (7) reports play/write. */
    owl_memset( p->bSupports, 0, sizeof(p->bSupports) );
    p->bSupports[0]  = 1;   /* DC_HASAUDIO             */
    p->bSupports[2]  = 1;   /* DC_HASVOLUME            */
    if( dt == VSD_DEVTYPE_AMPMIX ) {
        /* An output amp-mixer: its PARMSTRING declares TREBLE/BASS/PITCH/GAIN/
           BALANCE, so GETDEVCAPS must confirm DC_HASAUDIOATTRIBUTES or AUDIOMCD
           treats the mixer as malformed and aborts before it ever opens the
           waveaudio VSD or starts the stream. Advertise the full PCM-accepting
           output-mixer profile so AUDIOMCD will route the wave stream here. */
        p->bSupports[4]  = 1;   /* DC_HASAUDIOATTRIBUTES  */
        p->bSupports[5]  = 1;   /* DC_HASAUDIOCAPABILITIES */
        p->bSupports[11] = 1;   /* DC_CANPLAY             */
        p->bSupports[15] = 1;   /* DC_HASMONITOR          */
        p->bSupports[17] = 1;   /* DC_CANWRITE            */
        p->bSupports[18] = 1;   /* DC_HASDATATYPES        */
        p->bSupports[34] = 1;   /* DC_HASCONNECTOR        */
        p->bSupports[47] = 1;   /* DC_CAN_MIX             */
        p->bSupports[55] = 1;   /* DC_CANSTREAM           */
        /* NOTE: system sounds are NOT a GETDEVCAPS problem. Proven 12/25 by a
           byte-identical VSD trace vs. the working Sound Recorder up through
           GETDEVCAPS; the divergence (RESTORE+stream vs. CLOSE) is decided above
           us by MDM's resource arbitration, not by any capability bit. Earlier
           DC_CANLOAD/HASPOSITION/HASLENGTH guesses here fixed nothing and broke
           playback, so they are gone. The real fix lives in VSD_RESOURCE. */
    } else {                    /* waveaudio / sequencer / unknown: playback */
        p->bSupports[4]  = 1;   /* DC_HASAUDIOATTRIBUTES  */
        p->bSupports[11] = 1;   /* DC_CANPLAY             */
        p->bSupports[17] = 1;   /* DC_CANWRITE            */
        p->bSupports[18] = 1;   /* DC_HASDATATYPES        */
        p->bSupports[55] = 1;   /* DC_CANSTREAM           */
    }
    p->ulMax_Caps = OWLVSD_DC_MAX_DEVCAP;
    p->ulNum_Caps = OWLVSD_DC_MAX_DEVCAP;
    vlog( "GETDEVCAPS", ulFlags, dt );
    return VSDERR_SUCCESS;
}

/* Fill the output fields of a datatype block from the instance's current PCM
   format. Used by both VSD_SETDATATYPE and VSD_QUERYDATATYPE; the MCD reads
   these back to build the SSM stream protocol key (SPCBKEY). */
static void fill_datatype( OWLINST *in, PVSD_AUDIODATATYPE_PARMS d )
{
    ULONG frame = ( in->bits / 8 ) * in->chan;
    if( !frame ) frame = 4;                     /* 16-bit stereo fallback */
    d->ulSamplingRate       = in->rate;
    d->ulBitsPerSample      = in->bits;
    d->ulChannels           = in->chan;
    d->ulBlockAlignment     = frame;
    d->ulAverageBytesPerSec = in->rate * frame;
    d->ulDataType           = DATATYPE_WAVEFORM;
    d->ulDataSubType        = wave_subtype( in->rate, in->bits, in->chan );
}

static ULONG do_set( OWLINST *in, ULONG ulFlags, PVOID pReq )
{
    if( ulFlags == VSD_SETVOLUME ) {
        PVSD_VOLUME_PARMS v = (PVSD_VOLUME_PARMS)pReq;
        if( !v ) return VSDERR_MISSING_PARAMETER;
        dev_volume( in, v->ulVolume );
        vlog( "SETVOLUME", v->ulVolume, v->fMute );
        return VSDERR_SUCCESS;
    }
    if( ulFlags == VSD_SETDATATYPE ) {
        PVSD_AUDIODATATYPE_PARMS d = (PVSD_AUDIODATATYPE_PARMS)pReq;
        if( !d ) return VSDERR_MISSING_PARAMETER;
        if( d->ulSamplingRate )  in->rate = d->ulSamplingRate;
        if( d->ulBitsPerSample ) in->bits = d->ulBitsPerSample;
        if( d->ulChannels )      in->chan = d->ulChannels;
        fill_datatype( in, d );   /* MUST write subtype/block/avgbytes back: the
                                     MCD builds the stream protocol key from these,
                                     and a 0 subtype -> ERROR_INVALID_SPCBKEY. */
        vlog( "SETDATATYPE", in->rate, d->ulDataSubType );
        return VSDERR_SUCCESS;
    }
    vlog( "SET?", ulFlags, 0 );
    return VSDERR_SUCCESS;            /* tolerate the sub-ops we don't model yet */
}

/* DDCMD data path (VSD_DDCMD). pReq's first ULONG is the DDCMD_* code. */
/* Spin-drain n bytes of native 44.1/16/stereo PCM into the DSP ring. The ring is
   paced by the CDDAC read pointer, so a short DosWrite means "ring full": yield and
   retry. Bounded so a dead ring can't wedge the SSM thread. Returns bytes taken. */
static ULONG drain_dsp( OWLINST *in, UCHAR *buf, ULONG n )
{
    ULONG off = 0, got, spins = 0;
    while( off < n && spins < 20000 ) {
        got = 0;
        if( DosWrite( in->hdev, buf + off, n - off, &got ) ) break;
        if( got ) { off += got; spins = 0; }
        else      { DosSleep( 5 ); spins++; }
    }
    return off;
}

/* --- host FIFO: single producer (DDCMD_WRITE), single consumer (drain thread) --- */
static ULONG fifo_used( OWLINST *in )
{
    return ( in->fHead - in->fTail ) & ( in->fifoSize - 1 );
}

/* Append n bytes of native PCM to the FIFO, yielding while it is full. */
static void fifo_append( OWLINST *in, UCHAR *buf, ULONG n )
{
    ULONG mask = in->fifoSize - 1;
    while( n ) {
        ULONG used  = ( in->fHead - in->fTail ) & mask;
        ULONG freeb = in->fifoSize - 1 - used;
        ULONG c, toEnd;
        if( !freeb ) {                       /* full: let the drain thread catch up */
            if( !in->run ) return;
            DosSleep( 5 );
            continue;
        }
        c = ( n < freeb ) ? n : freeb;
        toEnd = in->fifoSize - in->fHead;
        if( c > toEnd ) c = toEnd;
        owl_memcpy( in->fifo + in->fHead, buf, c );
        in->fHead = ( in->fHead + c ) & mask;
        buf += c; n -= c;
    }
}

/* Route converted PCM: into the FIFO if the drain thread is up, else inline. */
static void sink_pcm( OWLINST *in, UCHAR *buf, ULONG n )
{
    if( in->tid && in->fifo ) fifo_append( in, buf, n );
    else                      drain_dsp( in, buf, n );
}

/* Drain thread: woken every ~1 tick by the DosStartTimer event sem, it tops up the
   DSP ring from the FIFO until the ring is full, then blocks on the sem again (zero
   CPU). The timer clock - not a spin or DosSleep jitter - paces the feed, so the
   ~0.07 s ring stays topped up while the converter still gets the CPU. When the FIFO is
   empty it writes one block of silence per tick instead, so the ring never goes stale and
   the CDDAC DPTR keeps getting folded back into range (no tail thrash). Single consumer of
   fTail. Exits when in->run clears (dev_close posts the sem to wake it). */
static void APIENTRY owl_drain_thread( ULONG arg )
{
    OWLINST *in = (OWLINST *)arg;
    /* Time-critical is safe here: a brief ring top-up per tick, then it blocks on the
       timer sem - it preempts nothing for long. */
    DosSetPriority( PRTYS_THREAD, PRTYC_TIMECRITICAL, 0, 0 );
    while( in->run ) {
        ULONG post;
        DosWaitEventSem( in->hev, 100 );       /* next tick (100 ms backstop) */
        DosResetEventSem( in->hev, &post );
        for( ;; ) {                            /* top the ring up, then wait again */
            ULONG used = fifo_used( in );
            ULONG toEnd, c, got = 0;
            if( !used ) { in->eos = 0; break; }   /* FIFO empty: wait for the next tick */
            toEnd = in->fifoSize - in->fTail;
            c = ( used < toEnd ) ? used : toEnd;
            if( DosWrite( in->hdev, in->fifo + in->fTail, c, &got ) ) break;
            if( !got ) break;                  /* DSP ring full: wait for next tick */
            in->fTail = ( in->fTail + got ) & ( in->fifoSize - 1 );
        }
    }
}

/* Convert one buffer from the instance's negotiated format to the DSP's native
   44.1 kHz / 16-bit / stereo and drain it. Nearest-neighbour resample via a 16.16
   phase accumulator carried across buffers (in->phase) for continuity; 8-bit
   unsigned -> 16-bit signed; mono -> stereo by duplication. Without this, every
   non-44.1/16/2 sound (i.e. every system sound - they're 11.025k/8-bit/mono) plays
   as garbage. */
static void write_pcm( OWLINST *in, UCHAR *p, ULONG bytes )
{
    ULONG inBps   = in->bits ? in->bits : 16;
    ULONG inCh    = in->chan ? in->chan : 2;
    ULONG inRate  = in->rate ? in->rate : OWL_DSP_RATE;
    ULONG inFrame = ( inBps / 8 ) * inCh;
    ULONG nIn, step, phase, si;
    SHORT out[512 * 2];        /* chunk: up to 512 stereo frames */
    ULONG oi = 0;

    if( !inFrame ) inFrame = 4;

    if( inRate == OWL_DSP_RATE && inBps == 16 && inCh == 2 ) {
        sink_pcm( in, p, bytes );      /* already native - no conversion */
        return;
    }

    nIn = bytes / inFrame;
    if( !nIn ) return;
    step  = ( inRate << 16 ) / OWL_DSP_RATE;   /* input frames per output frame */
    phase = in->phase;
    while( ( si = ( phase >> 16 ) ) < nIn ) {
        UCHAR *f = p + si * inFrame;
        SHORT  L, R;
        if( inBps == 8 ) {                     /* unsigned 8-bit, centre 128 */
            L = (SHORT)( ( (int)f[0] - 128 ) << 8 );
            R = ( inCh >= 2 ) ? (SHORT)( ( (int)f[1] - 128 ) << 8 ) : L;
        } else {                               /* signed 16-bit little-endian */
            L = (SHORT)( f[0] | ( f[1] << 8 ) );
            R = ( inCh >= 2 ) ? (SHORT)( f[2] | ( f[3] << 8 ) ) : L;
        }
        out[oi++] = L; out[oi++] = R;
        if( oi >= 512 * 2 ) { sink_pcm( in, (UCHAR *)out, oi * 2 ); oi = 0; }
        phase += step;
    }
    if( oi ) sink_pcm( in, (UCHAR *)out, oi * 2 );
    /* carry the fractional overhang into the next buffer */
    in->phase = ( phase >= ( nIn << 16 ) ) ? ( phase - ( nIn << 16 ) ) : 0;
}

static ULONG do_ddcmd( OWLINST *in, PVOID pReq )
{
    PDDCMDCOMMON c = (PDDCMDCOMMON)pReq;
    if( !c ) return VSDERR_MISSING_PARAMETER;

    switch( c->ulFunction ) {
    case DDCMD_REG_STREAM: {
        PDDCMDREGISTER r = (PDDCMDREGISTER)pReq;
        ULONG rate  = in->rate ? in->rate : 44100;
        ULONG frame = ( in->bits / 8 ) * in->chan;
        if( !frame ) frame = 4;
        in->hStream = r->hStream;
        in->hid     = r->hid;
        in->pSHD    = r->pSHDEntryPoint;
        /* We are a 32-bit ring-3 consumer: ask the SSM for flat linear buffer
           pointers so DosWrite() to OWLMW$ can use them directly. */
        r->ulAddressType  = ADDRESS_TYPE_LINEAR;
        /* REQUIRED outputs - the SSM needs the stream's data geometry to build
           its SPCB buffer pool and pace the pump.  Leaving these 0 (as we did)
           gave the stream no geometry, so it was stopped before any WRITE.
           Express the rate as bytes-per-second over 3000 MMTIME units (=1 s). */
        r->ulBytesPerUnit = rate * frame;      /* bytes per second          */
        r->mmtimePerUnit  = 3000L;             /* ... per 1 s (3000 MMTIME)  */
        /* Buffer pool hints (optional, but 0/0 can starve the pump). */
        r->ulBufSize      = 8192L;
        r->ulNumBufs      = 4L;
        in->streamTime = 0;
        in->phase      = 0;    /* fresh resample phase for this stream */
        vlog( "DDCMD_REG", r->ulBytesPerUnit, r->mmtimePerUnit );
        return VSDERR_SUCCESS;
    }
    case DDCMD_SETUP:
        vlog( "DDCMD_SETUP", c->hStream, 0 );
        return VSDERR_SUCCESS;
    case DDCMD_WRITE: {
        PDDCMDREADWRITE w = (PDDCMDREADWRITE)pReq;
        MSG_REPORTINT   m;
        ULONG off = 0;
        ULONG bytes = w->ulBufferSize;
        UCHAR *p = (UCHAR *)( w->pProcessLin ? w->pProcessLin : w->pBuffer );

        /* Convert (if needed) and hand the buffer to the FIFO; the drain thread
           paces it into the DSP ring. fifo_append only blocks when the FIFO is near
           full (~3 s buffered), so the SSM keeps feeding us and the small DSP ring
           never underruns between buffers. We consume the whole SSM buffer, so
           report the full input size back. */
        if( in->active && !in->opened ) dev_open( in );  /* lazy boot on 1st data */
        if( in->opened && p && bytes ) {
            write_pcm( in, p, bytes );   /* the driver reconnects the DAC on the write */
            off = bytes;
        }
        /* End-of-stream: empty CDDAC000's DAC input list at once. With no input the DAC
           task clocks silence to the codec regardless of the ring contents or where the
           free-running DPTR went - the clean stop ported from the Linux driver
           (mwplay.c: FIRSTDAC=0 at end). Doing it immediately leaves no gap for the DPTR
           to run off and thrash; the cost is only the ring's last ~70 ms being clipped,
           far better than the thrash. Unlinking the whole task droned; leaving it linked
           and fed from the ring thrashed - emptying just the input does neither. */
        if( in->opened && w->fEOS ) {
            in->eos = 1;
            dev_dac( in, 0 );                /* FIRSTDAC = 0: clean stop; the driver
                                                reconnects on the next stream's write */
        }
#if OWL_LOG
        if( g_log >= 2 ) vlog( "DDCMD_WRITE_EOS", bytes, w->fEOS );
#endif
        if( in->rate && in->chan && in->bits )
            in->streamTime += ( off * 1000 )
                              / ( in->rate * in->chan * ( in->bits / 8 ) );

        /* Hand the buffer back to the stream manager so it sends the next one. */
        if( in->hStream ) {
            m.ulMsgLen     = sizeof m;
            m.pBuffer      = w->pBuffer;
            m.ulFlag       = SHDFLAG_WRITE_COMPLETE;
            m.ulStatus     = off;
            m.ulStreamTime = in->streamTime;
            SpiSendMsg( in->hStream, in->hid, SHC_REPORT_INT, &m );
        }
#if OWL_LOG
        if( g_log >= 2 ) vlog( "DDCMD_WRITE", bytes, off );
#endif
        return VSDERR_SUCCESS;
    }
    case DDCMD_CONTROL: {
        PDDCMDCONTROL k = (PDDCMDCONTROL)pReq;
        /* STOP/PAUSE must actually silence now - they used to be ignored, so a stream
           stopped without a final fEOS kept the DSP clocking the ring (drone) until the
           device closed.  Empty CDDAC's DAC input immediately (FIRSTDAC=0), the same
           clean stop the end-of-stream path uses.  START/RESUME deliberately do NOT
           reconnect the DAC here: the next DDCMD_WRITE reconnects it when real PCM
           arrives.  This ordering matters because the MCD sends STOP then START after
           EOS - reconnecting on START with no data would re-thrash the stale ring. */
        if( k->ulCmd == DDCMD_STOP || k->ulCmd == DDCMD_PAUSE ) {
            if( in->opened ) dev_dac( in, 0 );   /* driver reconnects on next write */
        }
#if OWL_LOG
        vlog( "DDCMD_CTL", k->ulCmd, 0 );
#endif
        return VSDERR_SUCCESS;
    }
    case DDCMD_STATUS: {
        PDDCMDSTATUS s = (PDDCMDSTATUS)pReq;
        if( s->pStatus && s->ulStatusSize >= sizeof(STATUS_PARM) )
            ((PSTATUS_PARM)s->pStatus)->ulTime = in->streamTime;
        return VSDERR_SUCCESS;
    }
    case DDCMD_DEREG_STREAM:
        in->hStream = 0; in->pSHD = 0;
        vlog( "DDCMD_DEREG", 0, 0 );
        return VSDERR_SUCCESS;
    default:
        vlog( "DDCMD_?", c->ulFunction, 0 );
        return VSDERR_UNSUPPORTED_COMMAND;
    }
}

/* ============================ the one export ============================ */
ULONG APIENTRY VSDEntry( HVSD hvsd, ULONG ulFunc, ULONG ulFlags, PVOID pRequest )
{
    OWLINST *in = (OWLINST *)hvsd;

#if OWL_LOG
    log_init();                         /* latch g_log from the cfg on the first call */
    /* Trace each call so a failing open shows the last command reached - but NOT the
       per-buffer VSD_DDCMD unless deep logging (>=2) is on, since that fires ~43x/s
       per stream and its disk writes are what thrashed the drive during playback. */
    if( g_log >= 2 || ulFunc != VSD_DDCMD )
        vlog( "ENTER", ulFunc, ulFlags );
#endif
    switch( ulFunc ) {
    case VSD_OPEN:
        return do_open( ulFlags, pRequest );

    case VSD_GETDEVCAPS:
        return do_getdevcaps( in, ulFlags, pRequest );

    case VSD_LOAD:                    /* MCI_LOAD a media element (the WAV file):
                                         AUDIOMCD reads the file itself and streams
                                         to us via DDCMD_WRITE, so just accept it -
                                         this is the gate the WPS sound player hits
                                         after we advertised DC_CANLOAD. */
        vlog( "VSD_LOAD", ulFunc, ulFlags );
        return VSDERR_SUCCESS;

    case VSD_RESOURCE: {              /* MMPM resource arbitration.  The VSD reports
                                         how many resource UNITS of which CLASS this
                                         open consumes (vsdcmds.h); MDM subtracts that
                                         from the device's pool (MMPM2.INI
                                         RESOURCEUNITS / RESOURCECLASSES) and, for a
                                         shareable open with no explicit acquire,
                                         grants the instance only if the needed class
                                         still has a free unit - otherwise MCI_PLAY
                                         returns INSTANCE_INACTIVE (5034) and the sound
                                         is silent.

                                         Hard-won facts from the box (12/26, settled by
                                         a reboot-free sweep via the cfg hook below):
                                           - class 0 -> MCI_OPEN fails 5060
                                             (MCIERR_INI_FILE).  NEVER report class 0.
                                           - units=1,class=1 (our old value): MCI_OPEN
                                             ok, but the open consumed the mixer's one
                                             class-1 unit, so MDM had nothing left to
                                             grant MCI_PLAY passively -> INSTANCE_INACTIVE
                                             unless the caller did an explicit
                                             MCI_ACQUIREDEVICE.  The WPS system-sound
                                             player does NOT acquire, so sounds were
                                             silent.
                                           - **units=0, class=1: MCI_OPEN ok AND a
                                             shareable open with NO acquire plays.**
                                             Reporting 0 units consumed = the mixer is
                                             infinitely shareable, so MDM auto-grants the
                                             play.  Verified across all four open modes
                                             (share/exclusive x acquire/none) -> rc 0.
                                         That is the correct model for a shared system
                                         mixer, and it matches what IBM's VSD effectively
                                         does (its RESOURCE leaves units at 0).  The
                                         (units,class) per device type stay overridable
                                         live from C:\OWLWAVE\OWLVSD.CFG - six ints
                                         "ampU ampC wavU wavC seqU seqC" - for any future
                                         field tuning; a missing/short file falls back to
                                         the baked defaults below (0,1 = the working
                                         value).  in->devtype was classified at VSD_OPEN,
                                         which the trace shows always precedes
                                         VSD_RESOURCE (and in practice is always the
                                         amp-mixer, devtype 9 - AUDIOMCD routes the wave
                                         through the one mixer instance). */
        PVSD_RESOURCE_PARMS r = (PVSD_RESOURCE_PARMS)pRequest;
        if( r ) {
            ULONG cfg[6];
            ULONG dt = in ? in->devtype : 0;
            ULONG u = 0, cl = 1;
            cfg[0] = 0; cfg[1] = 1; cfg[2] = 0; cfg[3] = 1; cfg[4] = 0; cfg[5] = 1;
            read_cfg_ints( cfg, 6 );
            if(      dt == VSD_DEVTYPE_WAVEAUDIO ) { u = cfg[2]; cl = cfg[3]; }
            else if( dt == VSD_DEVTYPE_SEQUENCER ) { u = cfg[4]; cl = cfg[5]; }
            else                                   { u = cfg[0]; cl = cfg[1]; }
            vlog( "RESHVSD", (ULONG)in, dt );
            r->ulResUnits = u;
            r->ulClass    = cl;
            vlog( "RESOUT", u, cl );
        }
        return VSDERR_SUCCESS;
    }

    case VSD_RESTORE:                 /* become active, but do NOT boot the DSP
                                         yet: opening OWLMW$ starts the CDDAC
                                         free-running the ring, so booting before
                                         any data = a stuck garbage tone. Defer
                                         the open to the first DDCMD_WRITE. */
        if( !in ) return VSDERR_INVALID_HVSD;
        in->active = 1;
        vlog( "RESTORE", (ULONG)in, 0 );
        return VSDERR_SUCCESS;

    case VSD_SAVE:                     /* release hardware */
        if( !in ) return VSDERR_INVALID_HVSD;
        in->active = 0;
        dev_close( in );
        vlog( "SAVE", (ULONG)in, 0 );
        return VSDERR_SUCCESS;

    case VSD_SET:
        if( !in ) return VSDERR_INVALID_HVSD;
        return do_set( in, ulFlags, pRequest );

    case VSD_QUERY:
        if( !in ) return VSDERR_INVALID_HVSD;
        if( ulFlags == VSD_SETDATATYPE ) {   /* VSD_QUERYDATATYPE: same sub-code */
            PVSD_AUDIODATATYPE_PARMS d = (PVSD_AUDIODATATYPE_PARMS)pRequest;
            if( d ) fill_datatype( in, d );
            vlog( "QUERYDATATYPE", in->rate, d ? d->ulDataSubType : 0 );
            return VSDERR_SUCCESS;
        }
        vlog( "QUERY", ulFlags, 0 );
        return VSDERR_SUCCESS;

    /* amp-mixer query ops: accept so the MCD's mixer setup completes. The
       caller's parm block is left as-is (zeroed defaults) for this pass; the
       trace tells us which ones the MCD actually needs populated. */
    case VSD_QUERYMIXSTATE:
    case VSD_QUERYMIXCONNECTIONS:
    case VSD_QUERYMIXCONTROL:
    case VSD_QUERYMIXLINE:
        vlog( "QUERYMIX", ulFunc, ulFlags );
        return VSDERR_SUCCESS;

    case VSD_DDCMD:
        if( !in ) return VSDERR_INVALID_HVSD;
        return do_ddcmd( in, pRequest );

    case VSD_CLOSE:
        if( !in ) return VSDERR_INVALID_HVSD;
        dev_close( in );
        vlog( "CLOSE", (ULONG)in, 0 );
        DosFreeMem( (PVOID)in );
        return VSDERR_SUCCESS;

    case VSD_QUERYPRODINFO:
        vlog( "PRODINFO", ulFlags, 0 );
        return VSDERR_SUCCESS;

    default:
        vlog( "VSD_?", ulFunc, ulFlags );
        return VSDERR_UNSUPPORTED_COMMAND;
    }
}
