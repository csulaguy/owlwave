/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* mwio.h - port I/O for the Mwave DSP from an OS/2 ring-3 program.
   The bodies live in mwio.c, linked as an IOPL segment (needs IOPL=YES in
   CONFIG.SYS); calls go through call gates, so everything is passed in
   registers (Watcom register calling convention) and nothing on the stack. */
#ifndef MWIO_H
#define MWIO_H

#define MWX_DWRITE 1
#define MWX_DREAD  2
#define MWX_IWRITE 3
#define MWX_IREAD  4

struct mwx {
	unsigned short op, base, addr, n;
	void __far *buf;      /* unsigned short[] for D-store, unsigned long[] for I-store */
};

unsigned short __far mwio_in(unsigned short port);
void __far mwio_out(unsigned short port, unsigned short val);
void __far mwio_x(struct mwx __far *x);

#endif
