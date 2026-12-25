/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/*
 * owlsyn.exe - bring up IBM's SYN22K DSP wavetable synth on the Mwave, the
 * OwlWave way.  Boots syni.img through the OWLMW$ driver (ring 0 does all the
 * ports) and links SYN22K + CDDAC000 so the audio chain is
 *   SYN22K -> RES.SBUF -> vGPC -> CDDAC000 -> codec.
 * This is the base PCM boot (same as owlboot.c / mwplay.c) through codec
 * power-up, then the synth additions (see docs/MIDI.md).
 *
 * v1: boot + health only.  No ISA-DMA cascade, no samples, no notes yet -
 * those come once the boot + task links are confirmed on hardware (the
 * cascade and VCB sample fetch only matter at note-on).
 *
 *   owlsyn [/base 4e30] [/img SYNI.IMG] [/sym SYNI.SYM] [/nv N] [/q]
 *
 * Opening OWLMW$ makes the driver boot its PCM image first; owlsyn then
 * resets the DSP and loads the synth image over it.  A reboot (or any PCM
 * app reopening the driver) returns the board to PCM.
 */
#define INCL_DOS
#include <os2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <math.h>
#include "mwhwdd.h"     /* driver does the ports at ring 0 */

/* DMA-buffer ioctls (see dd/mwdd.h) - not wrapped in mwhwdd.h */
#define MWDD_DMAINFO    0x0b
#define MWDD_DMAWRITE   0x0c
#define MWDD_DMACASCADE 0x0e
#pragma pack(1)
struct dmainfo { unsigned long phys, size; unsigned short rc; };
struct dmaxfer { unsigned long off; unsigned short len; };
#pragma pack()

static int dma_info(unsigned long *phys, unsigned long *size)
{
	struct dmainfo di;
	if (mwdd_open()) return -1;
	if (DosDevIOCtl(&di, (PVOID)0, MWDD_DMAINFO, MWDD_CAT, mwdd_h)) return -1;
	*phys = di.phys; *size = di.size; return (int)di.rc;
}
static void dma_put(unsigned long off, void __far *src, unsigned short len)
{
	struct dmaxfer dx; dx.off = off; dx.len = len;
	DosDevIOCtl(src, &dx, MWDD_DMAWRITE, MWDD_CAT, mwdd_h);
}
static void dma_cascade(void)
{
	DosDevIOCtl((PVOID)0, (PVOID)0, MWDD_DMACASCADE, MWDD_CAT, mwdd_h);
}
#define MWDD_DMAREAD 0x0d
static void dma_get(unsigned long off, void __far *dst, unsigned short len)
{
	struct dmaxfer dx; dx.off = off; dx.len = len;
	DosDevIOCtl(dst, &dx, MWDD_DMAREAD, MWDD_CAT, mwdd_h);
}

#define MAXSYM 700
static char __far *symname[MAXSYM];
static unsigned long symval[MAXSYM];
static int nsym;
static unsigned short base = 0x4e30;
static int verbose = 1;
static int nvoices = 16;        /* SYN22K CPU budget sizing (syn_init) */

static void msleep(unsigned ms) { DosSleep(ms); }

static unsigned long sym(const char *n)
{
	int i;
	for (i = 0; i < nsym; i++)
		if (!_fstrcmp(symname[i], n)) return symval[i];
	fprintf(stderr, "symbol %s not in symbol file\n", n);
	exit(1);
	return 0;
}

static int load_syms(const char *fn)
{
	FILE *f = fopen(fn, "r");
	char n[128];
	unsigned long v;
	if (!f) { perror(fn); return -1; }
	while (nsym < MAXSYM && fscanf(f, "%127s %lx", n, &v) == 2) {
		symname[nsym] = _fmalloc(strlen(n) + 1);
		if (!symname[nsym]) { fprintf(stderr, "out of memory\n"); return -1; }
		_fstrcpy(symname[nsym], n);
		symval[nsym++] = v;
	}
	fclose(f);
	return 0;
}

static unsigned short drd(unsigned long b) { unsigned short v; mw_dread(base, (unsigned short)(b / 2), &v, 1); return v; }
static void dwr(unsigned long b, unsigned short v) { mw_dwrite(base, (unsigned short)(b / 2), &v, 1); }

static unsigned short rd16(FILE *f) { int a = fgetc(f), b = fgetc(f); return (unsigned short)(a | (b << 8)); }
static unsigned long rd32(FILE *f) { unsigned long a = rd16(f); return a | ((unsigned long)rd16(f) << 16); }

