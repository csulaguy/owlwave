/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owldma.c - allocate the wavetable synth's sub-16MB ISA-DMA buffer at INIT.

   The 16-bit DevHlp AllocPhys (0x18) is a fixed, physically contiguous block,
   but it has no "below 16 MB" flag - only "above 1 MB" (DH=0) vs "below 1 MB"
   (DH=1).  Our own STATUS notes worried it hands out the top of memory first;
   the EDM2 driver FAQ says 16-bit mem DevHlps return < 16 MB.  They disagree,
   so we allocate, then VERIFY phys + size <= 16 MB and report it - one hardware
   read settles it.  (If it lands high we switch to the 32-bit VMAlloc, which has
   a VMDHA_16M flag but returns a flat address a 16-bit PDD must convert.) */
#include "devdefs.h"
#include "devreqp.h"
#include "devaux.h"
#include "mwdd.h"
#include "owldma.h"

ULONG dma_phys = 0;
ULONG dma_size = 0;
int   dma_rc   = OWLD_ALLOCFAIL;

#define DMA_SIZE  0x80000UL      /* 512 KB - enough for a working sample set; tune later */
#define ISA_CEIL  0x1000000UL    /* 16 MB ISA bus-master ceiling (24-bit addresses) */

/* AllocPhys (DevHlp 0x18): AX = size high word, BX = size low word, DH = region
   (0 = above 1 MB), DL = 0x18.  Exit: carry clear -> AX:BX = phys (AX high, BX
   low); carry set -> AX = error.  INIT-callable.  Returns 0 on success and
   stores the 32-bit physical address through `out`. */
static USHORT alloc_phys( USHORT sz_hi, USHORT sz_lo, ULONG __far *out );
#pragma aux alloc_phys =       \
    "xor dh,dh"                \
    "mov dl,18h"               \
    "call dword ptr DevHlp"    \
    "mov es:[di+0],bx"         \
    "mov es:[di+2],ax"         \
    "setc al"                  \
    "xor ah,ah"                \
    __parm [__ax] [__bx] [__es __di] \
    __modify [__ax __bx __dx]  \
    __value [__ax]

int dma_init( void )
{
    ULONG phys = 0;

    if( alloc_phys( (USHORT)( DMA_SIZE >> 16 ), (USHORT)( DMA_SIZE & 0xffff ), &phys ) ) {
        dma_rc = OWLD_ALLOCFAIL;
        return dma_rc;
    }
    dma_phys = phys;
    dma_size = DMA_SIZE;
    if( phys == 0 || phys > ISA_CEIL || phys + DMA_SIZE > ISA_CEIL ) {
        dma_rc = OWLD_ABOVE16M;    /* unusable for ISA bus-master DMA */
        return dma_rc;
    }
    dma_rc = OWLD_OK;
    return dma_rc;
}

#define DMA_CHUNK 0x8000U    /* <= 64 KB so one PhysToVirt segment covers it */

/* Map a <=32KB window of the buffer with PhysToVirt and copy.  No other DevHlp
   may be called while the mapped pointer is live, so the copy loop stands alone. */
USHORT dma_write( ULONG off, UCHAR __far *src, USHORT len )
{
    PVOID virt; USHORT i; UCHAR __far *d;
    if( !dma_phys || len > DMA_CHUNK || off + (ULONG)len > dma_size ) return 0;
    if( DevPhysToVirt( dma_phys + off, len, &virt ) ) return 0;
    d = (UCHAR __far *)virt;
    for( i = 0; i < len; i++ ) d[i] = src[i];
    return len;
}

USHORT dma_read( ULONG off, UCHAR __far *dst, USHORT len )
{
    PVOID virt; USHORT i; UCHAR __far *s;
    if( !dma_phys || len > DMA_CHUNK || off + (ULONG)len > dma_size ) return 0;
    if( DevPhysToVirt( dma_phys + off, len, &virt ) ) return 0;
    s = (UCHAR __far *)virt;
    for( i = 0; i < len; i++ ) dst[i] = s[i];
    return len;
}

/* Byte OUT to an ISA port (the DMA controller registers are byte-wide; the
   DSP-port code uses word OUT, which would clobber the neighbouring register). */
static void outb( USHORT port, UCHAR val );
#pragma aux outb = "out dx,al" __parm [__dx] [__al] __modify [];

/* Put the 2nd 8237's channel 4 (cascade for channels 4-7) into cascade mode so
   the DSP can bus-master the ISA bus for sample fetches.  Mask the channel,
   set cascade mode (0xc0) on channel 0 of the 2nd controller (= channel 4),
   then unmask.  Ports: 0xd4 = DMA2 single-mask, 0xd6 = DMA2 mode. */
void dma_cascade( void )
{
    outb( 0xd4, 0x07 );   /* mask channel (bit2=1), channel 3-of-DMA2 selector */
    outb( 0xd6, 0xc3 );   /* mode: cascade (0xc0) | channel 3 */
    outb( 0xd4, 0x03 );   /* unmask channel */
}

/* Mask ISA DMA2 channel 7 so the DSP can no longer bus-master the ISA bus.
   MUST happen before the DSP is reset/halted/powered down and before a warm
   reboot: a reset with ch7 still in cascade can wedge the machine (the DSP's
   bus-master state is sticky across a warm boot).  See docs/STATUS.md. */
void dma_mask( void )
{
    outb( 0xd4, 0x07 );   /* set mask bit on channel 3-of-DMA2 (= system ch7) */
}
