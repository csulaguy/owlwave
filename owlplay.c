/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlplay.exe - thin OwlMwave player.  The driver (owlmwdd.sys) boots the DSP
   and owns all the hardware; this just opens OWLMW$ and streams a WAV to it as
   44.1 kHz 16-bit stereo via DosWrite.  Partial writes mean "ring full" - we
   sleep a tick and re-send the rest, so playback paces itself.
       owlplay [/vol PCT] FILE.WAV */
#define INCL_DOS
#define INCL_DOSDEVICES
#include <os2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE  *wav;
static int    wch, wbits;
static long   wrate, wleft;
static double gain = 1.0, srcpos;
static int    have_prev;
static double prevL, prevR, curL, curR;
static unsigned char rbuf[4096];
static int    rbn, rbp;

static unsigned short rd16( FILE *f ) { int a = fgetc( f ), b = fgetc( f ); return (unsigned short)( a | ( b << 8 ) ); }
static unsigned long  rd32( FILE *f ) { unsigned long a = rd16( f ); return a | ( (unsigned long)rd16( f ) << 16 ); }
static int  rbyte( void ) { if( rbp >= rbn ) { rbn = fread( rbuf, 1, sizeof rbuf, wav ); rbp = 0; if( rbn <= 0 ) { rbn = 0; return -1; } } return rbuf[rbp++]; }
static void skip( FILE *f, unsigned long n ) { while( n-- && fgetc( f ) != EOF ) ; }

static int wav_open( const char *fn )
{
    char id[4];
    unsigned long n;
    wav = fopen( fn, "rb" );
    if( !wav ) { perror( fn ); return -1; }
    if( fread( id, 1, 4, wav ) != 4 || memcmp( id, "RIFF", 4 ) ) goto bad;
    rd32( wav );
    if( fread( id, 1, 4, wav ) != 4 || memcmp( id, "WAVE", 4 ) ) goto bad;
    while( fread( id, 1, 4, wav ) == 4 ) {
        n = rd32( wav );
        if( !memcmp( id, "fmt ", 4 ) ) {
            int fmt = rd16( wav );
            wch = rd16( wav );
            wrate = rd32( wav );
            rd32( wav ); rd16( wav );
            wbits = rd16( wav );
            if( fmt != 1 || ( wbits != 8 && wbits != 16 ) || wch < 1 || wch > 2 ) {
                fprintf( stderr, "only PCM 8/16-bit mono/stereo WAV\n" ); return -1;
            }
            skip( wav, n - 16 + ( n & 1 ) );
        } else if( !memcmp( id, "data", 4 ) ) {
            if( !wch ) goto bad;
            wleft = n;
            printf( "WAV: %ld Hz, %d bits, %d ch\n", wrate, wbits, wch );
            return 0;
        } else
            skip( wav, n + ( n & 1 ) );
    }
bad:
    fprintf( stderr, "%s: not a usable WAV file\n", fn );
    return -1;
}

static int wav_frame( double *l, double *r )
{
    int i, a, b;
    double v[2];
    int fb = wch * ( wbits / 8 );
    if( wleft < fb ) return 0;
    for( i = 0; i < wch; i++ ) {
        if( wbits == 16 ) {
            a = rbyte(); b = rbyte();
            if( b < 0 ) { wleft = 0; return 0; }
            v[i] = (short)( a | ( b << 8 ) );
        } else {
            a = rbyte();
            if( a < 0 ) { wleft = 0; return 0; }
            v[i] = ( a - 128 ) * 256.0;
        }
    }
    wleft -= fb;
    *l = v[0];
    *r = wch == 2 ? v[1] : v[0];
    return 1;
}

static int next_frame( short *L, short *R )
{
    double l, r;
    if( wrate == 44100 ) {
        if( !wav_frame( &l, &r ) ) return 0;
    } else {
        if( !have_prev ) {
            if( !wav_frame( &prevL, &prevR ) ) return 0;
            if( !wav_frame( &curL, &curR ) ) { curL = prevL; curR = prevR; }
            have_prev = 1;
        }
        while( srcpos >= 1.0 ) {
            prevL = curL; prevR = curR;
            if( !wav_frame( &curL, &curR ) ) return 0;
            srcpos -= 1.0;
        }
        l = prevL + ( curL - prevL ) * srcpos;
        r = prevR + ( curR - prevR ) * srcpos;
        srcpos += (double)wrate / 44100.0;
    }
    l *= gain; r *= gain;
    if( l > 32767 ) l = 32767;  if( l < -32768 ) l = -32768;
    if( r > 32767 ) r = 32767;  if( r < -32768 ) r = -32768;
    *L = (short)l; *R = (short)r;
    return 1;
}