static unsigned long ibuf[512], ichk[512];
static unsigned short dbuf[1024], dchk[1024];

static int load_image(const char *fn)
{
	FILE *f = fopen(fn, "rb");
	char magic[4];
	int k, nrec, bad = 0;
	unsigned j, done, n, m;
	unsigned long total = 0;
	if (!f) { perror(fn); return -1; }
	if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "MWIM", 4)) { fprintf(stderr, "not an MWIM image\n"); return -1; }
	rd16(f);
	nrec = rd16(f);
	for (k = 0; k < nrec; k++) {
		int kind = fgetc(f);
		unsigned short addr;
		fgetc(f);
		addr = rd16(f);
		n = rd16(f);
		for (done = 0; done < n; done += m) {
			if (kind == 'I') {
				m = n - done > 512 ? 512 : n - done;
				for (j = 0; j < m; j++) ibuf[j] = rd32(f) & 0xffffffUL;
				mw_iwrite(base, addr + done, ibuf, m);
				mw_iread(base, addr + done, ichk, m);
				for (j = 0; j < m; j++) if ((ichk[j] & 0xffffffUL) != ibuf[j]) bad++;
			} else {
				m = n - done > 1024 ? 1024 : n - done;
				for (j = 0; j < m; j++) dbuf[j] = rd16(f);
				mw_dwrite(base, addr + done, dbuf, m);
				mw_dread(base, addr + done, dchk, m);
				for (j = 0; j < m; j++) {
					unsigned a = addr + done + j;
					if (dchk[j] != dbuf[j] && (a < 0x100 || a >= 0x300)) bad++;
				}
			}
		}
		total += n;
	}
	fclose(f);
	if (verbose) printf("loaded %lu words, %d verify mismatches\n", total, bad);
	return bad ? -1 : 0;
}

/* wait for D-store word at byte addr `a` to reach `want` (want<0 = any nonzero) */
static int wait_for(unsigned long a, int want, int ms)
{
	int i;
	for (i = 0; i < ms; i += 5) {
		unsigned short v = drd(a);
		if (want < 0 ? v != 0 : v == (unsigned short)want) return 0;
		msleep(5);
	}
	return -1;
}

/* DONERT must keep advancing and ERRIDENT stay clear */
static int health(const char *what)
{
	unsigned short a = drd(sym("DONERT")), b, e;
	msleep(20);
	b = drd(sym("DONERT"));
	e = drd(sym("ERRIDENT"));
	if (a == b) { printf("  %s: DSP real-time loop stalled (DONERT stuck %04x)\n", what, a); return 1; }
	if (e)      { printf("  %s: DSP error ERRIDENT %04x\n", what, e); return 1; }
	if (verbose) printf("  %s: ok (DONERT %04x->%04x)\n", what, a, b);
	return 0;
}

/* write an all-zero block of `words` D-store words at byte addr `a` */
static void dzero(unsigned long a, unsigned words)
{
	static unsigned short z[256];
	unsigned off = 0;
	memset(z, 0, sizeof z);
	while (off < words) {
		unsigned m = words - off > 256 ? 256 : words - off;
		mw_dwrite(base, (unsigned short)((a / 2) + off), z, m);
		off += m;
	}
}

/* link an FM task NAME onto the frame manager at byte addr fmcd */
static void link_task(const char *pfx, unsigned long fmcd)
{
	char k[64];
	unsigned long dds, tcb;
	snprintf(k, sizeof k, "%s.dds", pfx); dds = sym(k);
	snprintf(k, sizeof k, "%s.tcb", pfx); tcb = sym(k);
	snprintf(k, sizeof k, "%s.actv", pfx);
	dwr(tcb + 0x0e, (unsigned short)sym(k));
	dwr(tcb + 0x0c, drd(fmcd + 0x18));
	dwr(fmcd + 0x18, (unsigned short)dds);
}

