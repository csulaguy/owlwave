/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* OWLMW$ INIT (discardable): save DevHlp, probe the DSP, report verbosely. */
#include "devdefs.h"
#include <i86.h>
#include <conio.h>
#include "devreqp.h"
#include "devaux.h"
#include "mwdd.h"
#include "owlboot.h"
#include "owldma.h"
#pragma code_seg ( "_INITCODE" ) ;
#pragma data_seg ( "_INITDATA", "INITDATA" ) ;
#pragma intrinsic(inpw,outpw)

extern USHORT OffFinalCS;
extern USHORT OffFinalDS;

static USHORT ret;
static char   hx[8];

static USHORT slen( char *s ) { USHORT n = 0; while( s[n] ) n++; return n; }
static void   ws( char *s )   { DosWrite( 1, s, slen( s ), &ret ); }

/* print "<label>0x????\r\n" (or ...0x?? for a byte) */
static void whex( char *label, USHORT v, int bytewide )
{
    static char h[] = "0123456789abcdef";
    char *p = hx;
    ws( label );
    *p++ = '0'; *p++ = 'x';
    if( !bytewide ) { *p++ = h[( v >> 12 ) & 0xf]; *p++ = h[( v >> 8 ) & 0xf]; }
    *p++ = h[( v >> 4 ) & 0xf]; *p++ = h[v & 0xf];
    *p++ = '\r'; *p++ = '\n'; *p = 0;
    ws( hx );
}

void StratInit( REQP_INIT FAR *rp )
{
    USHORT c;

    DevHlp = rp->in.devhlp;

    ws( "\r\nOwlMwave audio driver for OS/2 v0.1 - OWL suite (Paul Khoury) - device OWLMW$\r\n" );
    ws( "  staging OwlMwave firmware...\r\n" );
    if( owl_stage_fw() == 0 )
        ws( "  firmware staged - the DSP boots on first open of OWLMW$.\r\n" );
    else
        ws( "  *** firmware not staged - OWLMW$ will stay silent. ***\r\n" );

    /* allocate the wavetable synth's ISA-DMA buffer now (INIT = low, unfragmented)
       and report where it landed: it must be below the 16 MB ISA bus-master ceiling */
    ws( "  allocating synth DMA buffer (sub-16MB)...\r\n" );
    dma_init();
    whex( "    phys high word    = ", (USHORT)( dma_phys >> 16 ), 0 );
    whex( "    phys low word     = ", (USHORT)( dma_phys & 0xffff ), 0 );
    if( dma_rc == OWLD_OK )
        ws( "    DMA buffer OK - below 16MB, usable for the synth.\r\n" );
    else if( dma_rc == OWLD_ABOVE16M )
        ws( "    *** DMA buffer is ABOVE 16MB - unusable for ISA DMA (need VMAlloc). ***\r\n" );
    else
        ws( "    *** AllocPhys failed - no synth DMA buffer. ***\r\n" );

    c = inpw( mw_base + MW_CTRL );
    whex( "  board I/O at init   = ", c, 0 );
    if( c == 0xffff )
        ws( "  (board not powered yet at init - expected; it comes up later)\r\n\r\n" );
    else
        ws( "  (board already live at init)\r\n\r\n" );

    rp->out.units   = 0;
    rp->out.finalcs = FP_OFF( &OffFinalCS );
    rp->out.finalds = FP_OFF( &OffFinalDS );
    rp->header.status |= RPDONE;
}
