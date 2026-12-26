/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* OWLMW$ resident strategy: request dispatch + the DSP port interface. */
#include "devdefs.h"
#include <conio.h>
#include "devreqp.h"
#include "devaux.h"
#include "mwdd.h"
#include "owlhw.h"
#include "owlpcm.h"
#include "owlboot.h"
#include "owldma.h"
#pragma intrinsic(inpw,outpw)

ULONG  DevHlp;                 /* set by StratInit */
USHORT mw_base = 0x4e30;       /* Mwave I/O base */

/* DSP boot is lazy: the board is only powered late in boot, so we boot on the
   first OPEN (board live by then) and retry on each open until it succeeds. */
static int    owl_bootrc = OWLB_NOFW;   /* last owl_boot_dsp() result */
static USHORT owl_boots  = 0;           /* count of full DSP (re)boots since load */

/* Open reference count.  OWLMW$ is one shared output: the DSP's single CDDAC ring.
   Every opener (an MMPM app via the VSD, a direct player such as OwlAmp, owlmidi's
   PCM path) gets its own handle, but they all feed the one ring.  The DSP must be
   started on the FIRST open (0->1) and stopped only on the LAST close (1->0).
   Starting/stopping per-handle was the "a system sound kills the song" bug: when a
   short sound opened then closed over a playing stream, its RP_CLOSE ran
   owl_dsp_stop() -> g_up=0, after which owl_pcm_write() silently discarded the
   survivor's PCM forever, and a later RP_OPEN reset the ring write pointer under it.
   (Concurrent writers still interleave in the one ring - that needs the VSD mixer -
   but with the count the survivor is no longer killed; it recovers on its next
   write.) */
static int    owl_opens  = 0;

USHORT hw_ctrl( void ) { return inpw( mw_base + MW_CTRL ); }

/* D-store block transfer through the ports (DOSXAPI seg 12 protocol) */
static void dxfer( int wr, USHORT addr, USHORT __far *buf, USHORT n )
{
    USHORT c = inpw( mw_base ), a = inpw( mw_base + MW_ADDR ), i;
    outpw( mw_base, (USHORT)( c & 0xfb7f ) );
    outpw( mw_base + MW_ADDR, addr );
    if( wr ) for( i = 0; i < n; i++ ) outpw( mw_base + MW_DATA, buf[i] );
    else     for( i = 0; i < n; i++ ) buf[i] = inpw( mw_base + MW_DATA );
    outpw( mw_base + MW_ADDR, a );
    outpw( mw_base, c );
}

/* I-store block transfer: 24-bit words carried in ULONGs (mwio.c MWX_IWRITE) */
static void ixfer( int wr, USHORT addr, ULONG __far *buf, USHORT n )
{
    USHORT c = inpw( mw_base ), a = inpw( mw_base + MW_ADDR ), i;
    outpw( mw_base, (USHORT)( ( c & 0xfb7f ) | 0x0400 ) );
    if( wr ) for( i = 0; i < n; i++ ) {
        outpw( mw_base + MW_ADDR, (USHORT)( addr + i ) );
        outpw( mw_base + 0xa, (USHORT)buf[i] );
        outpw( mw_base + MW_DATA, (USHORT)( buf[i] >> 16 ) );
    } else for( i = 0; i < n; i++ ) {
        USHORT lo, hi;
        outpw( mw_base + MW_ADDR, (USHORT)( addr + i ) );
        lo = inpw( mw_base + 0xa );
        hi = inpw( mw_base + MW_DATA );
        buf[i] = ( (ULONG)hi << 16 ) | lo;
    }
    outpw( mw_base + MW_ADDR, a );
    outpw( mw_base, c );
}

/* config-space read (mwhwos2.h mw_cfg_read) */
USHORT hw_cfg_read( USHORT idx )
{
    USHORT c = (USHORT)( ( inpw( mw_base ) | MW_C_CONFIG ) & 0xfbff ), v;
    outpw( mw_base, c );
    outpw( mw_base + MW_ADDR, idx );
    v = inpw( mw_base + MW_DATA );
    outpw( mw_base, (USHORT)( c & 0xff7f ) );
    return v;
}

void hw_reset_halted( void )
{
    USHORT c = (USHORT)( inpw( mw_base ) | MW_C_RESET );
    outpw( mw_base, c );
    outpw( mw_base, (USHORT)( c & 0x7fff ) );
    c = (USHORT)( inpw( mw_base ) | 0x8000 );
    outpw( mw_base, c );
    outpw( mw_base, (USHORT)( c & 0xdfff ) );
}