static int boot(const char *img)
{
	unsigned long dds, fmcd, aic, vgpc, sbuf, glob, md, iout, intd;
	unsigned short d0;
	unsigned short fb[38];
	int i;

	mw_ibm_reset_halted(base);
	if (load_image(img)) return 1;
	mw_ibm_start(base);
	d0 = drd(sym("DONERT")); msleep(50);
	if (drd(sym("DONERT")) == d0) { printf("DSP OS not running (DONERT %04x)\n", d0); return 1; }

	/* INIX0430 board init: splice its DDS onto the non-real-time task */
	dds = sym("TASK.INIX0430.dds");
	dwr(dds - 4, drd(sym("NRT1FTCB")));
	dwr(sym("NRT1FTCB"), (unsigned short)dds);
	if (wait_for(sym("DONEINIT"), -1, 3000)) { printf("INIX board init timed out (ERRIDENT %04x)\n", drd(sym("ERRIDENT"))); return 1; }
	if (verbose) printf("board init done\n");

	/* vGPC base; CDDAC000's input list points at it.  The ring pointers are
	   poked after codec power-up (below), matching mwplay/syn21.sh order. */
	vgpc = sym("RES.VGPC"); sbuf = sym("RES.SBUF"); glob = sym("SYN22K.GLOBAL");
	iout = sym("RES.IOUT"); intd = sym("TASK.INT2244.dds");
	dwr(vgpc + 0, 0);
	dwr(vgpc + 2, 0x7fff);
	dwr(sym("MWBI0401.FIRSTDAC"), (unsigned short)vgpc);

	/* CDDAC frame manager */
	fmcd = sym("RES.FM.CDDAC");
	for (i = 0; i < 38; i++) fb[i] = 0;
	fb[0x06 / 2] = (unsigned short)sym("CDINT");
	fb[0x12 / 2] = 32;
	fb[0x14 / 2] = 0x0082;
	fb[0x16 / 2] = (unsigned short)sym("SCHEDLER");
	fb[0x1a / 2] = (unsigned short)sym("FM");
	mw_dwrite(base, (unsigned short)(fmcd / 2), fb, 38);
	if (drd(sym("ACTIVATE"))) { printf("ACTIVATE busy before FM install\n"); return 1; }
	dwr(sym("ACTLIST"), (unsigned short)fmcd);
	dwr(sym("ACTIVATE"), 1);
	if (wait_for(sym("ACTIVATE"), 0, 1000)) { printf("CDDAC frame manager install not acked\n"); return 1; }
	if (health("frame manager")) return 1;

	/* MEIO on the AIC1 frame manager + codec power-up */
	aic = sym("RES.FM.AIC1");
	for (i = 0; i < 38; i++) fb[i] = 0;
	fb[0x06 / 2] = (unsigned short)sym("AICINT1");
	fb[0x12 / 2] = 32;
	fb[0x14 / 2] = 0x0012;
	fb[0x16 / 2] = (unsigned short)sym("SCHEDLER");
	fb[0x1a / 2] = (unsigned short)sym("FM");
	mw_dwrite(base, (unsigned short)(aic / 2), fb, 38);
	dwr(sym("ACTLIST"), (unsigned short)aic);
	dwr(sym("ACTIVATE"), 1);
	if (wait_for(sym("ACTIVATE"), 0, 1000)) { printf("AIC1 frame manager install not acked\n"); return 1; }
	link_task("TASK.MEIO", aic);
	if (health("meio linked")) return 1;
	dwr(sym("MEIO0430.CD_Request"), 0xffff);
	if (wait_for(sym("MEIO0430.CD_State"), 9, 3000)) { printf("codec not ready (CD_State %04x)\n", drd(sym("MEIO0430.CD_State"))); return 1; }
	md = sym("MEIO0430.MEIODATA");
	dwr(md, 0x0000);
	dwr(md + 2, 0x00ff);
	dwr(sym("MEIO0430.MEIO_CMD"), 2);
	if (wait_for(sym("MEIO0430.MEIO_CMD"), 0, 1000)) { printf("MEIO cmd 2 not taken\n"); return 1; }
	if (verbose) printf("codec up\n");

	/* Wire the output chain SYN22K -> SBUF -> INT2244 -> IOUT -> vGPC ->
	   CDDAC000 (STATUS.md / syn21.sh).  Every ring pointer is its reserve
	   symbol + 1 (IBM's convention). */
	dwr(glob + 0x20,  (unsigned short)(sbuf + 1));  /* SYN22K out  -> SBUF */
	dwr(intd + 0xc4,  (unsigned short)(sbuf + 1));  /* INT2244 in  <- SBUF */
	dwr(intd + 0xc6,  (unsigned short)(iout + 1));  /* INT2244 out -> IOUT */
	dwr(vgpc + 4,     (unsigned short)(iout + 1));  /* CDDAC in    <- IOUT */
	dwr(vgpc + 6,     0x100);

	/* link INT2244 (resampler), SYN22K (synth), then CDDAC000 (codec feed) */
	link_task("TASK.INT2244", fmcd);
	if (health("INT2244 linked")) return 1;
	link_task("TASK.SYN22K", fmcd);
	if (health("SYN22K linked")) return 1;
	link_task("TASK.CDDAC000", fmcd);
	if (health("CDDAC000 linked")) return 1;

	/* syn_init host setup: CPU budget, clear the VCB chain, GLOBAL->VCB0 */
	dwr(sym("TASK.SYN22K.tcb"), (unsigned short)(0xaf + 0x174L * nvoices));
	dzero(sym("RES.VCB0"), 0x28 * (unsigned)nvoices);
	dwr(glob, (unsigned short)sym("RES.VCB0"));
	if (health("synth idle")) return 1;

	return 0;
}

