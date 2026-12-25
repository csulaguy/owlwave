/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owldma.h - sub-16MB locked contiguous DMA buffer for the wavetable synth.
   PCM output uses port I/O (no DMA), but IBM's SYN22K synth bus-masters sample
   data straight from host RAM, so it needs a physically contiguous buffer below
   the 16 MB ISA DMA ceiling.  Allocated once at INIT (low memory, unfragmented).
   See docs/MIDI.md. */
#ifndef OWLDMA_H
#define OWLDMA_H

#define OWLD_OK        0
#define OWLD_ALLOCFAIL 1   /* AllocPhys failed outright */
#define OWLD_ABOVE16M  2   /* got memory, but not below the 16 MB ISA DMA ceiling */

extern ULONG dma_phys;     /* physical address of the DMA buffer (0 = none) */
extern ULONG dma_size;     /* its size in bytes */
extern int   dma_rc;       /* OWLD_* result of dma_init() */

int dma_init( void );      /* INIT context only: AllocPhys + verify < 16 MB */

/* copy to/from the DMA buffer at byte offset `off` (<= 32 KB per call; the
   caller chunks larger transfers).  Returns bytes moved, 0 on error. */
USHORT dma_write( ULONG off, UCHAR __far *src, USHORT len );
USHORT dma_read ( ULONG off, UCHAR __far *dst, USHORT len );

void dma_cascade( void );  /* put ISA DMA2 ch7 in cascade mode for DSP bus-master */
void dma_mask( void );     /* mask ISA DMA2 ch7 - call before any DSP reset/reboot */

#endif
