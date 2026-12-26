/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlpcm.h - PCM streaming engine (owlpcm.c).  Include after devdefs.h. */
#ifndef OWLPCM_H
#define OWLPCM_H
void   owl_pcm_setup( USHORT ring, USHORT ringsz, USHORT vgpc );  /* from boot */
USHORT owl_pcm_write( UCHAR __far *buf, USHORT len );             /* RP_WRITE */
void   owl_pcm_silence( void );                                   /* zero the ring */
void   owl_pcm_shutdown( void );                                  /* mark output down */
void   owl_pcm_volume( USHORT pct );        /* 0..100%, square-law -> MUTEVGPC Q15 */
USHORT owl_pcm_unders( void );              /* diag: near-empty (underrun) count */
void   owl_pcm_dac( USHORT on );            /* FIRSTDAC: 1=connect DAC input, 0=empty it */
#endif