/* Play one test note: a simple looped waveform through voice 0.  Proves the
   whole synth path (ISA bus-master sample fetch -> SYN22K mix -> SBUF -> codec).
   PFT pool fills words [0, 2048); sample data lives after it.  VCB layout is
   IBM's (see syneng.h / docs/MIDI.md): 15 words from VCB+2. */
#define PFTW 2048UL          /* PFT pool, words */
#define NSAMP 512            /* signed-8bit samples in the source = 256 words */
#define VCBW 0x28            /* VCB size in words (IBM) */
static int play_note(int periods, int hold_ms)
{
	unsigned long phys, bsize, vcb0, dbuf, glob, pftphys, dataphys;
	static unsigned char samp[NSAMP];
	unsigned short b[15], pft[3];
	int i, rc;

	rc = dma_info(&phys, &bsize);
	if (rc != 0 || !phys) { printf("DMA buffer not usable (rc=%d phys=%08lx)\n", rc, phys); return 1; }
	if (verbose) printf("DMA buffer phys=%08lx size=%lu\n", phys, bsize);

	dma_cascade();   /* let the DSP bus-master the ISA bus for sample fetch */

	/* source waveform: `periods` sine cycles across NSAMP signed-8bit samples
	   -> pitch-0 (22050 Hz) fundamental = periods*22050/NSAMP Hz */
	for (i = 0; i < NSAMP; i++) {
		long v = (long)(100.0 * sin(2.0 * 3.14159265358979 * periods * i / NSAMP));
		if (v > 127) v = 127; if (v < -128) v = -128;
		samp[i] = (unsigned char)(v & 0xff);
	}
	dataphys = phys + 2 * PFTW;
	dma_put(2 * PFTW, samp, NSAMP);            /* samples after the PFT pool */

	pft[0] = (unsigned short)(dataphys & 0xffff);
	pft[1] = (unsigned short)(dataphys >> 16);
	pft[2] = NSAMP / 2;                        /* 256 words, one page, one entry */
	dma_put(0, pft, 6);                        /* PFT entry 0 at buffer start */
	pftphys = phys;

	if (verbose) {   /* read back what the DSP will actually bus-master */
		unsigned short chk[3]; unsigned char sb[8]; int q;
		dma_get(0, chk, 6);
		printf("PFT readback: %04x %04x %04x (want %04x %04x %04x, dataphys=%08lx)\n",
		       chk[0], chk[1], chk[2], pft[0], pft[1], pft[2], dataphys);
		dma_get(2 * PFTW, sb, 8);
		printf("sample[0..7]:");
		for (q = 0; q < 8; q++) printf(" %d", (signed char)sb[q]);
		printf(" (want:");
		for (q = 0; q < 8; q++) printf(" %d", (signed char)samp[q]);
		printf(")\n");
	}

	vcb0 = sym("RES.VCB0"); dbuf = sym("RES.DBUF"); glob = sym("SYN22K.GLOBAL");
	memset(b, 0, sizeof b);
	b[0]  = 0x6000;                            /* +1 level (log) */
	b[2]  = 0x100;                             /* +3 release rate */
	b[3]  = 0x4000;                            /* +4 pan centre */
	b[4]  = 0;                                 /* +5 pitch: play at source rate */
	b[7]  = (unsigned short)(pftphys & 0xffff);        /* +8/+9 PFT phys (the table, */
	b[8]  = (unsigned short)(pftphys >> 16);           /*   NOT the sample it points at) */
	b[9]  = 1;                                 /* +0xA total PFT entries */
	b[10] = (unsigned short)(pftphys & 0xffff);        /* +0xB/+0xC loop PFT phys */
	b[11] = (unsigned short)(pftphys >> 16);           /*   (loopent=0, so = pft start) */
	b[12] = 1;                                 /* +0xD loop entries */
	b[13] = 0x1c;                              /* +0xE command: voice on */
	b[14] = (unsigned short)((dbuf / 2) | 0x8000); /* +0xF per-voice DMA scratch */
	mw_dwrite(base, (unsigned short)((vcb0 + 2) / 2), b, 15);
	dwr(glob + 0xa, 1);                        /* kick: "VCBs changed" */

	printf("note on: %ld Hz looped, voice 0.  ERRIDENT=%04x\n",
	       (long)periods * 22050L / NSAMP, drd(sym("ERRIDENT")));
	if (verbose) {   /* DSP-side truth over time: does the voice stay live + mix output? */
		unsigned long sb = sym("RES.SBUF"), io = sym("RES.IOUT");
		unsigned short s[0x100], vb[VCBW]; int q, t;
		for (t = 0; t < 6; t++) {
			long pks = 0, pki = 0;
			msleep(250);
			mw_dread(base, (unsigned short)((vcb0) / 2), vb, VCBW);
			mw_dread(base, (unsigned short)(sb / 2), s, 0x80);
			for (q = 0; q < 0x80; q++) { long a = (short)s[q]; if (a < 0) a = -a; if (a > pks) pks = a; }
			mw_dread(base, (unsigned short)(io / 2), s, 0x100);
			for (q = 0; q < 0x100; q++) { long a = (short)s[q]; if (a < 0) a = -a; if (a > pki) pki = a; }
			printf("  t=%dms cmd=%04x dptr=%04x SBUFpeak=%ld IOUTpeak=%ld kick=%04x\n",
			       (t + 1) * 250, vb[0x0e], vb[0x0f], pks, pki, drd(glob + 0xa));
		}
	}
	if (hold_ms) {
		msleep(hold_ms);
		dwr(vcb0 + 0x1c, 0);               /* +0xE=0: hard stop voice 0 */
		dwr(glob + 0xa, 1);
		printf("note off (ERRIDENT=%04x)\n", drd(sym("ERRIDENT")));
	} else {
		printf("(left ringing - rerun owlsyn or reboot to stop)\n");
	}
	return 0;
}

