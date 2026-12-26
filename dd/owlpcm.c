/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlpcm.c - PCM streaming into the DSP's CDDAC ring (resident).  The ring is
   in the DSP's own D-store (RES.RING), filled through the I/O ports - there is
   no host DMA buffer, so the >16 MB limit never applies.  An app writes 44.1 kHz
   16-bit stereo PCM to OWLMW$; each RP_WRITE places as much as the ring has room
   for (paced by the CDDAC000 read pointer) and returns the bytes taken, so the
   writer naturally throttles to playback rate.  Logic ported from the proven
   os2/mwplay.c stream loop.  Runs at task time only - no interrupt handler. */
#include "devdefs.h"
#include <conio.h>
#include "devreqp.h"
#include "mwdd.h"
#include "owlhw.h"
#include "owlsym.h"
#include "owlpcm.h"

#define MIRROR 12288U          /* bytes mirrored past the half (CDDAC never wraps) */
#define MAXFILL 8192U          /* cap bytes placed per write pass */

static USHORT g_ring, g_ringsz, g_half, g_vgpc;
static USHORT g_w;             /* write offset into the ring (bytes, 0..g_half) */
static USHORT g_unders = 0;    /* diag: times a write found the ring near-empty */
static int    g_up = 0;        /* DSP booted and ring ready */
static int    g_dac = 0;       /* CDDAC DAC input connected (FIRSTDAC != 0)? GLOBAL
                                  to the DSP - only the driver can track it correctly,
                                  since the VSD instance that empties it lives in a
                                  different process from the one that must refill */
static USHORT z[256];          /* zero block for silence (resident BSS) */
static USHORT g_vol = 0x7fff;  /* MUTEVGPC Q15 gain; persists across stop/boot */

#define VGPC_MUTE 2            /* vGPC +2 = MUTEVGPC (Q15 stream gain) */

void owl_pcm_setup( USHORT ring, USHORT ringsz, USHORT vgpc )
{
    g_ring = ring; g_ringsz = ringsz; g_half = (USHORT)( ringsz >> 1 );
    g_vgpc = vgpc; g_w = 0; g_up = 1;
    hw_dwr( (USHORT)( g_vgpc + VGPC_MUTE ), g_vol );   /* re-apply volume */
}

/* square-law Q15 gain per percent (0..100); precomputed so the driver needs no
   32-bit multiply/divide runtime helper */
static USHORT const g_voltab[101] = {
    0,3,13,29,52,82,118,161,210,265,
    328,396,472,554,642,737,839,947,1062,1183,
    1311,1445,1586,1733,1887,2048,2215,2389,2569,2756,
    2949,3149,3355,3568,3788,4014,4247,4486,4732,4984,
    5243,5508,5780,6059,6344,6635,6933,7238,7550,7867,
    8192,8523,8860,9204,9555,9912,10276,10646,11023,11406,
    11796,12193,12596,13005,13421,13844,14273,14709,15151,15600,
    16056,16518,16986,17462,17943,18431,18926,19428,19935,20450,
    20971,21498,22033,22573,23120,23674,24234,24801,25375,25955,
    26541,27134,27734,28340,28953,29572,30198,30830,31469,32115,
    32767,
};

/* set output volume 0..100% (square law, like the Linux /dev/mixer) */
void owl_pcm_volume( USHORT pct )
{
    if( pct > 100 ) pct = 100;
    g_vol = g_voltab[pct];
    if( g_up ) hw_dwr( (USHORT)( g_vgpc + VGPC_MUTE ), g_vol );
}

/* fill the whole ring (and its mirror) with zeros */
void owl_pcm_silence( void )
{
    USHORT w, i;
    if( !g_up ) return;
    for( i = 0; i < 256; i++ ) z[i] = 0;
    for( w = 0; w < g_ringsz; w = (USHORT)( w + sizeof z ) )
        hw_dwrite( (USHORT)( ( g_ring + w ) >> 1 ), z, 256 );
    g_w = 0;
}

/* diag: how many times a write found the ring near-empty (underrun) since boot */
USHORT owl_pcm_unders( void ) { return g_unders; }

/* Connect (on!=0) or disconnect (on==0) CDDAC000's input list.  Setting FIRSTDAC to 0
   empties the DAC's input so the task clocks silence to the codec no matter what is in
   the ring or where the free-running DPTR has wandered - this is the clean stop the
   Linux driver uses (mwplay.c: dwr MWBI0401.FIRSTDAC 0 at end of stream).  Unlinking the
   whole CDDAC task instead orphaned the DAC (drone); leaving it linked but still fed from
   the ring thrashed once the DPTR ran off.  Emptying just the input does neither.
   FIRSTDAC = vgpc reconnects it for the next stream. */
