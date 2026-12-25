/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* mwio.c - the IOPL segment: the only code that touches ports.  Runs at
   ring 2 on a different stack (SS != DGROUP), so compile with -zu -s. */
#include <conio.h>
#include "mwio.h"

#pragma intrinsic(inpw, outpw)

unsigned short __far mwio_in(unsigned short port) { return inpw(port); }
void __far mwio_out(unsigned short port, unsigned short val) { outpw(port, val); }

/* the D-store/I-store protocol of mwhw.h (IBM DOSXAPI seg 12) */
void __far mwio_x(struct mwx __far *x)
{
	unsigned short b = x->base, c = inpw(b), a = inpw(b + 4), i, n = x->n, ad = x->addr;
	unsigned short __far *w = x->buf;
	unsigned long __far *l = x->buf;

	switch (x->op) {
	case MWX_DWRITE:
		outpw(b, c & 0xfb7f);
		outpw(b + 4, ad);
		for (i = 0; i < n; i++) outpw(b + 8, w[i]);
		break;
	case MWX_DREAD:
		outpw(b, c & 0xfb7f);
		outpw(b + 4, ad);
		for (i = 0; i < n; i++) w[i] = inpw(b + 8);
		break;
	case MWX_IWRITE:
		outpw(b, (c & 0xfb7f) | 0x0400);
		for (i = 0; i < n; i++) {
			outpw(b + 4, ad + i);
			outpw(b + 0xa, (unsigned short)l[i]);
			outpw(b + 8, (unsigned short)(l[i] >> 16));
		}
		break;
	case MWX_IREAD:
		outpw(b, (c & 0xfb7f) | 0x0400);
		for (i = 0; i < n; i++) {
			unsigned short lo, hi;
			outpw(b + 4, ad + i);
			lo = inpw(b + 0xa);
			hi = inpw(b + 8);
			l[i] = ((unsigned long)hi << 16) | lo;
		}
		break;
	}
	outpw(b + 4, a);
	outpw(b, c);
}
