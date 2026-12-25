/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* mwhwos2.h - the mwhw.h API (see ../mwtools/mwhw.h for the hardware notes)
   on top of the OS/2 IOPL segment in mwio.c. */
#ifndef MWHWOS2_H
#define MWHWOS2_H
#include "mwio.h"

#define inw(p)     mwio_in(p)
#define outw(v, p) mwio_out((p), (v))

#define MW_CTRL      0x0
#define MW_ADDR      0x4
#define MW_DATA      0x8
#define MW_C_IDMASK  0x007f
#define MW_C_CONFIG  0x0080
#define MW_C_RESET   0x2000

static unsigned short mw_ctrl(unsigned short base) { return inw(base); }

static void mw_xfer(unsigned op, unsigned short base, unsigned short addr, void __far *buf, unsigned n)
{
	struct mwx x;
	x.op = op; x.base = base; x.addr = addr; x.n = n; x.buf = buf;
	mwio_x(&x);
}
#define mw_dwrite(b, a, p, n) mw_xfer(MWX_DWRITE, b, a, p, n)
#define mw_dread(b, a, p, n)  mw_xfer(MWX_DREAD, b, a, p, n)
#define mw_iwrite(b, a, p, n) mw_xfer(MWX_IWRITE, b, a, p, n)
#define mw_iread(b, a, p, n)  mw_xfer(MWX_IREAD, b, a, p, n)

static unsigned short mw_cfg_read(unsigned short base, unsigned short idx)
{
	unsigned short c = (inw(base) | MW_C_CONFIG) & 0xfbff, v;
	outw(c, base);
	outw(idx, base + MW_ADDR);
	v = inw(base + MW_DATA);
	outw(c & 0xff7f, base);
	return v;
}

static void mw_ibm_reset_halted(unsigned short base)
{
	unsigned short c = inw(base) | MW_C_RESET;
	outw(c, base);
	outw(c & 0x7fff, base);
	c = inw(base) | 0x8000;
	outw(c, base);
	outw(c & 0xdfff, base);
}
static void mw_ibm_start(unsigned short base) { outw(inw(base) & 0x7fff, base); }
#endif