void hw_start( void ) { outpw( mw_base, (USHORT)( inpw( mw_base ) & 0x7fff ) ); }

/* block/word helpers shared with the boot code (owlhw.h) */
void hw_dwrite( USHORT waddr, USHORT __far *buf, USHORT n ) { dxfer( 1, waddr, buf, n ); }
void hw_dread ( USHORT waddr, USHORT __far *buf, USHORT n ) { dxfer( 0, waddr, buf, n ); }
void hw_iwrite( USHORT waddr, ULONG  __far *buf, USHORT n ) { ixfer( 1, waddr, buf, n ); }
USHORT hw_drd( USHORT byteaddr ) { USHORT v; dxfer( 0, (USHORT)( byteaddr >> 1 ), &v, 1 ); return v; }
void   hw_dwr( USHORT byteaddr, USHORT v ) { dxfer( 1, (USHORT)( byteaddr >> 1 ), &v, 1 ); }

static void StratIOCtl( REQP_IOCTL FAR *rp )
{
    MWDD_XFER __far *x = (MWDD_XFER __far *)rp->parm;
    if( rp->category != MWDD_CAT ) { rp->header.status |= RPDONE; return; }
    /* the port-protocol calls carry the I/O base in parm; the DMA calls use a
       different parm layout (MWDD_DMAXFER) and must not be read as MWDD_XFER.
       STATUS/PROBE only REPORT the base, so they may be called with no parm block
       at all - we must not dereference x for them (a null/garbage parm there GP-
       faults ring-0 and traps the box).  The x->base test is LAST so it is reached
       only for the port calls that really carry a valid MWDD_XFER; base==0 then
       means "keep the current base" rather than driving port 0x0000. */
    if( x && rp->function != MWDD_DMAINFO
          && rp->function != MWDD_DMAWRITE && rp->function != MWDD_DMAREAD
          && rp->function != MWDD_DMACASCADE
          && rp->function != MWDD_STATUS && rp->function != MWDD_PROBE
          && x->base )
        mw_base = x->base;
    switch( rp->function ) {
    case MWDD_PROBE: {
        MWDD_PROBEINFO __far *pi = (MWDD_PROBEINFO __far *)rp->data;
        USHORT c = hw_ctrl();
        pi->ctrl = c; pi->chipid = (USHORT)( c & MW_C_IDMASK ); pi->base = mw_base;
        break; }
    case MWDD_DWRITE: dxfer( 1, x->addr, (USHORT __far *)rp->data, x->count ); break;
    case MWDD_DREAD:  dxfer( 0, x->addr, (USHORT __far *)rp->data, x->count ); break;
    case MWDD_IWRITE: ixfer( 1, x->addr, (ULONG  __far *)rp->data, x->count ); break;
    case MWDD_IREAD:  ixfer( 0, x->addr, (ULONG  __far *)rp->data, x->count ); break;
    case MWDD_CFGREAD: *(USHORT __far *)rp->data = hw_cfg_read( x->addr ); break;
    case MWDD_STATUS: {
        MWDD_STATUSINFO __far *si = (MWDD_STATUSINFO __far *)rp->data;
        si->ctrl = hw_ctrl(); si->bootrc = (USHORT)owl_bootrc;
        si->up = (USHORT)( owl_bootrc == OWLB_OK ); si->words = owl_fw_words;
        si->base = mw_base; si->boots = owl_boots; si->unders = owl_pcm_unders();
        break; }
    case MWDD_VOLUME: owl_pcm_volume( x->count ); break;
    case MWDD_DMAINFO: {
        MWDD_DMAINFO_T __far *di = (MWDD_DMAINFO_T __far *)rp->data;
        di->phys = dma_phys; di->size = dma_size; di->rc = (USHORT)dma_rc;
        break; }
    case MWDD_DMAWRITE: {
        MWDD_DMAXFER __far *dx = (MWDD_DMAXFER __far *)rp->parm;
        dma_write( dx->off, (UCHAR __far *)rp->data, dx->len );
        break; }
    case MWDD_DMAREAD: {
        MWDD_DMAXFER __far *dx = (MWDD_DMAXFER __far *)rp->parm;
        dma_read( dx->off, (UCHAR __far *)rp->data, dx->len );
        break; }
    case MWDD_DMACASCADE: dma_cascade(); break;
    case MWDD_SILENCE: owl_pcm_silence(); break;
    case MWDD_DAC: owl_pcm_dac( x->count ); break;
    case MWDD_RESET:
        /* a user program (owlsyn/owlmidi) is taking the DSP to load its own
           image: mask ch7 FIRST (a reset with the DSP still able to bus-master
           can wedge the box), halt it, and mark our PCM boot gone so RP_CLOSE
           won't write play.img symbols into the foreign image and the next PCM
           open does a full (retried) reload instead of a stale instant-restart.
           Both apps RESET before enabling the cascade, so this also leaves ch7
           masked at synth start-up. */
        dma_mask();
        hw_reset_halted();
        owl_bootrc = OWLB_NOSTART;
        owl_pcm_shutdown();      /* g_up=0: with the open ref-count a system sound can
                                    now JOIN the device while owlsyn/owlmidi hold it;
                                    clearing g_up makes owl_pcm_write() discard that
                                    sound's PCM and owl_pcm_dac() no-op, instead of
                                    scribbling PCM-image writes into the synth image */
        break;
    case MWDD_START: hw_start(); break;
    default: rp->header.status |= RPERR_COMMAND;
    }
    rp->header.status |= RPDONE;
}

