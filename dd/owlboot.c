/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlboot.c - bring the Mwave DSP up, the OwlMwave way.

   The Mwave board is only powered and decoding its I/O window late in boot
   (IBM's board layer enables it AFTER CONFIG.SYS device-init), so a driver
   cannot boot the DSP from its INIT routine - the ports read 0xffff there.
   So we split it:
     owl_stage_fw()  runs at INIT only, reads \OWLWAVE\OWLMW.IMG into RAM
                     (file I/O is legal at init), keeps it resident.
     owl_boot_dsp()  is RESIDENT, runs on first OPEN (board is live by then):
                     reset -> load image -> board/codec/CDDAC bring-up, all
                     pure port I/O.  No Dos* calls, no DosWrite - it reports
                     by return code (OWLB_*), surfaced through the STATUS ioctl.
   Ported from the proven os2/mwplay.c boot path; symbol addresses in owlsym.h,
   port primitives in owlhw.h. */
#include "devdefs.h"
#include "devreqp.h"
#include "mwdd.h"
#include "owlhw.h"
#include "owlpcm.h"
#include "owlsym.h"
#include "owlboot.h"
#include "owldma.h"
/* resident: default _TEXT/_DATA (no INIT segment pragma) */

#define SPINS   250000UL       /* bwait() poll cap - bounds a FAILED boot to ~1s
                                  per step (healthy waits finish near-instantly);
                                  keeps a post-resume boot from hanging RP_OPEN */
#define DELAYN  60000UL        /* short settle spin */

/* ---- firmware image, staged at INIT, kept resident for (re)boot ---- */
UCHAR  owl_fw[24000];
int    owl_fw_ok = 0;
USHORT owl_fw_words = 0;
static USHORT fwlen, fp;
static ULONG  ibuf[512];
static USHORT z[256], fb[38];

/* ---- INIT-only: read the firmware off disk (ws() is fine at init) ---- */
static USHORT retw;
static void ws( char *s ) { USHORT n = 0; while( s[n] ) n++; DosWrite( 1, s, n, &retw ); }

int owl_stage_fw( void )
{
    HFILE h; USHORT action, act, rc;
    owl_fw_ok = 0;
    if( DosOpen( (PSZ)"\\OWLWAVE\\OWLMW.IMG", &h, &action, 0L, 0, 0x01, 0x0040, 0L ) ) {
        ws( "  firmware \\OWLWAVE\\OWLMW.IMG not found - audio disabled.\r\n" );
        return -1;
    }
    rc = DosRead( h, owl_fw, (USHORT)sizeof owl_fw, &act );
    DosClose( h );
    if( rc || act < 8 ) { ws( "  firmware read error - audio disabled.\r\n" ); return -1; }
    fwlen = act;
    owl_fw_ok = 1;
    return 0;
}

/* ---- resident bring-up (runs at OPEN time, task context) ---- */
static USHORT g16( void ) { USHORT v = (USHORT)( owl_fw[fp] | ( owl_fw[fp + 1] << 8 ) ); fp += 2; return v; }
static ULONG  g32( void ) { ULONG a = g16(); return a | ( (ULONG)g16() << 16 ); }

static void settle( void ) { unsigned long t; for( t = 0; t < DELAYN; t++ ) (void)hw_ctrl(); }

/* poll a D-store word until it matches (want>=0) or is non-zero (want<0) */
static int bwait( USHORT byteaddr, int want, unsigned long cap )
{
    unsigned long t;
    for( t = 0; t < cap; t++ ) {
        USHORT v = hw_drd( byteaddr );
        if( want < 0 ? v != 0 : v == (USHORT)want ) return 0;
    }
    return -1;
}

/* DONERT must keep advancing and ERRIDENT stay clear, or the OS stopped */
static int health( void )
{
    USHORT a = hw_drd( SYM_DONERT ), b, e;
    settle();
    b = hw_drd( SYM_DONERT );
    e = hw_drd( SYM_ERRIDENT );
    return ( a == b || e ) ? -1 : 0;
}

static int load_image( void )
{
    USHORT nrec, k, j;
    unsigned long total = 0;
    if( owl_fw[0] != 'M' || owl_fw[1] != 'W' || owl_fw[2] != 'I' || owl_fw[3] != 'M' )
        return OWLB_BADIMG;
    fp = 4; (void)g16(); nrec = g16();
    for( k = 0; k < nrec; k++ ) {
        USHORT kind = owl_fw[fp], addr, n, done, m;
        fp += 2;                      /* kind byte + pad byte */
        addr = g16(); n = g16();
        if( kind == 'I' ) {
            for( done = 0; done < n; done += m ) {
                m = (USHORT)( n - done > 512 ? 512 : n - done );
                for( j = 0; j < m; j++ ) ibuf[j] = g32() & 0xffffffUL;
                hw_iwrite( (USHORT)( addr + done ), (ULONG __far *)ibuf, m );
            }
        } else {                      /* D-store: words are LE in owl_fw[] already */
            hw_dwrite( addr, (USHORT __far *)&owl_fw[fp], n );
            fp = (USHORT)( fp + n * 2 );
        }
        total += n;
    }
    owl_fw_words = (USHORT)total;
    return OWLB_OK;
}

static int boot_steps( void )
{
    unsigned long ring, ringsz, vgpc, fmcd, fma, dds, tcb, w;
    USHORT d0, j, md;

    /* 3. start the DSP OS */
    hw_start();
    d0 = hw_drd( SYM_DONERT );
    settle();
    if( hw_drd( SYM_DONERT ) == d0 ) return OWLB_NOSTART;

    /* board init (INIX0430) */
    dds = SYM_TASK_INIX0430_DDS;
    hw_dwr( (USHORT)( dds - 4 ), hw_drd( SYM_NRT1FTCB ) );
    hw_dwr( SYM_NRT1FTCB, (USHORT)dds );
    if( bwait( SYM_DONEINIT, -1, SPINS ) ) return OWLB_BOARDINIT;

    /* silent virtual GPC ring feeding CDDAC000 */
    ring = SYM_RES_RING; ringsz = SYM_RES_RING_SIZE; vgpc = SYM_RES_VGPC;
    for( j = 0; j < 256; j++ ) z[j] = 0;
    for( w = 0; w < ringsz; w += sizeof z )
        hw_dwrite( (USHORT)( ( ring + w ) / 2 ), (USHORT __far *)z, 256 );
    hw_dwr( (USHORT)( vgpc + 0 ), 0 );
    hw_dwr( (USHORT)( vgpc + 2 ), 0x7fff );
    hw_dwr( (USHORT)( vgpc + 4 ), (USHORT)ring );
    hw_dwr( (USHORT)( vgpc + 6 ), (USHORT)ringsz );
    hw_dwr( SYM_MWBI0401_FIRSTDAC, (USHORT)vgpc );

    /* CDDAC frame manager */
    fmcd = SYM_RES_FM_CDDAC;
    for( j = 0; j < 38; j++ ) fb[j] = 0;
    fb[0x06 / 2] = (USHORT)SYM_CDINT;
    fb[0x12 / 2] = 32;
    fb[0x14 / 2] = 0x0082;
    fb[0x16 / 2] = (USHORT)SYM_SCHEDLER;
    fb[0x1a / 2] = (USHORT)SYM_FM;
    hw_dwrite( (USHORT)( fmcd / 2 ), (USHORT __far *)fb, 38 );
    if( hw_drd( SYM_ACTIVATE ) ) return OWLB_FMBUSY;
    hw_dwr( SYM_ACTLIST, (USHORT)fmcd );
    hw_dwr( SYM_ACTIVATE, 1 );
    if( bwait( SYM_ACTIVATE, 0, SPINS ) ) return OWLB_FMACK;
    if( health() ) return OWLB_FMHEALTH;

    /* MEIO on the AIC1 frame manager + codec power-up */
    fma = SYM_RES_FM_AIC1;
    for( j = 0; j < 38; j++ ) fb[j] = 0;
    fb[0x06 / 2] = (USHORT)SYM_AICINT1;
    fb[0x12 / 2] = 32;
    fb[0x14 / 2] = 0x0012;
    fb[0x16 / 2] = (USHORT)SYM_SCHEDLER;
    fb[0x1a / 2] = (USHORT)SYM_FM;
    hw_dwrite( (USHORT)( fma / 2 ), (USHORT __far *)fb, 38 );
    hw_dwr( SYM_ACTLIST, (USHORT)fma );
    hw_dwr( SYM_ACTIVATE, 1 );
    if( bwait( SYM_ACTIVATE, 0, SPINS ) ) return OWLB_AICACK;
    dds = SYM_TASK_MEIO_DDS; tcb = SYM_TASK_MEIO_TCB;
    hw_dwr( (USHORT)( tcb + 0x0e ), (USHORT)SYM_TASK_MEIO_ACTV );
    hw_dwr( (USHORT)( tcb + 0x0c ), hw_drd( (USHORT)( fma + 0x18 ) ) );
    hw_dwr( (USHORT)( fma + 0x18 ), (USHORT)dds );
    if( health() ) return OWLB_MEIOLINK;
    hw_dwr( SYM_MEIO0430_CD_REQUEST, 0xffff );
    if( bwait( SYM_MEIO0430_CD_STATE, 9, SPINS ) ) return OWLB_CDSTATE;
    md = (USHORT)SYM_MEIO0430_MEIODATA;
    hw_dwr( md, 0x0000 );
    hw_dwr( (USHORT)( md + 2 ), 0x00ff );
    hw_dwr( SYM_MEIO0430_MEIO_CMD, 2 );
    if( bwait( SYM_MEIO0430_MEIO_CMD, 0, SPINS ) ) return OWLB_MEIOCMD;

    /* CDDAC000 playback task on the CDDAC frame manager */
    dds = SYM_TASK_CDDAC000_DDS; tcb = SYM_TASK_CDDAC000_TCB;
    hw_dwr( (USHORT)( tcb + 0x0e ), (USHORT)SYM_TASK_CDDAC000_ACTV );
    hw_dwr( (USHORT)( tcb + 0x0c ), hw_drd( (USHORT)( fmcd + 0x18 ) ) );
    hw_dwr( (USHORT)( fmcd + 0x18 ), (USHORT)dds );
    if( health() ) return OWLB_TASKLINK;

    /* hand the ring to the resident PCM streaming engine */
    owl_pcm_setup( (USHORT)ring, (USHORT)ringsz, (USHORT)vgpc );
    return OWLB_OK;
}

/* resident: full DSP bring-up.  Returns OWLB_OK or an OWLB_* step code. */
int owl_boot_dsp( void )
{
    int rc;
    if( !owl_fw_ok ) return OWLB_NOFW;
    dma_mask();            /* PCM never bus-masters; ensure ch7 is masked before reset */
    hw_reset_halted();
    rc = load_image();
    if( rc ) return rc;
    return boot_steps();
}

/* Stop output without tearing down the DSP.  Zero the ring but LEAVE the CDDAC000
   playback task linked in the frame manager: an always-linked task keeps clocking the
   (now silent) ring into the DAC, so the codec stays quiet.  We used to unlink it
   here, which orphaned the DAC - with nothing feeding it, it droned its last sample
   until the next full DSP start (e.g. OwlAmp opening the device) relinked a task.  A
   short sound that had already drained to silence unlinked clean, which hid the bug.
   The DSP OS, codec and ring stay up, so owl_dsp_start() resumes instantly. */
void owl_dsp_stop( void )
{
    owl_pcm_silence();                                   /* zero the ring -> silence */
    owl_pcm_dac( 0 );                                    /* empty the DAC input list (FIRSTDAC=0) */
    owl_pcm_shutdown();                                  /* stop taking PCM (host side) */
}

/* Is the DSP OS still actually running?  After an APM suspend/resume (or any
   halt/reset) the DSP OS stops, so the free-running frame counter DONERT no
   longer advances; the control reg may also read 0xffff until MWBD0400
   re-enables the board.  Either means we must reload the DSP. */
int owl_dsp_alive( void )
{
    USHORT a, b;
    if( hw_ctrl() == 0xffff ) return 0;              /* board powered down */
    a = hw_drd( (USHORT)SYM_DONERT );
    settle();
    b = hw_drd( (USHORT)SYM_DONERT );
    return a != b;                                   /* running iff it advanced */
}

/* Re-arm streaming.  owl_dsp_stop() now leaves the CDDAC000 task linked, so normally
   it is already at the frame-manager head and we only re-init the ring/volume.  Link
   it only if it is not already there (idempotent - a blind re-link would point the
   task's next at itself and wedge the frame-manager chain). */
void owl_dsp_start( void )
{
    USHORT fmcd = (USHORT)SYM_RES_FM_CDDAC, tcb = (USHORT)SYM_TASK_CDDAC000_TCB,
           dds = (USHORT)SYM_TASK_CDDAC000_DDS;
    if( hw_drd( (USHORT)( fmcd + 0x18 ) ) != dds ) {     /* not linked -> link at head */
        hw_dwr( (USHORT)( tcb + 0x0c ), hw_drd( (USHORT)( fmcd + 0x18 ) ) );
        hw_dwr( (USHORT)( fmcd + 0x18 ), dds );
    }
    owl_pcm_setup( (USHORT)SYM_RES_RING, (USHORT)SYM_RES_RING_SIZE, (USHORT)SYM_RES_VGPC );
    owl_pcm_dac( 1 );                                    /* reconnect the DAC input (FIRSTDAC=vgpc) */
}