int main(int argc, char **argv)
{
	const char *img = "C:\\OWLWAVE\\SYNI.IMG";
	const char *syf = "C:\\OWLWAVE\\SYNI.SYM";
	int note = 1, periods = 10, hold = 3000;
	int i;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "/base") && i + 1 < argc) base = (unsigned short)strtoul(argv[++i], 0, 16);
		else if (!strcmp(argv[i], "/img") && i + 1 < argc) img = argv[++i];
		else if (!strcmp(argv[i], "/sym") && i + 1 < argc) syf = argv[++i];
		else if (!strcmp(argv[i], "/nv") && i + 1 < argc) nvoices = atoi(argv[++i]);
		else if (!strcmp(argv[i], "/boot")) note = 0;              /* boot only, no note */
		else if (!strcmp(argv[i], "/hz") && i + 1 < argc) periods = (int)((long)atoi(argv[++i]) * NSAMP / 22050);
		else if (!strcmp(argv[i], "/hold") && i + 1 < argc) hold = atoi(argv[++i]);
		else if (!strcmp(argv[i], "/ring")) hold = 0;              /* leave the note ringing */
		else if (!strcmp(argv[i], "/q")) verbose = 0;
		else { fprintf(stderr, "usage: owlsyn [/base 4e30] [/img F] [/sym F] [/nv N] [/boot] [/hz N] [/hold MS] [/ring] [/q]\n"); return 2; }
	}
	if (periods < 1) periods = 1;
	if (mw_ctrl(base) == 0xffff) { fprintf(stderr, "cannot open OWLMW$ (is OWLMWDD.SYS loaded?)\n"); return 1; }
	if (verbose) printf("DSP cfg[2]=%04x\n", mw_cfg_read(base, 2));
	if (load_syms(syf)) return 1;
	if (verbose) printf("owlsyn: %d symbols, booting %s\n", nsym, img);
	if (boot(img)) { printf("synth bring-up FAILED\n"); return 1; }
	printf("SYN22K up: %d-voice wavetable synth running (SBUF->vGPC->CDDAC000->codec).\n", nvoices);
	if (note) return play_note(periods, hold);
	printf("(boot only - no note; run without /boot to play a test tone)\n");
	return 0;
}
