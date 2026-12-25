/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/*
 * mwplay.exe - OS/2 port of mwtools/mwplay: boot the Mwave DSP with our own
 * image and play a WAV (or a tone) through the BIOS CDDAC task.  No IBM
 * manager, and no ISA DMA: samples go into DSP memory through the I/O ports,
 * so the >16 MB DMA limit doesn't apply.
 *
 *   mwplay [/base 4e30] [/img PLAY.IMG] [/sym PLAY.SYM] [/tone HZ]
 *          [/seconds N] [/vol PCT] [/q] [/probe] [FILE.WAV]
 *
 * /probe only reads: the control register, chip id, config registers.
 * Anything else resets the DSP, which stops IBM's Mwave stack until reboot.
 * Steps and DSP data structures: see ../mwtools/mwplay.c and docs/DSPINIT.md.
 */
#define INCL_DOS
#include <os2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <signal.h>
#include <malloc.h>
#ifdef USE_DRIVER
#include "mwhwdd.h"     /* talk to the OWLMW$ driver (ring 0 does the ports) */
#else
#include "mwhwos2.h"    /* talk to the ports directly via the IOPL segment */
#endif

#define MAXSYM 700
static char __far *symname[MAXSYM];
static unsigned long symval[MAXSYM];
static int nsym;
static unsigned short base = 0x4e30;
static volatile int stop;
static int verbose = 1;

static void onsig(int s) { (void)s; stop = 1; signal(s, onsig); }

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
				/* OS codec buffers (bytes 0x200-0x5ff) change even while halted */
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

static int wait_for(unsigned long a, int want, int ms)
{
	int t;
	for (t = 0; t < ms; t += 32) {
		unsigned short v = drd(a);
		if (want < 0 ? v != 0 : v == (unsigned short)want) return 0;
		msleep(32);
	}
	return -1;
}

static int health(const char *what)
{
	unsigned short a = drd(sym("DONERT")), b, e;
	msleep(40);
	b = drd(sym("DONERT"));
	e = drd(sym("ERRIDENT"));
	if (verbose || a == b || e)
		printf("  [%s] DONERT %04x->%04x ERRIDENT %04x%s\n", what, a, b, e, a == b ? "  ** OS STOPPED **" : "");
	return a == b || e;
}

/* ---------- source: WAV or tone, to 44.1 kHz stereo ---------- */
static FILE *wav;
static int wch, wbits;
static long wrate, wleft;
static double tone_hz, phase, srcpos, gain = 1.0;
static int have_prev;
static double prevL, prevR, curL, curR;
static unsigned char rbuf[4096];
static int rbn, rbp;

static int rbyte(void)
{
	if (rbp >= rbn) {
		rbn = fread(rbuf, 1, sizeof rbuf, wav);
		rbp = 0;
		if (rbn <= 0) { rbn = 0; return -1; }
	}
	return rbuf[rbp++];
}

static void skip(FILE *f, unsigned long n) { while (n-- && fgetc(f) != EOF) ; }

static int wav_open(const char *fn)
{
	char id[4];
	unsigned long n;
	wav = fopen(fn, "rb");
	if (!wav) { perror(fn); return -1; }
	if (fread(id, 1, 4, wav) != 4 || memcmp(id, "RIFF", 4)) goto bad;
	rd32(wav);
	if (fread(id, 1, 4, wav) != 4 || memcmp(id, "WAVE", 4)) goto bad;
	while (fread(id, 1, 4, wav) == 4) {
		n = rd32(wav);
		if (!memcmp(id, "fmt ", 4)) {
			int fmt = rd16(wav);
			wch = rd16(wav);
			wrate = rd32(wav);
			rd32(wav); rd16(wav);
			wbits = rd16(wav);
			if (fmt != 1 || (wbits != 8 && wbits != 16) || wch < 1 || wch > 2) {
				fprintf(stderr, "only PCM 8/16-bit mono/stereo WAV (fmt %d, %d bits, %d ch)\n", fmt, wbits, wch);
				return -1;
			}
			skip(wav, n - 16 + (n & 1));
		} else if (!memcmp(id, "data", 4)) {
			if (!wch) goto bad;
			wleft = n;
			if (verbose) printf("WAV: %ld Hz, %d bits, %d channel(s), %.1f s\n", wrate, wbits, wch,
			       (double)n / (wrate * wch * (wbits / 8)));
			return 0;
		} else
			skip(wav, n + (n & 1));
	}
bad:
	fprintf(stderr, "%s: not a usable WAV file\n", fn);
	return -1;
}

