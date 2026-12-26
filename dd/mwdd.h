/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* mwdd.h - OWLMW$ single-file OS/2 physical device driver: shared defs.
   One .SYS replaces IBM's MWAVEDD/MEIO0430/MWBD0400 + loader DLLs for audio.
   PCM output uses I/O ports (no ISA DMA), so the >16 MB limit never applies to
   it; the wavetable synth (SYN22K) bus-masters samples from RAM and so needs a
   sub-16MB DMA buffer (see owldma.h / docs/MIDI.md). */
#ifndef MWDD_H
#define MWDD_H
/* the including .c must include devdefs.h and devreqp.h first (they are
   not guarded, so we must not pull them in twice per translation unit) */

/* Mwave port protocol (see ../mwhwos2.h, ../../mwtools/mwhw.h) */
#define MW_CTRL      0x0
#define MW_ADDR      0x4
#define MW_DATA      0x8
#define MW_C_IDMASK  0x007f
#define MW_C_CONFIG  0x0080
#define MW_C_RESET   0x2000

/* our private IOCtl category + functions (DosDevIOCtl to "OWLMW$") */
#define MWDD_CAT     0x90
#define MWDD_PROBE   0x01   /* data -> MWDD_PROBEINFO */
#define MWDD_DWRITE  0x02   /* parm -> MWDD_XFER, data -> count words */
#define MWDD_DREAD   0x03   /* parm -> MWDD_XFER, data <- count words */
#define MWDD_RESET   0x04   /* reset DSP, leave halted (parm -> MWDD_XFER.base) */
#define MWDD_START   0x05   /* clear HALT: run the DSP OS (parm -> base) */
#define MWDD_IWRITE  0x06   /* parm -> MWDD_XFER, data -> count ULONG words */
#define MWDD_IREAD   0x07   /* parm -> MWDD_XFER, data <- count ULONG words */
#define MWDD_CFGREAD 0x08   /* parm -> MWDD_XFER (addr=index), data <- USHORT */
#define MWDD_STATUS  0x09   /* data <- MWDD_STATUSINFO: DSP bring-up result */
#define MWDD_VOLUME  0x0a   /* parm -> MWDD_XFER.count = volume 0..100% */
#define MWDD_DMAINFO 0x0b   /* data <- MWDD_DMAINFO_T: synth DMA buffer phys+size */
#define MWDD_DMAWRITE 0x0c  /* parm -> MWDD_DMAXFER, data -> len bytes into the buffer */
#define MWDD_DMAREAD  0x0d  /* parm -> MWDD_DMAXFER, data <- len bytes from the buffer */
#define MWDD_DMACASCADE 0x0e /* put ISA DMA2 ch4 in cascade mode (no parm/data) */
#define MWDD_SILENCE 0x0f   /* zero the whole PCM ring now (no parm/data) */
#define MWDD_DAC     0x10   /* parm.count: 1=connect DAC input (FIRSTDAC), 0=empty it */

#pragma pack(__push,1);
typedef struct { USHORT ctrl; USHORT chipid; USHORT base; } MWDD_PROBEINFO;
typedef struct { USHORT base; USHORT addr; USHORT count; } MWDD_XFER;
/* bootrc = last owl_boot_dsp() OWLB_* code; up = 1 once PCM output is live */
typedef struct { USHORT ctrl; USHORT bootrc; USHORT up; USHORT words; USHORT base; USHORT boots; USHORT unders; } MWDD_STATUSINFO;
/* synth DMA buffer: phys + size for the caller to build PFT/VCBs; rc = OWLD_* */
typedef struct { ULONG phys; ULONG size; USHORT rc; } MWDD_DMAINFO_T;
/* DMA buffer transfer: byte offset + length (data buffer carries the bytes) */
typedef struct { ULONG off; USHORT len; } MWDD_DMAXFER;

/* generic OS/2 IOCtl request packet (not in the DDK sample's devreqp.h) */
typedef struct {
    REQP_HEADER header;
    UCHAR        category;
    UCHAR        function;
    void __far  *parm;
    void __far  *data;
    USHORT       sfn;
} REQP_IOCTL;
#pragma pack(__pop);

extern ULONG  DevHlp;
extern USHORT mw_base;
extern void StratInit( REQP_INIT FAR *rp );
#endif
