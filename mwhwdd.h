/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* mwhwdd.h - the mwhw.h API implemented over the OWLMW$ device driver via
   DosDevIOCtl, instead of the IOPL port segment (mwhwos2.h / mwio.c).  Drop-in
   replacement: #include this instead of mwhwos2.h and the driver does all the
   port I/O at ring 0.  Requires <os2.h> already included (for DosOpen/
   DosDevIOCtl), which mwplay.c does.  Keep the constants below in step with
   dd/mwdd.h. */
#ifndef MWHWDD_H
#define MWHWDD_H

#define MW_CTRL      0x0
#define MW_ADDR      0x4
#define MW_DATA      0x8
#define MW_C_IDMASK  0x007f
#define MW_C_CONFIG  0x0080
#define MW_C_RESET   0x2000

#define MWDD_CAT     0x90
#define MWDD_PROBE   0x01
#define MWDD_DWRITE  0x02
#define MWDD_DREAD   0x03
#define MWDD_RESET   0x04
#define MWDD_START   0x05
#define MWDD_IWRITE  0x06
#define MWDD_IREAD   0x07
#define MWDD_CFGREAD 0x08

#pragma pack(1)
struct mwdd_xfer  { unsigned short base, addr, count; };
struct mwdd_probe { unsigned short ctrl, chipid, base; };
#pragma pack()

static HFILE mwdd_h = 0;

static int mwdd_open(void)
{
	USHORT action;
	if (mwdd_h) return 0;
	/* open flag 0x01 = open-if-exists/fail-if-new;
	   open mode 0x0042 = read-write | deny-none */
	if (DosOpen((PSZ)"OWLMW$", &mwdd_h, &action, 0L, 0, 0x01, 0x0042, 0L)) {
		mwdd_h = 0;
		return -1;
	}
	return 0;
}

static unsigned short mw_ctrl(unsigned short base)
{
	struct mwdd_xfer x; struct mwdd_probe p;
	if (mwdd_open()) return 0xffff;
	x.base = base; x.addr = 0; x.count = 0;
	if (DosDevIOCtl(&p, &x, MWDD_PROBE, MWDD_CAT, mwdd_h)) return 0xffff;
	return p.ctrl;
}

static void mw_xfer(unsigned op, unsigned short base, unsigned short addr,
		    void __far *buf, unsigned n)
{
	struct mwdd_xfer x;
	if (mwdd_open()) return;
	x.base = base; x.addr = addr; x.count = (unsigned short)n;
	DosDevIOCtl(buf, &x, (USHORT)op, MWDD_CAT, mwdd_h);
}
#define mw_dwrite(b, a, p, n) mw_xfer(MWDD_DWRITE, b, a, p, n)
#define mw_dread(b, a, p, n)  mw_xfer(MWDD_DREAD,  b, a, p, n)
#define mw_iwrite(b, a, p, n) mw_xfer(MWDD_IWRITE, b, a, p, n)
#define mw_iread(b, a, p, n)  mw_xfer(MWDD_IREAD,  b, a, p, n)

static unsigned short mw_cfg_read(unsigned short base, unsigned short idx)
{
	struct mwdd_xfer x; unsigned short v = 0xffff;
	if (mwdd_open()) return 0xffff;
	x.base = base; x.addr = idx; x.count = 0;
	DosDevIOCtl(&v, &x, MWDD_CFGREAD, MWDD_CAT, mwdd_h);
	return v;
}

static void mw_ibm_reset_halted(unsigned short base)
{
	struct mwdd_xfer x;
	if (mwdd_open()) return;
	x.base = base; x.addr = 0; x.count = 0;
	DosDevIOCtl((PVOID)0, &x, MWDD_RESET, MWDD_CAT, mwdd_h);
}

static void mw_ibm_start(unsigned short base)
{
	struct mwdd_xfer x;
	if (mwdd_open()) return;
	x.base = base; x.addr = 0; x.count = 0;
	DosDevIOCtl((PVOID)0, &x, MWDD_START, MWDD_CAT, mwdd_h);
}
#endif