static int wav_frame(double *l, double *r)
{
	int i, a, b;
	double v[2];
	int fb = wch * (wbits / 8);
	if (wleft < fb) return 0;
	for (i = 0; i < wch; i++) {
		if (wbits == 16) {
			a = rbyte(); b = rbyte();
			if (b < 0) { wleft = 0; return 0; }
			v[i] = (short)(a | (b << 8));
		} else {
			a = rbyte();
			if (a < 0) { wleft = 0; return 0; }
			v[i] = (a - 128) * 256.0;
		}
	}
	wleft -= fb;
	*l = v[0];
	*r = wch == 2 ? v[1] : v[0];
	return 1;
}

static int next_frame(short *L, short *R)
{
	double l, r;
	if (!wav) {
		double s = sin(phase) * 12000.0;
		phase += 2 * 3.14159265358979 * tone_hz / 44100.0;
		if (phase > 2 * 3.14159265358979) phase -= 2 * 3.14159265358979;
		*L = *R = (short)s;
		return 1;
	}
	if (wrate == 44100) {
		if (!wav_frame(&l, &r)) return 0;
	} else {
		if (!have_prev) {
			if (!wav_frame(&prevL, &prevR)) return 0;
			if (!wav_frame(&curL, &curR)) { curL = prevL; curR = prevR; }
			have_prev = 1;
		}
		while (srcpos >= 1.0) {
			prevL = curL; prevR = curR;
			if (!wav_frame(&curL, &curR)) return 0;
			srcpos -= 1.0;
		}
		l = prevL + (curL - prevL) * srcpos;
		r = prevR + (curR - prevR) * srcpos;
		srcpos += (double)wrate / 44100.0;
	}
	l *= gain; r *= gain;
	if (l > 32767) l = 32767;
	if (l < -32768) l = -32768;
	if (r > 32767) r = 32767;
	if (r < -32768) r = -32768;
	*L = (short)l;
	*R = (short)r;
	return 1;
}

#define MIRROR 12288UL	/* bytes of mirror kept current (~70 ms; OS/2 ticks are 32 ms) */

static void probe(void)
{
	unsigned short c = mw_ctrl(base);
	printf("DSP control @%04x = %04x  id %02x%s  halt=%d reset=%d\n", base, c, c & MW_C_IDMASK,
	       c == 0xffff ? " (nothing there / powered off)" :
	       (c & 0x7f) == 0x21 || (c & 0x7f) == 0x29 ? " (Mwave)" : " (unknown)",
	       !!(c & 0x8000), !!(c & MW_C_RESET));
	if (c != 0xffff)
		printf("config regs: 3=%04x 4=%04x 10=%04x\n",
		       mw_cfg_read(base, 3), mw_cfg_read(base, 4), mw_cfg_read(base, 0x10));
}

static char *exedir(char *buf, const char *name)
{
	/* same directory as the program: argv[0] is a full path on OS/2 */
	extern char **_argv;
	char *s;
	strcpy(buf, _argv[0]);
	s = strrchr(buf, '\\');
	if (s) s[1] = 0; else buf[0] = 0;
	strcat(buf, name);
	return buf;
}