int main( int argc, char **argv )
{
    HFILE  h;
    USHORT action, got;
    static short pcm[2048];        /* 1024 stereo frames = 4096 bytes */
    const char *fn = 0;
    int i, t, volpct = 100, resetmode = 0, dmamode = 0;  /* hardware (DSP) volume */

    for( i = 1; i < argc; i++ ) {
        char *a = argv[i];
        if( a[0] == '/' || a[0] == '-' ) {
            a++;
            if( !stricmp( a, "reset" ) ) resetmode = 1;   /* debug: halt the DSP, exit */
            else if( !stricmp( a, "dma" ) ) dmamode = 1;  /* report the synth DMA buffer */
            else if( i + 1 < argc && !stricmp( a, "vol" ) ) volpct = atoi( argv[++i] );
            else { fprintf( stderr, "usage: owlplay [/vol PCT] [/reset] [/dma] FILE.WAV\n" ); return 1; }
        } else fn = a;
    }
    if( !fn && !resetmode && !dmamode ) { fprintf( stderr, "usage: owlplay [/vol PCT] [/reset] [/dma] FILE.WAV\n" ); return 1; }
    if( fn && wav_open( fn ) ) return 1;

    if( DosOpen( (PSZ)"OWLMW$", &h, &action, 0L, 0, 0x01, 0x0042, 0L ) ) {
        fprintf( stderr, "cannot open OWLMW$ - is owlmwdd.sys loaded?\n" );
        return 1;
    }

    /* opening the device triggers the DSP boot in the driver; read the result */
    {
#pragma pack(1)
        struct { USHORT base, addr, count; } px;
        struct { USHORT ctrl, bootrc, up, words, base, boots; } si;
#pragma pack()
        static const char *msg[] = { "ok", "no firmware", "bad image", "?","?","?","?","?","?","?",
            "DSP OS did not start", "board init failed", "CDDAC FM busy", "CDDAC FM not acked",
            "CDDAC FM unhealthy", "AIC FM not acked", "MEIO link unhealthy", "codec not ready",
            "MEIO cmd not taken", "task link unhealthy" };
        px.base = 0x4e30; px.addr = 0; px.count = 0;
        memset( &si, 0, sizeof si );
        if( DosDevIOCtl( &si, &px, 0x09 /*MWDD_STATUS*/, 0x90 /*MWDD_CAT*/, h ) == 0 ) {
            printf( "OWLMW$: ctrl=%04x boot=%u(%s) words=%u boots=%u %s\n", si.ctrl, si.bootrc,
                    si.bootrc < 20 ? msg[si.bootrc] : "?", si.words, si.boots,
                    si.up ? "- DSP UP, streaming" : "- DSP NOT up (silent)" );
            if( !si.up )
                fprintf( stderr, "warning: DSP not up; you won't hear anything.\n" );
        }
        /* report the wavetable synth's DMA buffer (phys addr + whether <16MB) */
        if( dmamode ) {
#pragma pack(1)
            struct { unsigned long phys, size; USHORT rc; } di;
#pragma pack()
            static const char *drc[] = { "OK (<16MB, usable)", "AllocPhys failed",
                                         "ABOVE 16MB (unusable for ISA DMA)" };
            memset( &di, 0, sizeof di );
            if( DosDevIOCtl( &di, &px, 0x0b /*MWDD_DMAINFO*/, 0x90 /*MWDD_CAT*/, h ) == 0 )
                printf( "synth DMA buffer: phys=%08lx size=%lu rc=%u %s\n",
                        di.phys, di.size, di.rc, di.rc < 3 ? drc[di.rc] : "?" );
            else
                fprintf( stderr, "MWDD_DMAINFO ioctl failed\n" );
            /* write/read round-trip at the start and near the end of the buffer */
            if( di.rc == 0 ) {
#pragma pack(1)
                struct { unsigned long off; unsigned short len; } dxf;
#pragma pack()
                static unsigned char wb[256], rb[256];
                unsigned long offs[2]; int k, bad = 0; unsigned j;
                offs[0] = 0; offs[1] = di.size - 256;
                for( j = 0; j < 256; j++ ) wb[j] = (unsigned char)( j ^ 0xA5 );
                for( k = 0; k < 2; k++ ) {
                    dxf.off = offs[k]; dxf.len = 256;
                    DosDevIOCtl( wb, &dxf, 0x0c /*DMAWRITE*/, 0x90, h );
                    memset( rb, 0, sizeof rb );
                    DosDevIOCtl( rb, &dxf, 0x0d /*DMAREAD*/, 0x90, h );
                    if( memcmp( wb, rb, 256 ) ) bad++;
                    printf( "  round-trip @ off=%lu: %s\n", offs[k], memcmp(wb,rb,256) ? "MISMATCH" : "ok" );
                }
                printf( "DMA buffer read/write: %s\n", bad ? "FAILED" : "verified" );
            }
            DosClose( h );
            return 0;
        }
        /* debug: halt the DSP to simulate a resume (then exit, leaving it dead) */
        if( resetmode ) {
            px.base = 0x4e30; px.addr = 0; px.count = 0;
            DosDevIOCtl( &px, &px, 0x04 /*MWDD_RESET*/, 0x90 /*MWDD_CAT*/, h );
            printf( "DSP halted (reset) - simulated resume; next open should reload it\n" );
            DosClose( h );
            return 0;
        }
        /* set hardware volume (DSP MUTEVGPC gain) */
        px.base = 0x4e30; px.addr = 0; px.count = (USHORT)volpct;
        DosDevIOCtl( &px, &px, 0x0a /*MWDD_VOLUME*/, 0x90 /*MWDD_CAT*/, h );
    }

    for( ;; ) {
        int n = 0;
        unsigned bytes, off;
        while( n < 1024 ) {
            short L, R;
            if( !next_frame( &L, &R ) ) break;
            pcm[n * 2] = L; pcm[n * 2 + 1] = R; n++;
        }
        if( n == 0 ) break;
        bytes = (unsigned)( n * 4 ); off = 0;
        while( off < bytes ) {
            if( DosWrite( h, (char *)pcm + off, (USHORT)( bytes - off ), &got ) ) { off = bytes; break; }
            if( got == 0 ) DosSleep( 1 );
            off += got;
        }
    }

    /* let the tail drain: a few buffers of silence, then close (driver silences) */
    memset( pcm, 0, sizeof pcm );
    for( t = 0; t < 6; t++ ) { DosWrite( h, (char *)pcm, (USHORT)sizeof pcm, &got ); DosSleep( 30 ); }
    DosClose( h );
    printf( "done\n" );
    return 0;
}