/* RP_WRITE: 44.1 kHz 16-bit stereo PCM to the DSP ring.  The packet gives the
   buffer's physical address + byte count; map it, hand it to owl_pcm_write, and
   report how many bytes we took (the rest the app re-writes when room frees). */
static void StratWrite( REQP_RWV FAR *rp )
{
    PVOID  virt;
    USHORT done = 0;
    if( rp->count && DevPhysToVirt( rp->transaddr, rp->count, &virt ) == 0 )
        done = owl_pcm_write( (UCHAR __far *)virt, rp->count );
    rp->count = done;
    rp->header.status |= RPDONE;
}

#pragma aux STRATEGY __far __parm [__es __bx];
#pragma aux (STRATEGY) Strategy;
VOID Strategy( REQP_ANY FAR *rp )
{
    switch( rp->header.command ) {
    case RP_INIT:   StratInit( (REQP_INIT FAR *)rp ); break;
    case RP_OPEN:
        /* Only the FIRST open touches the DSP.  First open boots it (board is live
           by now; retry until it comes up) or, if it is already booted, re-arms the
           stream.  Any additional open just joins the shared ring - it must NOT call
           owl_dsp_start(), which would reset the ring write pointer out from under a
           stream that is already playing. */
        if( owl_opens == 0 && owl_fw_ok ) {
            /* if the DSP was up but lost its state (APM resume), force a reload */
            if( owl_bootrc == OWLB_OK && !owl_dsp_alive() ) owl_bootrc = OWLB_NOSTART;
            if( owl_bootrc != OWLB_OK ) {
                /* reload PCM; the bring-up is flaky after a foreign image or a
                   resume, so retry a few times (each attempt re-resets) */
                int t;
                for( t = 0; t < 4; t++ ) {
                    owl_bootrc = owl_boot_dsp(); owl_boots++;
                    if( owl_bootrc == OWLB_OK ) break;
                }
            } else {
                owl_dsp_start();
            }
        }
        owl_opens++;
        rp->header.status |= RPDONE;
        break;
    case RP_CLOSE:
        /* Only the LAST close stops the DSP.  While any other handle is still open,
           the ring must keep running for it - stopping here was what killed a playing
           stream when a short sound closed over it.  On the last close, stop cleanly
           without a full re-boot: empty the DAC input so the codec goes silent, but
           leave the DSP booted for an instant restart on the next open. */
        if( owl_opens > 0 ) owl_opens--;
        if( owl_opens == 0 && owl_bootrc == OWLB_OK ) owl_dsp_stop();
        rp->header.status |= RPDONE;
        break;
    case RP_IOCTL:  StratIOCtl( (REQP_IOCTL FAR *)rp ); break;
    case RP_WRITE:  StratWrite( (REQP_RWV FAR *)rp ); break;
    case RP_SHUTDOWN:
        /* System shutting down (enabled by the level-3 header + CAP_SHUTDOWN in
           header.c).  Silence the DSP so it can't be left clocking the ring tail -
           the drone heard after the WPS shutdown sound.  Shutdown arrives in two
           phases; stopping is idempotent, so we do it on either.  Port I/O only,
           which is safe at shutdown time. */
        if( owl_bootrc == OWLB_OK ) owl_dsp_stop();
        rp->header.status |= RPDONE;
        break;
    default:        rp->header.status = RPERR_COMMAND | RPDONE;
    }
}
