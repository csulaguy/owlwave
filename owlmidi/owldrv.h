/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owldrv.h - 32-bit client of the OWLMW$ driver: DSP memory, the synth's DMA
 * buffer, and SYN22K bring-up (the 32-bit twin of owlsyn.c's boot()).
 * IOCtl numbers and packets: keep in step with dd/mwdd.h.
 */
#define MWDD_CAT        0x90
#define MWDD_PROBE      0x01
#define MWDD_DWRITE     0x02
#define MWDD_DREAD      0x03
#define MWDD_RESET      0x04
#define MWDD_START      0x05
#define MWDD_IWRITE     0x06
#define MWDD_IREAD      0x07
#define MWDD_DMAINFO    0x0b
#define MWDD_DMAWRITE   0x0c
#define MWDD_DMAREAD    0x0d
#define MWDD_DMACASCADE 0x0e

#pragma pack(1)
struct drv_xfer { unsigned short base, addr, count; };
struct drv_probe { unsigned short ctrl, chipid, base; };
struct drv_dma { unsigned long phys, size; unsigned short rc; };
struct drv_dmax { unsigned long off; unsigned short len; };
#pragma pack()

/* bounce buffers in a 64 KB-aligned block: the driver is 16-bit */
#define DRV_MAX 0x8000
struct drvlow { unsigned char parm[16]; unsigned char pad[4080]; unsigned char data[DRV_MAX]; };
static struct drvlow *dl;
static HFILE drv;
static int drv_open;
static int synth_up;		/* boot_once finished: the voice blocks are valid */
static unsigned short dsp_base = 0x4e30;
static HMTX synlock;			/* recursive: engine, transport and driver calls */
static void lock(void) { DosRequestMutexSem(synlock, SEM_INDEFINITE_WAIT); }
static void unlock(void) { DosReleaseMutexSem(synlock); }

static int drv_ctl(int fn, int plen, int dlen)
{
	ULONG pl = plen, d = dlen;
	return (int)DosDevIOCtl(drv, MWDD_CAT, fn, plen ? dl->parm : 0, plen, &pl, dlen ? dl->data : 0, dlen, &d);
}

/* D-store (wsize 2) or I-store (wsize 4) block transfer, any length */
static void drv_xfer(int fn, unsigned addr, void *buf, int n, int wsize, int wr)
{
	struct drv_xfer *x = (struct drv_xfer *)dl->parm;
	char *p = buf;
	if (!drv_open) return;
	while (n > 0) {
		int m = n > 1024 ? 1024 : n;
		lock();
		x->base = dsp_base; x->addr = (unsigned short)addr; x->count = (unsigned short)m;
		if (wr) memcpy(dl->data, p, m * wsize);
		drv_ctl(fn, sizeof *x, m * wsize);
		if (!wr) memcpy(p, dl->data, m * wsize);
		unlock();
		p += m * wsize; addr += m; n -= m;
	}
}
/* D-store by byte address, as in the symbol file */
static void dwrn(unsigned long b, unsigned short *v, int n) { drv_xfer(MWDD_DWRITE, b / 2, v, n, 2, 1); }
static void drdn(unsigned long b, unsigned short *v, int n) { drv_xfer(MWDD_DREAD, b / 2, v, n, 2, 0); }
static void dwr(unsigned long b, unsigned short v) { dwrn(b, &v, 1); }
static unsigned short drd(unsigned long b) { unsigned short v = 0; drdn(b, &v, 1); return v; }
static void drv_base(int fn)		/* RESET / START */
{
	struct drv_xfer *x = (struct drv_xfer *)dl->parm;
	x->base = dsp_base; x->addr = x->count = 0;
	drv_ctl(fn, sizeof *x, 0);
}

static void dma_put(unsigned long off, const void *src, unsigned long len)
{
	const char *p = src;
	struct drv_dmax *x = (struct drv_dmax *)dl->parm;
	while (drv_open && len) {
		unsigned long m = len > DRV_MAX ? DRV_MAX : len;
		lock();
		x->off = off; x->len = (unsigned short)m;
		memcpy(dl->data, p, m);
		drv_ctl(MWDD_DMAWRITE, sizeof *x, (int)m);
		unlock();
		p += m; off += m; len -= m;
	}
}

static int fail(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(syn_err, sizeof syn_err, fmt, ap);
	va_end(ap);
	return -1;
}

static int dma_info(unsigned long *phys, unsigned long *size)
{
	struct drv_dma *d = (struct drv_dma *)dl->data;
	memset(d, 0, sizeof *d);
	if (drv_ctl(MWDD_DMAINFO, 0, sizeof *d)) return fail("this OWLMWDD.SYS has no synth buffer: update the driver");
	if (d->rc || !d->phys) return fail("the driver got no DMA buffer below 16 MB (rc %d)", d->rc);
	*phys = d->phys; *size = d->size;
	return 0;
}

/* write and read back both ends of a 32 KB piece */
static int dma_check(void)
{
	static unsigned char p[DRV_MAX];
	struct drv_dmax *x = (struct drv_dmax *)dl->parm;
	int i;
	for (i = 0; i < DRV_MAX; i++) p[i] = (unsigned char)(i * 7 + (i >> 8));
	dma_put(0, p, DRV_MAX);
	memset(dl->data, 0, DRV_MAX);
	x->off = 0; x->len = DRV_MAX;
	if (drv_ctl(MWDD_DMAREAD, sizeof *x, DRV_MAX) || memcmp(dl->data, p, DRV_MAX)) return fail("the driver's DMA buffer doesn't read back");
	return 0;
}

/* ------------------------------------------------------------ symbols */
#define MAXSYM 2048
static int nsym;
static char symname[MAXSYM][48];
static unsigned long symval[MAXSYM];
static char symmiss[48];		/* first symbol asked for and not found */

static unsigned long sym(const char *n)
{
	int i;
	for (i = 0; i < nsym; i++) if (!strcmp(symname[i], n)) return symval[i];
	if (!symmiss[0]) strncpy(symmiss, n, sizeof symmiss - 1);
	return 0;
}
static int load_syms(const char *fn)
{
	FILE *f = fopen(fn, "r");
	char n[128];
	unsigned long v;
	if (!f) return -1;
	nsym = 0;
	while (nsym < MAXSYM && fscanf(f, "%127s %lx", n, &v) == 2) {
		strncpy(symname[nsym], n, 47);
		symval[nsym++] = v;
	}
	fclose(f);
	return 0;
}

/* ------------------------------------------------------------ bring-up */
static unsigned long S_DONERT, S_ERRIDENT;

static int load_image(const char *fn)
{
	static unsigned char im[65536];
	static unsigned long iw[1024], ic[1024];
	static unsigned short dc[1024];
	FILE *f = fopen(fn, "rb");
	long len, p = 8;
	int k, nrec, bad = 0;
	if (!f) return fail("can't open %s", fn);
	len = fread(im, 1, sizeof im, f);
	fclose(f);
	if (len < 8 || memcmp(im, "MWIM", 4)) return fail("%s is not an MWIM image", fn);
	nrec = im[6] | im[7] << 8;
	for (k = 0; k < nrec; k++) {
		int kind, n, done, m, j;
		unsigned addr;
		if (p + 6 > len) return fail("%s is cut short", fn);
		kind = im[p]; addr = im[p + 2] | im[p + 3] << 8; n = im[p + 4] | im[p + 5] << 8;
		p += 6;
		if (p + (long)n * (kind == 'I' ? 4 : 2) > len) return fail("%s is cut short", fn);
		for (done = 0; done < n; done += m) {
			m = n - done > 1024 ? 1024 : n - done;
			if (kind == 'I') {
				for (j = 0; j < m; j++) iw[j] = le32(im + p + 4 * j) & 0xffffffUL;
				drv_xfer(MWDD_IWRITE, addr + done, iw, m, 4, 1);
				drv_xfer(MWDD_IREAD, addr + done, ic, m, 4, 0);
				for (j = 0; j < m; j++) if ((ic[j] & 0xffffffUL) != iw[j]) bad++;
				p += 4L * m;
			} else {
				drv_xfer(MWDD_DWRITE, addr + done, im + p, m, 2, 1);
				drv_xfer(MWDD_DREAD, addr + done, dc, m, 2, 0);
				for (j = 0; j < m; j++) {	/* words 100-2FF are memory-mapped, not RAM */
					unsigned a = addr + done + j;
					if (dc[j] != (im[p + 2 * j] | im[p + 2 * j + 1] << 8) && (a < 0x100 || a >= 0x300)) bad++;
				}
				p += 2L * m;
			}
		}
	}
	return bad ? fail("DSP memory: %d words read back wrong", bad) : 0;
}

/* wait for the word at a to reach want (want < 0: any nonzero value) */
static int wait_for(unsigned long a, int want, int ms)
{
	double t = now();
	for (;;) {
		unsigned short v = drd(a);
		if (want < 0 ? v != 0 : v == want) return 0;
		if ((now() - t) * 1000 > ms) return -1;
		DosSleep(5);
	}
}

/* the frame counter must advance and the error word stay clear */
static int health(const char *what)
{
	unsigned short a = drd(S_DONERT), e;
	double t = now();
	while (drd(S_DONERT) == a)
		if (now() - t > 0.1) return fail("%s: the DSP stalled", what);
	DosSleep(20);
	if ((e = drd(S_ERRIDENT)) != 0) return fail("%s: DSP error %04x", what, e);
	return 0;
}

static void link_task(const char *t, unsigned long fm)
{
	char k[64];
	unsigned long tcb, dds, actv;
	sprintf(k, "TASK.%s.tcb", t); tcb = sym(k);
	sprintf(k, "TASK.%s.dds", t); dds = sym(k);
	sprintf(k, "TASK.%s.actv", t); actv = sym(k);
	dwr(tcb + 0x0e, (unsigned short)actv);
	dwr(tcb + 0x0c, drd(fm + 0x18));
	dwr(fm + 0x18, (unsigned short)dds);
}

static int frame_manager(const char *res, const char *irq, int flags)
{
	unsigned short fb[38];
	unsigned long fm = sym(res);
	memset(fb, 0, sizeof fb);
	fb[0x06 / 2] = (unsigned short)sym(irq);
	fb[0x12 / 2] = 32;
	fb[0x14 / 2] = (unsigned short)flags;
	fb[0x16 / 2] = (unsigned short)sym("SCHEDLER");
	fb[0x1a / 2] = (unsigned short)sym("FM");
	if (wait_for(sym("ACTIVATE"), 0, 1000)) return fail("%s: frame manager busy", res);
	dwrn(fm, fb, 38);
	dwr(sym("ACTLIST"), (unsigned short)fm);
	dwr(sym("ACTIVATE"), 1);
	if (wait_for(sym("ACTIVATE"), 0, 1000)) return fail("%s: frame manager not started", res);
	return 0;
}

/* SYN22K -> SBUF -> INT2244 (22 -> 44.1 kHz) -> IOUT -> vGPC -> CDDAC000 -> codec */
static int boot_once(const char *img)
{
	unsigned long dds, fm, aic, vgpc, sbuf, iout, intd, md;
	unsigned short a;
	drv_base(MWDD_RESET);
	if (load_image(img)) return -1;
	drv_base(MWDD_START);
	a = drd(S_DONERT); DosSleep(50);
	if (drd(S_DONERT) == a) return fail("the DSP's OS did not start");
	dds = sym("TASK.INIX0430.dds");
	dwr(dds - 4, drd(sym("NRT1FTCB")));
	dwr(sym("NRT1FTCB"), (unsigned short)dds);
	if (wait_for(sym("DONEINIT"), -1, 3000)) return fail("board init timed out");

	vgpc = sym("RES.VGPC");
	dwr(vgpc, 0);
	dwr(vgpc + 2, 0x7fff);
	dwr(sym("MWBI0401.FIRSTDAC"), (unsigned short)vgpc);
	if (frame_manager("RES.FM.CDDAC", "CDINT", 0x0082) || health("CD frame manager")) return -1;
	if (frame_manager("RES.FM.AIC1", "AICINT1", 0x0012)) return -1;
	fm = sym("RES.FM.CDDAC"); aic = sym("RES.FM.AIC1");
	link_task("MEIO", aic);
	if (health("MEIO")) return -1;
	dwr(sym("MEIO0430.CD_Request"), 0xffff);
	if (wait_for(sym("MEIO0430.CD_State"), 9, 3000)) return fail("the codec did not power up");
	md = sym("MEIO0430.MEIODATA");
	dwr(md, 0);
	dwr(md + 2, 0x00ff);
	dwr(sym("MEIO0430.MEIO_CMD"), 2);
	if (wait_for(sym("MEIO0430.MEIO_CMD"), 0, 1000)) return fail("the codec ignored its volume command");

	/* ring pointers are the ring's address + 1 (IBM's convention) */
	sbuf = sym("RES.SBUF"); iout = sym("RES.IOUT"); intd = sym("TASK.INT2244.dds");
	dwr(sym("SYN22K.GLOBAL") + 0x20, (unsigned short)(sbuf + 1));
	dwr(intd + 0xc4, (unsigned short)(sbuf + 1));
	dwr(intd + 0xc6, (unsigned short)(iout + 1));
	dwr(vgpc + 4, (unsigned short)(iout + 1));
	dwr(vgpc + 6, 0x100);
	if (drv_ctl(MWDD_DMACASCADE, 0, 0)) return fail("this OWLMWDD.SYS has no DMA cascade call: update the driver");
	link_task("INT2244", fm);
	if (health("INT2244")) return -1;
	link_task("SYN22K", fm);
	if (health("SYN22K")) return -1;
	link_task("CDDAC000", fm);
	return health("CDDAC000");
}

/* Halt the DSP however we exit: it would hold the last chord forever. */
static void APIENTRY drv_exit(ULONG why)
{
	(void)why;
	if (drv_open) {
		/* stop every voice and let its sample fetches finish: halting the DSP
		   in the middle of a bus-master transfer can hang the machine */
		unsigned long v = sym("RES.VCB0"), g = sym("SYN22K.GLOBAL");
		int i;
		if (synth_up && v && g) {
			for (i = 0; i < 16; i++) dwr(v + 0x50 * i + 0x1c, 0);
			dwr(g + 0xa, 1);
			DosSleep(50);
		}
		drv_open = 0;
		drv_base(MWDD_RESET);		/* must also mask DMA channel 7: the driver's job */
	}
	DosExitList(EXLST_EXIT, 0);
}

static int drv_start(const char *img, const char *symf)
{
	static const char *need[] = { "DONERT", "ERRIDENT", "DONEINIT", "NRT1FTCB", "ACTIVATE", "ACTLIST", "SCHEDLER", "FM",
		"CDINT", "AICINT1", "MWBI0401.FIRSTDAC", "MEIO0430.CD_Request", "MEIO0430.CD_State", "MEIO0430.MEIODATA",
		"MEIO0430.MEIO_CMD", "RES.VGPC", "RES.SBUF", "RES.IOUT", "RES.FM.CDDAC", "RES.FM.AIC1", "SYN22K.GLOBAL",
		"TASK.INIX0430.dds", "TASK.MEIO.tcb", "TASK.INT2244.dds", "TASK.SYN22K.tcb", "TASK.CDDAC000.tcb", 0 };
	ULONG act;
	int i;
	APIRET rc;
	if (load_syms(symf)) return fail("can't read %s", symf);
	for (i = 0; need[i]; i++) sym(need[i]);
	if (symmiss[0]) return fail("%s has no symbol %s", symf, symmiss);
	S_DONERT = sym("DONERT"); S_ERRIDENT = sym("ERRIDENT");
	if (DosAllocMem((PPVOID)&dl, sizeof *dl, PAG_READ | PAG_WRITE | PAG_COMMIT)) return fail("out of memory");
	rc = DosOpen((PSZ)"OWLMW$", &drv, &act, 0, 0, OPEN_ACTION_FAIL_IF_NEW | OPEN_ACTION_OPEN_IF_EXISTS,
		OPEN_ACCESS_READWRITE | OPEN_SHARE_DENYNONE, 0);
	if (rc) return fail("can't open OWLMW$ (error %lu): is OWLMWDD.SYS in CONFIG.SYS?", (unsigned long)rc);
	{
		struct drv_xfer *x = (struct drv_xfer *)dl->parm;
		struct drv_probe *p = (struct drv_probe *)dl->data;
		x->base = dsp_base; x->addr = x->count = 0;
		if (drv_ctl(MWDD_PROBE, sizeof *x, sizeof *p) || p->ctrl == 0xffff)
			return fail("no Mwave DSP at port %04x (is MWBD0400.SYS loaded?)", dsp_base);
	}
	drv_open = 1;
	DosExitList(EXLST_ADD | 0x8000, (PFNEXITLIST)drv_exit);
	/* a boot straight after a reset sometimes stalls; the next try works */
	for (i = 1; i <= 5; i++) {
		if (!boot_once(img)) { synth_up = 1; return 0; }
		fprintf(stderr, "  try %d: %s\n", i, syn_err);
		DosSleep(200);
	}
	return -1;
}