void owl_pcm_dac( USHORT on )
{
    if( !g_up ) return;        /* no PCM image loaded (e.g. MIDI/synth holds the DSP
                                  after MWDD_RESET): writing FIRSTDAC into a foreign
                                  image corrupts it.  Also keeps g_dac honest. */
    hw_dwr( (USHORT)SYM_MWBI0401_FIRSTDAC, on ? g_vgpc : 0 );
    g_dac = on ? 1 : 0;
}

/* output is going away (close): stop accepting PCM until the next boot */
void owl_pcm_shutdown( void )
{
    g_up = 0;
    g_w = 0;
    g_dac = 0;
}

/* write 44.1 kHz 16-bit stereo PCM; returns bytes consumed (0 = ring full) */
USHORT owl_pcm_write( UCHAR __far *buf, USHORT len )
{
    USHORT dptr, pos, consumed = 0;
    long   freeb;

    if( !g_up ) return len;        /* no DSP: discard so the caller completes */

    /* Reconnect the DAC input if a previous stream's stop/EOS left it empty
       (FIRSTDAC=0).  The DAC state is global to the DSP, but the VSD that emptied it
       runs in another process, so its per-process flag can't turn it back on for the
       next writer - and a direct OWLMW$ player (OwlAmp owlwave=1) never touches
       FIRSTDAC at all.  Doing it here covers both.  Before the DPTR math, since a
       disconnected DAC can leave the read pointer parked. */
    if( len && !g_dac ) owl_pcm_dac( 1 );

    /* locate the CDDAC000 read pointer (DPTR); it never wraps, so fold it back
       into [0, g_half) the same way mwplay does */
    dptr = hw_drd( (USHORT)( g_vgpc + 4 ) );
    pos  = (USHORT)( dptr - g_ring );
    if( pos >= g_ringsz ) {
        pos = (USHORT)( ( dptr - g_ring ) & ( g_half - 1 ) );
        hw_dwr( (USHORT)( g_vgpc + 4 ), (USHORT)( g_ring + pos ) );
    } else if( pos >= g_half ) {
        int k;
        for( k = 0; k < 8; k++ ) {
            USHORT p2;
            hw_dwr( (USHORT)( g_vgpc + 4 ), (USHORT)( g_ring + pos - g_half ) );
            p2 = (USHORT)( hw_drd( (USHORT)( g_vgpc + 4 ) ) - g_ring );
            if( p2 < g_half ) { pos = p2; break; }
            if( p2 < g_ringsz ) pos = p2;
        }
        if( k == 8 ) pos = (USHORT)( pos - g_half );
    }

    /* free space from our write ptr up to the read ptr (minus a 4-byte guard),
       modulo the half (a power of two, so mask instead of divide) */
    freeb = ( (long)pos - (long)g_w - 4 + 2L * g_half ) & (long)( g_half - 1 );
    /* diag: freeb is the gap ahead of our write ptr up to the DAC read ptr, i.e.
       g_half - (bytes buffered ahead of the DAC).  Near g_half means almost nothing
       is buffered = the DAC has caught up = an underrun (it is about to, or already
       did, read past our data and loop). */
    if( freeb >= (long)( g_half - 512U ) && g_unders != 0xffff ) g_unders++;
    if( freeb > (long)MAXFILL ) freeb = (long)MAXFILL;

    while( freeb >= 4 && (USHORT)( consumed + 4 ) <= len ) {
        USHORT chunk = (USHORT)( g_half - g_w );     /* bytes to end of half */
        USHORT want  = (USHORT)( len - consumed );
        USHORT __far *src;
        if( want > (USHORT)freeb ) want = (USHORT)freeb;
        if( want > chunk ) want = chunk;
        want &= 0xFFFCU;                              /* whole stereo frames */
        if( !want ) break;
        src = (USHORT __far *)( buf + consumed );
        hw_dwrite( (USHORT)( ( g_ring + g_w ) >> 1 ), src, (USHORT)( want >> 1 ) );
        if( g_w < MIRROR ) {                          /* keep the mirror current */
            USHORT m = (USHORT)( want > (USHORT)( MIRROR - g_w ) ? MIRROR - g_w : want );
            hw_dwrite( (USHORT)( ( g_ring + g_half + g_w ) >> 1 ), src, (USHORT)( m >> 1 ) );
        }
        g_w = (USHORT)( g_w + want );
        if( g_w >= g_half ) g_w = 0;
        consumed = (USHORT)( consumed + want );
        freeb -= want;
    }
    return consumed;
}