int main(int argc, char **argv)
{
	unsigned long ring, ringsz, vgpc, fmcd, fma, dds, tcb, w, half, md;
	unsigned long wraps = 0, overruns = 0, frames = 0, seconds = 0;
	static unsigned short fb[38], z[256], buf[1024];
	unsigned short c, d0;
	int i, done = 0, ticks = 0, ncap, capped;
	long tail = 0;
	const char *wavfn = 0;
	char imgbuf[260], symbuf[260];
	const char *img = exedir(imgbuf, "PLAY.IMG"), *syms = exedir(symbuf, "PLAY.SYM");
	int only_probe = 0;

	setvbuf(stdout, 0, _IONBF, 0);
	for (i = 1; i < argc; i++) {
		char *a = argv[i];
		if (a[0] == '/' || a[0] == '-') {
			a++;
			if (!stricmp(a, "probe")) only_probe = 1;
			else if (!stricmp(a, "q")) verbose = 0;
			else if (i + 1 < argc && !stricmp(a, "base")) base = (unsigned short)strtoul(argv[++i], 0, 16);
			else if (i + 1 < argc && !stricmp(a, "img")) img = argv[++i];
			else if (i + 1 < argc && !stricmp(a, "sym")) syms = argv[++i];
			else if (i + 1 < argc && !stricmp(a, "tone")) tone_hz = atof(argv[++i]);
			else if (i + 1 < argc && !stricmp(a, "seconds")) seconds = atol(argv[++i]);
			else if (i + 1 < argc && !stricmp(a, "vol")) gain = atof(argv[++i]) / 100.0;
			else { fprintf(stderr, "usage: mwplay [/base 4e30] [/img F] [/sym F] [/tone HZ] [/seconds N] [/vol PCT] [/q] [/probe] [FILE.WAV]\n"); return 1; }
		} else
			wavfn = a;
	}
	probe();
	if (only_probe) return 0;
	c = mw_ctrl(base);
	if (c == 0xffff) { printf("DSP not there or powered off\n"); return 1; }
	if (!wavfn && !tone_hz) tone_hz = 440;
	if (wavfn && wav_open(wavfn)) return 1;
	if (!wavfn && !seconds) seconds = 5;
	if (load_syms(syms)) return 1;

	/* 1. load and start */
	mw_ibm_reset_halted(base);
	if (load_image(img)) return 1;
	mw_ibm_start(base);
	d0 = drd(sym("DONERT"));
	msleep(40);
	if (drd(sym("DONERT")) == d0) { printf("OS not running (DONERT stuck at %04x)\n", d0); return 1; }
	if (verbose) printf("OS running, control %04x\n", mw_ctrl(base));

	/* 2. board init */
	dds = sym("TASK.INIX0430.dds");
	dwr(dds - 4, drd(sym("NRT1FTCB")));
	dwr(sym("NRT1FTCB"), (unsigned short)dds);
	if (wait_for(sym("DONEINIT"), -1, 2000)) { printf("INIX0430 did not set DONEINIT (ERRIDENT %04x)\n", drd(sym("ERRIDENT"))); return 1; }

	/* 4. virtual GPC for CDDAC000's input, ring silent */
	ring = sym("RES.RING");
	ringsz = sym("RES.RING.size");
	vgpc = sym("RES.VGPC");
	for (w = 0; w < ringsz; w += sizeof z)
		mw_dwrite(base, (unsigned short)((ring + w) / 2), z, 256);
	dwr(vgpc + 0, 0);
	dwr(vgpc + 2, 0x7fff);
	dwr(vgpc + 4, (unsigned short)ring);
	dwr(vgpc + 6, (unsigned short)ringsz);
	dwr(sym("MWBI0401.FIRSTDAC"), (unsigned short)vgpc);

	/* 3. CDDAC frame manager */
	fmcd = sym("RES.FM.CDDAC");
	memset(fb, 0, sizeof fb);
	fb[0x06 / 2] = (unsigned short)sym("CDINT");
	fb[0x12 / 2] = 32;
	fb[0x14 / 2] = 0x0082;
	fb[0x16 / 2] = (unsigned short)sym("SCHEDLER");
	fb[0x1a / 2] = (unsigned short)sym("FM");
	mw_dwrite(base, (unsigned short)(fmcd / 2), fb, 38);
	if (drd(sym("ACTIVATE"))) { printf("ACTIVATE busy (%04x)\n", drd(sym("ACTIVATE"))); return 1; }
	dwr(sym("ACTLIST"), (unsigned short)fmcd);
	dwr(sym("ACTIVATE"), 1);
	if (wait_for(sym("ACTIVATE"), 0, 1000)) { printf("frame manager install not acknowledged\n"); return 1; }
	if (health("fm installed")) return 1;

	/* 3b. MEIO on the AIC1 frame manager, codec power-up, switch banks */
	fma = sym("RES.FM.AIC1");
	memset(fb, 0, sizeof fb);
	fb[0x06 / 2] = (unsigned short)sym("AICINT1");
	fb[0x12 / 2] = 32;
	fb[0x14 / 2] = 0x0012;
	fb[0x16 / 2] = (unsigned short)sym("SCHEDLER");
	fb[0x1a / 2] = (unsigned short)sym("FM");
	mw_dwrite(base, (unsigned short)(fma / 2), fb, 38);
	dwr(sym("ACTLIST"), (unsigned short)fma);
	dwr(sym("ACTIVATE"), 1);
	if (wait_for(sym("ACTIVATE"), 0, 1000)) { printf("AIC1 frame manager install not acknowledged\n"); return 1; }
	dds = sym("TASK.MEIO.dds");
	tcb = sym("TASK.MEIO.tcb");
	dwr(tcb + 0x0e, (unsigned short)sym("TASK.MEIO.actv"));
	dwr(tcb + 0x0c, drd(fma + 0x18));
	dwr(fma + 0x18, (unsigned short)dds);
	if (health("meio linked")) return 1;
	dwr(sym("MEIO0430.CD_Request"), 0xffff);
	if (wait_for(sym("MEIO0430.CD_State"), 9, 2000)) { printf("MEIO: CD_State %04x, not 9\n", drd(sym("MEIO0430.CD_State"))); return 1; }
	md = sym("MEIO0430.MEIODATA");
	dwr(md, 0x0000);
	dwr(md + 2, 0x00ff);
	dwr(sym("MEIO0430.MEIO_CMD"), 2);
	if (wait_for(sym("MEIO0430.MEIO_CMD"), 0, 1000)) { printf("MEIO cmd 2 not taken\n"); return 1; }
	if (verbose) printf("codec up\n");

	/* 5. CDDAC000 on the frame manager */
	dds = sym("TASK.CDDAC000.dds");
	tcb = sym("TASK.CDDAC000.tcb");
	dwr(tcb + 0x0e, (unsigned short)sym("TASK.CDDAC000.actv"));
	dwr(tcb + 0x0c, drd(fmcd + 0x18));
	dwr(fmcd + 0x18, (unsigned short)dds);
	if (health("task linked")) return 1;

	/* 6. stream (CDDAC000 never wraps DPTR: ring + mirror, pull back by half) */
	signal(SIGINT, onsig);
	signal(SIGBREAK, onsig);
	DosSetPrty(PRTYS_PROCESS, PRTYC_TIMECRITICAL, 31, 0);
	half = ringsz / 2;
	w = 0;
	ncap = 0;
	while (!stop) {
		unsigned short dptr = drd(vgpc + 4);
		long pos = (long)dptr - (long)ring, freeb;
		int n = 0;
		if (pos < 0 || pos >= (long)ringsz) {
			pos = (((long)dptr - (long)ring) & 0xffff) % (long)half;
			dwr(vgpc + 4, (unsigned short)(ring + pos));
			overruns++;
		} else if (pos >= (long)half) {
			int k;
			for (k = 0; k < 8; k++) {
				long p2;
				dwr(vgpc + 4, (unsigned short)(ring + pos - half));
				p2 = (long)drd(vgpc + 4) - (long)ring;
				if (p2 >= 0 && p2 < (long)half) { pos = p2; break; }
				if (p2 >= (long)half && p2 < (long)ringsz) pos = p2;
			}
			if (k == 8) pos -= half;
			wraps++;
		}
		freeb = (pos - (long)w - 4 + (long)half) % (long)half;
		capped = 0;
		if (freeb > 8192) { freeb = 8192; capped = 1; }
		while (freeb >= 4) {
			short L, R;
			if (done || !next_frame(&L, &R)) {
				done = 1;
				L = R = 0;
				tail += 4;
			}
			buf[n++] = (unsigned short)L;
			buf[n++] = (unsigned short)R;
			freeb -= 4;
			frames++;
			if (w + n * 2 >= half || n == 1024 || freeb < 4) {
				mw_dwrite(base, (unsigned short)((ring + w) / 2), buf, n);
				if (w < MIRROR) {
					unsigned long m = n * 2UL > MIRROR - w ? MIRROR - w : n * 2UL;
					mw_dwrite(base, (unsigned short)((ring + half + w) / 2), buf, (unsigned)(m / 2));
				}
				w += n * 2;
				if (w >= half) w = 0;
				n = 0;
			}
		}
		if (done && tail >= (long)half) break;
		if (seconds && frames >= seconds * 44100UL) done = 1;
		if (capped && ++ncap < 8) continue;
		ncap = 0;
		msleep(1);
		if (verbose && ++ticks % 32 == 0) {
			int k, peak = 0;
			mw_dread(base, (unsigned short)(sym("CDDACBUF") / 2), dchk, 64);
			for (k = 0; k < 64; k++) {
				int v = (short)dchk[k];
				if (v < 0) v = -v;
				if (v > peak) peak = v;
			}
			printf("dptr %04x w %04lx wraps %lu overruns %lu DONERT %04x ERRIDENT %04x DACBUF peak %d\n",
			       dptr, w, wraps, overruns, drd(sym("DONERT")), drd(sym("ERRIDENT")), peak);
		}
	}
	dwr(sym("MWBI0401.FIRSTDAC"), 0);
	printf("done, %lu frames, %lu wraps, %lu overruns\n", frames, wraps, overruns);
	return overruns ? 2 : 0;
}
