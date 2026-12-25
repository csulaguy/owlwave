/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlmidi - tracker-style MIDI player and mixer for OS/2, on the Mwave DSP's
 * wavetable synth (IBM SYN22K) through the OwlWave driver, OWLMWDD.SYS.
 * The OS/2 version of mwtrk (tp755cx-mwave-linux).
 *
 *   owlmidi [-x] [-n VOICES] [-d SAMPLES] [-nodsp] [FILE.MID | DIR]
 *
 * A 32-bit text-mode program, full screen or in a window. Two threads: this
 * one has the screen, keyboard and mouse; seq_thread plays the song. The
 * recursive mutex (lock/unlock) guards the transport, engine and driver.
 */
#define INCL_DOS
#define INCL_DOSERRORS
#define INCL_SUB
#include <os2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <math.h>
#include <direct.h>
#include <process.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/stat.h>
#include "midicom.h"
#include "owldrv.h"
#include "owleng.h"

#define VERSION "0.1"
#define ENGINE "Mwave SYN22K"
#define W 80
#define MAXH 60

/* ------------------------------------------------------------------ glyphs */
#define U_H 0x2500
#define U_V 0x2502
#define U_TL 0x250c
#define U_TR 0x2510
#define U_BL 0x2514
#define U_BR 0x2518
#define U_LT 0x251c
#define U_RT 0x2524
#define U_TT 0x252c
#define U_BT 0x2534
#define U_X 0x253c
#define U_DH 0x2550
#define U_DV 0x2551
#define U_DTL 0x2554
#define U_DTR 0x2557
#define U_DBL 0x255a
#define U_DBR 0x255d
#define U_FULL 0x2588
#define U_LOW 0x2584
#define U_UP 0x2580
#define U_LH 0x258c
#define U_RH 0x2590
#define U_SHADE 0x2591
#define U_SQ 0x25a0
#define U_CAP 0x25ac
#define U_DOT 0x00b7
#define U_PLAY 0x25ba
#define U_BACK 0x25c4
#define U_NOTE 0x266a

static const struct { unsigned short u; unsigned char cp; } gmap[] = {
	{ U_H, 0xc4 }, { U_V, 0xb3 }, { U_TL, 0xda }, { U_TR, 0xbf }, { U_BL, 0xc0 }, { U_BR, 0xd9 }, { U_LT, 0xc3 },
	{ U_RT, 0xb4 }, { U_TT, 0xc2 }, { U_BT, 0xc1 }, { U_X, 0xc5 }, { U_DH, 0xcd }, { U_DV, 0xba }, { U_DTL, 0xc9 },
	{ U_DTR, 0xbb }, { U_DBL, 0xc8 }, { U_DBR, 0xbc }, { U_FULL, 0xdb }, { U_LOW, 0xdc }, { U_UP, 0xdf },
	{ U_LH, 0xdd }, { U_RH, 0xde }, { U_SHADE, 0xb0 }, { U_SQ, 0xfe }, { U_CAP, 0x16 }, { U_DOT, 0xfa },
	{ U_PLAY, 0x10 }, { U_BACK, 0x11 }, { U_NOTE, 0x0d }, { 0, 0 } };

/* ------------------------------------------------------------------ screen */
static int H = 25;
struct cell { unsigned short c; unsigned char a; };
static struct cell scr[MAXH][W], old[MAXH][W];
static int force;
static int cx, cy;
static unsigned char cattr = 0x07;

#define A(fg, bg) ((unsigned char)(((bg) << 4) | (fg)))
enum { BLACK, BLUE, GREEN, CYAN, RED, MAGENTA, BROWN, LGRAY, DGRAY, LBLUE, LGREEN, LCYAN, LRED, LMAGENTA, YELLOW, WHITE };

/* theme */
#define T_FRAME A(DGRAY, BLACK)
#define T_BAR A(WHITE, BLUE)
#define T_BARKEY A(YELLOW, BLUE)
#define T_BARDIM A(LCYAN, BLUE)
#define T_TEXT A(LGRAY, BLACK)
#define T_DIM A(DGRAY, BLACK)
#define T_HI A(WHITE, BLACK)
#define T_ACC A(LCYAN, BLACK)
#define T_VAL A(YELLOW, BLACK)
#define T_SEL A(BLACK, CYAN)
#define T_DLG A(WHITE, BLUE)
#define T_DLGFRAME A(LCYAN, BLUE)

static void put(int x, int y, int c, unsigned char a)
{
	if (x < 0 || y < 0 || x >= W || y >= H) return;
	scr[y][x].c = (unsigned short)c; scr[y][x].a = a;
}
static void at(int x, int y, unsigned char a) { cx = x; cy = y; cattr = a; }
static void s_(const char *s) { while (*s) put(cx++, cy, (unsigned char)*s++, cattr); }
static void pr(const char *fmt, ...);
static void pr(const char *fmt, ...)
{
	char b[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	s_(b);
}
static void fill(int x, int y, int w, int h, int c, unsigned char a)
{
	int i, j;
	for (j = y; j < y + h; j++) for (i = x; i < x + w; i++) put(i, j, c, a);
}
static void hl(int x, int y, int w, int c, unsigned char a) { int i; for (i = 0; i < w; i++) put(x + i, y, c, a); }
static void vl(int x, int y, int h, int c, unsigned char a) { int i; for (i = 0; i < h; i++) put(x, y + i, c, a); }
static void recolor(int x, int y, int w, unsigned char a)
{
	int i;
	if (y < 0 || y >= H) return;
	for (i = x; i < x + w; i++) if (i >= 0 && i < W) scr[y][i].a = a;
}

static void frame(int x, int y, int w, int h, unsigned char a, int dbl)
{
	put(x, y, dbl ? U_DTL : U_TL, a); put(x + w - 1, y, dbl ? U_DTR : U_TR, a);
	put(x, y + h - 1, dbl ? U_DBL : U_BL, a); put(x + w - 1, y + h - 1, dbl ? U_DBR : U_BR, a);
	hl(x + 1, y, w - 2, dbl ? U_DH : U_H, a); hl(x + 1, y + h - 1, w - 2, dbl ? U_DH : U_H, a);
	vl(x, y + 1, h - 2, dbl ? U_DV : U_V, a); vl(x + w - 1, y + 1, h - 2, dbl ? U_DV : U_V, a);
}

static void dialog(int x, int y, int w, int h, const char *title)
{
	int i;
	fill(x, y, w, h, ' ', T_DLG);
	frame(x, y, w, h, T_DLGFRAME, 1);
	if (title) { at(x + 2, y, A(BLACK, CYAN)); pr(" %s ", title); }
	for (i = y + 1; i <= y + h; i++) recolor(x + w, i, 2, A(DGRAY, BLACK));
	recolor(x + 2, y + h, w, A(DGRAY, BLACK));
}

#include "oscon.h"

/* ------------------------------------------------------------------ clickable regions */
enum { R_MENU = 1, R_MENUITEM, R_BTN, R_SEEK, R_CHAN, R_FADER, R_VOL, R_MUTE, R_SOLO, R_MASTER, R_KEY };
struct region { short x, y, w, h, id, arg; };
static struct region reg[600];
static int nreg;
static void region(int x, int y, int w, int h, int id, int arg)
{
	if (nreg >= 600) return;
	reg[nreg].x = x; reg[nreg].y = y; reg[nreg].w = w; reg[nreg].h = h; reg[nreg].id = id; reg[nreg].arg = arg;
	nreg++;
}
static struct region *hit(int x, int y)
{
	int i;
	for (i = nreg - 1; i >= 0; i--)
		if (x >= reg[i].x && x < reg[i].x + reg[i].w && y >= reg[i].y && y < reg[i].y + reg[i].h) return &reg[i];
	return 0;
}

/* ------------------------------------------------------------------ song & transport */
static struct song song;
static int have_song;
static char songpath[512];
static unsigned char *pat_note, *pat_vel;
static long nrows;
static int rowticks = 1;
static long pos;
static double songt, basewall, basesong;
#define tnow now
static unsigned long cur_us = 500000;
static volatile int playing, paused;
static int looping;
static int speed = 100;
static int sel;
static int solo = -1;
static int vu[16];
static int user_mute[16];
static char msg[128];
static double msgt;
static volatile int quit;
static int exit_at_end;

static double late_max, late_sum;	/* event lateness, seconds, for the exit report */
static long late_n;

static void status(const char *fmt, ...);
static void status(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	msgt = now();
}

static double bpm(void) { return 60e6 / cur_us * speed / 100; }

static void build_pattern(void)
{
	long i;
	free(pat_note); free(pat_vel);
	rowticks = song.div / 4 > 0 ? song.div / 4 : 1;
	nrows = song.lasttick / rowticks + 1;
	pat_note = calloc(nrows * 16, 1);
	pat_vel = calloc(nrows * 16, 1);
	for (i = 0; i < song.nev; i++) {
		struct mev *e = &song.ev[i];
		if ((e->st & 0xf0) == 0x90 && e->b) {
			long r = e->tick / rowticks;
			int c = e->st & 15;
			if (!pat_note[r * 16 + c] || e->b > pat_vel[r * 16 + c]) {
				pat_note[r * 16 + c] = (unsigned char)(e->a + 1);
				pat_vel[r * 16 + c] = e->b;
			}
		}
	}
}

static long cur_row(void)
{
	long i, lo = 0, hi = song.nev;
	if (!have_song || !song.nev) return 0;
	while (lo < hi) { i = (lo + hi) / 2; if (song.ev[i].t <= songt) lo = i + 1; else hi = i; }
	if (lo == 0) return 0;
	if (lo >= song.nev) return nrows - 1;
	{
		struct mev *a = &song.ev[lo - 1], *b = &song.ev[lo];
		double f = b->t > a->t ? (songt - a->t) / (b->t - a->t) : 0;
		return (long)((a->tick + f * (b->tick - a->tick)) / rowticks);
	}
}

static void apply_mute_(void)
{
	int c;
	for (c = 0; c < 16; c++) {
		int m = user_mute[c] || (solo >= 0 && solo != c);
		if (m && !chmute[c]) { chmute[c] = 1; syn_release_chan(c); }
		else chmute[c] = m;
	}
	syn_flush();
}
static void apply_mute(void) { lock(); apply_mute_(); unlock(); }

static void seek_to_(double t)
{
	long i;
	syn_release_chan(-1);
	syn_flush();
	syn_reset_chans();
	cur_us = 500000;
	if (!have_song) return;
	if (t < 0) t = 0;
	if (t > song.len) t = song.len;
	for (i = 0; i < song.nev && song.ev[i].t < t; i++) {
		struct mev *e = &song.ev[i];
		if ((e->st & 0xf0) == 0xb0) syn_control(e->st & 15, e->a, e->b);
		else if ((e->st & 0xf0) == 0xc0) chprog[e->st & 15] = e->a & 127;
		else if (e->st == 0xff && e->a == 0x51) cur_us = e->us;
	}
	pos = i;
	songt = t;
	basesong = t; basewall = tnow();
}
static void seek_to(double t) { lock(); seek_to_(t); unlock(); }

static void transport_stop_(void)
{
	playing = paused = 0;
	syn_all_off();
	seek_to(0);
}
static void transport_stop(void) { lock(); transport_stop_(); unlock(); }

static void transport_play_(void)
{
	if (!have_song) { status("No song loaded: F2 or File > Open picks one"); return; }
	if (playing && !paused) { paused = 1; syn_release_chan(-1); syn_flush(); return; }
	if (!playing && pos >= song.nev) seek_to(0);
	playing = 1; paused = 0;
	basewall = tnow(); basesong = songt;
}
static void transport_play(void) { lock(); transport_play_(); unlock(); }

/* (re)load the song's instruments: voices must be silent while the buffer changes */
static void load_samples_(void)
{
	double t;
	syn_all_off();
	t = now(); while (now() - t < 0.03) ;
	syn_plan_song(&song);
}
static void load_samples(void) { lock(); load_samples_(); unlock(); }

static int open_song_(const char *fn)
{
	struct song s;
	int c;
	if (song_load(&s, fn)) { status("%.50s: %s", fn, syn_err); return -1; }
	if (playing) transport_stop();
	song_free(&song);
	song = s;
	have_song = 1;
	strncpy(songpath, fn, sizeof songpath - 1);
	build_pattern();
	for (c = 0; c < 16; c++) vu[c] = 0;
	load_samples();
	seek_to(0);
	if (syn_missing) status("%s: DMA buffer full, %d notes use stand-in samples", song.name, syn_missing);
	else status("%s: %d samples, %lu of %lu KB", song.name, nbank, ndata * 2 / 1024, size / 1024);
	return 0;
}
static int open_song(const char *fn) { int r; lock(); r = open_song_(fn); unlock(); return r; }

static void transport_tick_(void)
{
	double t;
	if (!playing || paused) return;
	t = basesong + (tnow() - basewall) * speed / 100.0;
	while (pos < song.nev && song.ev[pos].t <= t) {
		struct mev *e = &song.ev[pos++];
		int c = e->st & 15;
		double late = (t - e->t) * 100.0 / speed;
		late_sum += late; late_n++;
		if (late > late_max) late_max = late;
		if (e->st == 0xff) { if (e->a == 0x51) cur_us = e->us; continue; }
		syn_event(e);
		if ((e->st & 0xf0) == 0x90 && e->b && !chmute[c] && c != 9) {
			int v = e->b * chgain[c] / 100;
			if (v > 127) v = 127;
			if (v > vu[c]) vu[c] = v;
		}
	}
	syn_flush();
	songt = t;
	if (pos >= song.nev && t > song.len + 1.5) {
		if (looping) seek_to(0);
		else { playing = 0; seek_to(0); status("End of song"); if (exit_at_end) quit = 1; }
	}
}
static void transport_tick(void) { lock(); transport_tick_(); unlock(); }

static void set_chgain_(int c, int v)
{
	if (v < 0) v = 0;
	if (v > 150) v = 150;
	chgain[c] = v;
	syn_relevel(c);
	syn_flush();
}
static void set_chgain(int c, int v) { lock(); set_chgain_(c, v); unlock(); }

static void set_master_(long g)
{
	int c;
	if (g < 0) g = 0;
	if (g > 0x7fff) g = 0x7fff;
	gain = g;
	for (c = 0; c < 16; c++) syn_relevel(c);
	syn_flush();
}
static void set_master(long g) { lock(); set_master_(g); unlock(); }

/* ------------------------------------------------------------------ layout */
/* rows: 0 menu | 1 frame | 2 transport | 3 progress | 4 rule | 5 header | 6 rule |
   PY.. pattern (PH rows) | MY rule | MY+1..4 meters+faders | MY+5 volume | MY+6 mute/solo |
   MY+7 frame | H-1 status */
#define PY 7
#define PH (H - 16)
#define MY (PY + PH)
#define CX(c) (5 + (c) * 4)	/* channel column x, 3 wide */
#define RX 70			/* right panel text x (9 wide) */

static const char *nn[12] = { "C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-" };
static const char *drum[47] = { "BD2", "BD1", "Stk", "SD1", "Clp", "SD2", "LFT", "HHc", "HFT", "HHp", "LoT", "HHo", "LMT",
	"HMT", "Cr1", "HiT", "Rd1", "Chn", "RdB", "Tmb", "Spl", "Cow", "Cr2", "Vib", "Rd2", "HBo", "LBo", "MCo",
	"OCo", "LCo", "HTi", "LTi", "HAg", "LAg", "Cab", "Mar", "SWh", "LWh", "SGu", "LGu", "Clv", "HWB",
	"LWB", "MCu", "OCu", "MTr", "OTr" };

static const char *menus[] = { "File", "Play", "Mixer", "Options", "Help" };
#define NMENU 5
static int menu_open = -1, menu_item;
static int menu_x(int m) { int i, x = 1; for (i = 0; i < m; i++) x += strlen(menus[i]) + 3; return x; }

enum { C_OPEN = 1, C_RELOAD, C_QUIT, C_PLAY, C_STOP, C_REW, C_BACK, C_FWD, C_LOOP, C_MUTE, C_SOLO, C_UNMUTE, C_RESETVOL,
       C_VOICES, C_VOLUP, C_VOLDN, C_TRUP, C_TRDN, C_SPUP, C_SPDN, C_HELP, C_ABOUT, C_PANIC };

static void draw_menubar(void)
{
	int i;
	fill(0, 0, W, 1, ' ', T_BAR);
	for (i = 0; i < NMENU; i++) {
		int x = menu_x(i), w = strlen(menus[i]) + 2;
		unsigned char a = menu_open == i ? T_SEL : T_BAR;
		at(x, 0, a); pr(" %s ", menus[i]);
		put(x + 1, 0, menus[i][0], menu_open == i ? A(BLUE, CYAN) : T_BARKEY);
		region(x, 0, w, 1, R_MENU, i);
	}
	at(W - 28, 0, T_BARDIM); s_("owlmidi " VERSION);
	put(cx + 1, 0, U_DOT, T_BARDIM);
	at(cx + 3, 0, T_BARDIM); s_(ENGINE);
}

/* a button made of glyphs or text */
static void button(int x, int y, int g1, int g2, unsigned char a, int cmd)
{
	put(x, y, ' ', a); put(x + 1, y, g1, a);
	if (g2) { put(x + 2, y, g2, a); put(x + 3, y, ' ', a); region(x, y, 4, 1, R_BTN, cmd); }
	else { put(x + 2, y, ' ', a); region(x, y, 3, 1, R_BTN, cmd); }
}

static void draw_transport(void)
{
	int run = playing && !paused, i, w = W - 4, f;
	frame(0, 1, W, H - 2, T_FRAME, 0);
	at(2, 1, T_TEXT); s_(" ");
	at(3, 1, have_song ? T_HI : T_DIM); s_(have_song ? song.name : "no song loaded");
	if (have_song) { at(cx, 1, T_DIM); s_(" "); put(cx, 1, U_DOT, T_DIM); cx++; pr(" %d tracks", song.ntrk); }
	at(cx, 1, T_TEXT); s_(" ");
	button(2, 2, U_BACK, U_BACK, T_TEXT, C_BACK);
	button(7, 2, run ? U_DV : U_PLAY, 0, run ? A(BLACK, GREEN) : A(LGREEN, BLACK), C_PLAY);
	button(11, 2, U_SQ, 0, playing ? T_TEXT : A(LRED, BLACK), C_STOP);
	button(15, 2, U_PLAY, U_PLAY, T_TEXT, C_FWD);
	at(22, 2, run ? A(LGREEN, BLACK) : paused ? A(YELLOW, BLACK) : T_DIM);
	s_(run ? "PLAYING" : paused ? "PAUSED" : "STOPPED");
	at(32, 2, T_HI); pr("%d:%02d", (int)songt / 60, (int)songt % 60);
	at(cx, 2, T_DIM); pr(" / %d:%02d", have_song ? (int)song.len / 60 : 0, have_song ? (int)song.len % 60 : 0);
	at(46, 2, T_VAL); pr("%3.0f", have_song ? bpm() : 0.0); at(cx, 2, T_DIM); s_(" bpm");
	at(56, 2, T_DIM); s_("row "); at(cx, 2, T_HI); pr("%ld", have_song ? cur_row() : 0L);
	at(70, 2, looping ? A(BLACK, MAGENTA) : T_DIM); s_(" LOOP ");
	region(70, 2, 6, 1, R_BTN, C_LOOP);
	/* progress: half-cell resolution */
	f = have_song && song.len > 0 ? (int)(songt / song.len * w * 2) : 0;
	for (i = 0; i < w; i++) {
		int h = f - 2 * i;
		if (h >= 2) put(2 + i, 3, U_FULL, A(CYAN, BLACK));
		else if (h == 1) put(2 + i, 3, U_LH, A(LCYAN, BLACK));
		else put(2 + i, 3, U_H, T_FRAME);
	}
	region(2, 3, w, 1, R_SEEK, 0);
}

/* horizontal rule across the workspace, with joints at the channel columns */
static void rule(int y, int joint)
{
	int c;
	put(0, y, U_LT, T_FRAME);
	hl(1, y, W - 2, U_H, T_FRAME);
	put(W - 1, y, U_RT, T_FRAME);
	put(4, y, joint, T_FRAME);
	for (c = 0; c < 16; c++) put(CX(c) + 3, y, joint, T_FRAME);
}

static void draw_pattern(void)
{
	long r0, r, cr = have_song ? cur_row() : 0;
	int c, y, joint;
	rule(4, U_TT);
	rule(6, U_X);
	/* header */
	at(1, 5, T_DIM); s_("row");
	put(4, 5, U_V, T_FRAME);
	for (c = 0; c < 16; c++) {
		int x = CX(c), used = have_song && song.used[c];
		unsigned char a = c == sel ? T_SEL : chmute[c] ? A(RED, BLACK) : used ? T_HI : T_DIM;
		at(x, 5, a);
		if (c == 9) s_(" Dr"); else pr(" %02d", c + 1);
		put(x + 3, 5, U_V, T_FRAME);
		region(x, 5, 3, 1, R_CHAN, c);
		region(x, PY, 3, PH, R_CHAN, c);
	}
	at(RX, 5, T_ACC); s_("Channel");
	/* rows */
	r0 = cr - PH / 2;
	for (y = 0; y < PH; y++) {
		int cur = (y == PH / 2);
		unsigned char bg = cur ? BLUE : BLACK;
		r = r0 + y;
		fill(1, PY + y, 68, 1, ' ', A(LGRAY, bg));
		put(4, PY + y, U_V, A(DGRAY, bg));
		for (c = 0; c < 16; c++) put(CX(c) + 3, PY + y, U_V, A(DGRAY, bg));
		if (!have_song || r < 0 || r >= nrows) continue;
		at(1, PY + y, cur ? A(YELLOW, BLUE) : r % 16 == 0 ? A(BROWN, BLACK) : r % 4 == 0 ? T_TEXT : T_DIM);
		pr("%3ld", r % 1000);
		for (c = 0; c < 16; c++) {
			int n = pat_note[r * 16 + c], x = CX(c);
			if (n) {
				int k = n - 1, v = pat_vel[r * 16 + c];
				unsigned char fg = chmute[c] ? DGRAY : cur ? WHITE : c == sel ? LCYAN : v > 100 ? WHITE : LGRAY;
				at(x, PY + y, A(fg, bg));
				if (c == 9) s_(k >= 35 && k <= 81 ? drum[k - 35] : "Prc");
				else pr("%s%d", nn[k % 12], k / 12 - 1);
			} else {
				unsigned char a = cur ? A(LBLUE, BLUE) : c == sel ? A(CYAN, BLACK) : r % 4 == 0 ? A(DGRAY, BLACK) : A(DGRAY, BLACK);
				put(x + 1, PY + y, U_DOT, a);
			}
		}
	}
	if (!have_song) {
		at(14, PY + PH / 2 - 1, T_TEXT); s_("Press F2, or click File, to open a MIDI file.");
		at(14, PY + PH / 2 + 1, T_DIM); s_("F1 lists the keys. Q quits.");
	}
	/* right panel: selected channel */
	joint = 0;
	(void)joint;
	fill(RX - 1, PY, 10, PH, ' ', T_TEXT);
	{
		int p = have_song ? song.prog[sel] : -1, i, on = 0, line = 0;
		char nm[12];
		const char *sm = syn_prog_sample(sel == 9 ? 128 : p >= 0 ? p : 0);
		at(RX + 7, 5, T_HI); pr("%2d", sel + 1);
		if (sel == 9) strcpy(nm, "Drum kit");
		else { strncpy(nm, gm_names[p >= 0 ? p : 0], 9); nm[9] = 0; }
		at(RX, PY + line++, T_HI); s_(nm);
		at(RX, PY + line, T_DIM);
		if (have_song && song.used[sel] && sm) { put(RX, PY + line, U_NOTE, A(CYAN, BLACK)); at(RX + 1, PY + line, T_DIM); pr("%.8s", sm); }
		line++;
		line++;
		at(RX, PY + line, T_DIM); s_("notes"); at(RX + 6, PY + line++, T_TEXT); pr("%d", have_song ? song.used[sel] : 0);
		at(RX, PY + line, T_DIM); s_("vol"); at(RX + 5, PY + line++, T_VAL); pr("%3d", chgain[sel]);
		if (line < PH) {
			at(RX, PY + line++, user_mute[sel] ? A(LRED, BLACK) : solo == sel ? A(YELLOW, BLACK) : T_DIM);
			s_(user_mute[sel] ? "muted" : solo == sel ? "solo" : chmute[sel] ? "silenced" : "");
		}
		for (i = 0; i < nv; i++) on += vo[i].on;
		if (line < PH) { at(RX, PY + line, T_DIM); s_("voices"); at(RX + 7, PY + line++, T_TEXT); pr("%d", on); }
		for (i = 0; i < nv && line < PH; i++) {
			put(RX + (i % 8), PY + line, vo[i].on ? U_SQ : U_DOT, vo[i].on ? (vo[i].chan == sel ? A(LCYAN, BLACK) : A(LGREEN, BLACK)) : T_DIM);
			if (i % 8 == 7) line++;
		}
	}
}

static void draw_mixer(void)
{
	int c, j;
	rule(MY, U_X);
	put(W - 1, MY + 7, U_BR, T_FRAME);
	at(1, MY + 1, T_DIM); s_("mix");
	at(1, MY + 5, T_DIM); s_("vol");
	at(1, MY + 6, T_DIM); s_("m/s");
	for (j = 1; j <= 6; j++) put(4, MY + j, U_V, T_FRAME);
	for (c = 0; c < 16; c++) {
		int x = CX(c);
		int lv = vu[c] * 8 / 127 + (vu[c] > 0 ? 1 : 0);	/* 0..8 half cells */
		int fv = (chgain[c] * 8 + 75) / 150;		/* fader, 0..8 half cells */
		int muted = chmute[c];
		unsigned char fc = muted ? DGRAY : c == sel ? LCYAN : CYAN;
		if (lv > 8) lv = 8;
		for (j = 0; j < 4; j++) {	/* j = 0 top row */
			int y = MY + 1 + j, b = 3 - j;	/* b = 0 bottom */
			unsigned char col = b >= 3 ? LRED : b >= 2 ? YELLOW : LGREEN;
			if (lv >= 2 * b + 2) put(x, y, U_FULL, A(col, BLACK));
			else if (lv == 2 * b + 1) put(x, y, U_LOW, A(col, BLACK));
			else put(x, y, U_DOT, T_DIM);
			put(x + 1, y, ' ', T_TEXT);
			if (fv >= 2 * b + 2) put(x + 2, y, U_FULL, A(fc, BLACK));
			else if (fv == 2 * b + 1) put(x + 2, y, U_LOW, A(fc, BLACK));
			else put(x + 2, y, U_DOT, T_DIM);
		}
		region(x, MY + 1, 3, 4, R_FADER, c);
		at(x, MY + 5, c == sel ? A(BLACK, CYAN) : chgain[c] != 100 ? T_VAL : T_TEXT); pr("%3d", chgain[c]);
		region(x, MY + 5, 3, 1, R_VOL, c);
		put(x, MY + 6, 'M', user_mute[c] ? A(WHITE, RED) : T_DIM);
		put(x + 1, MY + 6, ' ', T_TEXT);
		put(x + 2, MY + 6, 'S', solo == c ? A(BLACK, BROWN) : T_DIM);
		region(x, MY + 6, 1, 1, R_MUTE, c);
		region(x + 2, MY + 6, 1, 1, R_SOLO, c);
		for (j = 1; j <= 6; j++) put(x + 3, MY + j, U_V, T_FRAME);
	}
	/* right panel: master */
	fill(RX - 1, MY + 1, 10, 6, ' ', T_TEXT);
	at(RX, MY + 1, T_ACC); s_("Master");
	{
		int i, f = (int)(gain * 16 / 0x7fff);
		for (i = 0; i < 8; i++) {
			int h = f - 2 * i;
			put(RX + i, MY + 2, h >= 2 ? U_FULL : h == 1 ? U_LH : U_H, h > 0 ? A(CYAN, BLACK) : T_FRAME);
		}
		region(RX, MY + 2, 8, 1, R_MASTER, 0);
	}
	at(RX, MY + 3, T_VAL); pr("%3ld%%", gain * 100 / 0x7fff);
	at(RX, MY + 4, T_DIM); s_("tr"); at(RX + 3, MY + 4, transpose ? T_VAL : T_TEXT); pr("%+d", transpose);
	at(RX, MY + 5, T_DIM); s_("tempo"); at(RX + 6, MY + 5, speed != 100 ? T_VAL : T_TEXT); pr("%d", speed);
	at(RX, MY + 6, T_DIM); s_("vox"); at(RX + 4, MY + 6, T_TEXT); pr("%d", nv);
	region(RX, MY + 6, 6, 1, R_BTN, C_VOICES);
}

static void draw_status(void)
{
	static const struct { const char *k, *l; int key; } hint[] = {
		{ "F1", "Help", K_F1 }, { "F2", "Open", K_F2 }, { "F10", "Menu", K_F10 }, { "Q", "Quit", 'q' }, { 0, 0, 0 } };
	int i, x;
	fill(0, H - 1, W, 1, ' ', T_BAR);
	at(1, H - 1, T_BAR);
	if (msg[0] && now() - msgt < 6) pr("%.50s", msg);
	else if (!drv_open) { at(1, H - 1, A(LRED, BLUE)); s_("no DSP (-nodsp)"); }
	else if (errident) { at(1, H - 1, A(LRED, BLUE)); pr("DSP error %04x", errident); }
	else { at(1, H - 1, T_BARDIM); pr("DSP running  %lu notes", notes_played); }
	x = W - 2;
	for (i = 0; hint[i].k; i++) x -= strlen(hint[i].k) + strlen(hint[i].l) + 3;
	for (i = 0; hint[i].k; i++) {
		int w = strlen(hint[i].k) + strlen(hint[i].l) + 2;
		at(x, H - 1, T_BARKEY); s_(hint[i].k);
		at(cx + 1, H - 1, T_BAR); s_(hint[i].l);
		region(x, H - 1, w, 1, R_KEY, hint[i].key);
		x += w + 1;
	}
}

/* ------------------------------------------------------------------ menus */
struct mitem { const char *label; const char *key; int cmd; };
static const struct mitem m_file[] = { { "Open...", "F2", C_OPEN }, { "Reload", "^R", C_RELOAD }, { "Quit", "Q", C_QUIT }, { 0, 0, 0 } };
static const struct mitem m_play[] = { { "Play / Pause", "Space", C_PLAY }, { "Stop", "S", C_STOP }, { "Rewind", "Home", C_REW },
				       { "Back a bar", "PgUp", C_BACK }, { "Forward a bar", "PgDn", C_FWD },
				       { "Loop", "L", C_LOOP }, { "All notes off", "P", C_PANIC }, { 0, 0, 0 } };
static const struct mitem m_mix[] = { { "Mute channel", "M", C_MUTE }, { "Solo channel", "O", C_SOLO }, { "Unmute all", "U", C_UNMUTE },
				      { "Reset faders", "R", C_RESETVOL }, { "Master up", "+", C_VOLUP }, { "Master down", "-", C_VOLDN }, { 0, 0, 0 } };
static const struct mitem m_opt[] = { { "Voices 4/8/12/16", "V", C_VOICES }, { "Transpose up", "]", C_TRUP }, { "Transpose down", "[", C_TRDN },
				      { "Tempo faster", ">", C_SPUP }, { "Tempo slower", "<", C_SPDN }, { 0, 0, 0 } };
static const struct mitem m_help[] = { { "Keys and mouse", "F1", C_HELP }, { "About", "", C_ABOUT }, { 0, 0, 0 } };
static const struct mitem *mlist[NMENU] = { m_file, m_play, m_mix, m_opt, m_help };

static int menu_n(int m) { int n; for (n = 0; mlist[m][n].label; n++) ; return n; }

static void draw_menu(void)
{
	const struct mitem *it;
	int n, i, x, w = 0;
	if (menu_open < 0) return;
	it = mlist[menu_open];
	n = menu_n(menu_open);
	for (i = 0; i < n; i++) { int l = strlen(it[i].label) + strlen(it[i].key) + 5; if (l > w) w = l; }
	x = menu_x(menu_open) - 1;
	dialog(x, 1, w + 2, n + 2, 0);
	for (i = 0; i < n; i++) {
		unsigned char a = i == menu_item ? T_SEL : T_DLG;
		fill(x + 1, 2 + i, w, 1, ' ', a);
		at(x + 2, 2 + i, a); s_(it[i].label);
		at(x + w - strlen(it[i].key), 2 + i, i == menu_item ? A(BLUE, CYAN) : T_DLGFRAME); s_(it[i].key);
		region(x + 1, 2 + i, w, 1, R_MENUITEM, i);
	}
}

/* ------------------------------------------------------------------ drawing */
static void draw_all(void)
{
	nreg = 0;
	fill(0, 1, W, H - 1, ' ', T_TEXT);
	draw_menubar();
	draw_transport();
	draw_pattern();
	draw_mixer();
	draw_status();
	draw_menu();
}

/* loading converts samples the first time they are used: show it moving */
static void progress(int done, int total)
{
	static double last;
	if (done < total && now() - last < 0.15) return;
	last = now();
	status("Loading samples: %d of %d", done, total);
	draw_all();
	present();
}

/* ------------------------------------------------------------------ dialogs */
static void text_dialog(const char *title, const char **lines)
{
	int n, i, w = 0, x, y, bx;
	for (n = 0; lines[n]; n++) if ((int)strlen(lines[n]) > w) w = strlen(lines[n]);
	w += 6; x = (W - w) / 2; y = (H - n - 4) / 2;
	if (y < 1) y = 1;
	for (;;) {
		int k;
		draw_all();
		dialog(x, y, w, n + 4, title);
		for (i = 0; i < n; i++) {
			const char *l = lines[i];
			at(x + 3, y + 1 + i, *l == '@' ? A(YELLOW, BLUE) : A(LGRAY, BLUE));
			s_(*l == '@' ? l + 1 : l);
		}
		bx = x + w / 2 - 4;
		at(bx, y + n + 2, T_SEL); s_("   OK   ");
		present();
		k = getkey(80);
		if (k == K_ENTER || k == K_ESC || k == ' ' || k == 'q') return;
		if (k == K_MOUSE && ms.kind == MS_PRESS) {
			if (ms.x < x || ms.x >= x + w || ms.y < y || ms.y >= y + n + 4) return;
			if (ms.y == y + n + 2 && ms.x >= bx && ms.x < bx + 8) return;
		}
	}
}

static void help_dialog(void)
{
	static const char *l[] = {
		"@Transport",
		"Space  play/pause     S  stop     Home  rewind",
		"PgUp/PgDn  back/forward a bar     L  loop",
		"P  all notes off      < >  tempo   [ ]  transpose",
		"",
		"@Mixer",
		"Left/Right  pick channel   Up/Down  channel volume",
		"M  mute    O  solo    U  unmute all    R  reset faders",
		"+ -  master volume    V  voices (4/8/12/16)",
		"",
		"@Mouse",
		"Click buttons, menus, channel headers and M/S.",
		"Click or drag faders, the master bar and the progress",
		"bar. Right-click a channel to mute it.",
		"",
		"@Other",
		"F2 open   F10 menus   Ctrl-R reload   Ctrl-L redraw",
		0 };
	text_dialog("Keys and mouse", l);
}

static void about_dialog(void)
{
	static const char *l[] = {
		"@owlmidi " VERSION,
		"MIDI player and mixer for OS/2 and the IBM",
		"Mwave DSP. Part of OwlWave.",
		"",
		"The DSP does the synthesis (IBM's SYN22K).",
		"It reads the instrument samples from memory",
		"by ISA bus-master DMA.",
		0 };
	text_dialog("About", l);
}

struct dent { char name[256]; int dir; };	/* dir: 1 directory, 2 drive */
static int dcmp(const void *a, const void *b)
{
	const struct dent *x = a, *y = b;
	int p = x->dir == 1 ? 0 : x->dir ? 2 : 1, q = y->dir == 1 ? 0 : y->dir ? 2 : 1;	/* directories, files, drives */
	return p != q ? p - q : stricmp(x->name, y->name);
}

static char curdir[512] = ".";
static struct dent *ents;
static int entcap;

static void add_ent(int *n, const char *name, int dir)
{
	if (*n == entcap) {
		struct dent *p = realloc(ents, (entcap + 128) * sizeof *ents);
		if (!p) return;
		ents = p; entcap += 128;
	}
	strncpy(ents[*n].name, name, 255); ents[*n].name[255] = 0;
	ents[(*n)++].dir = dir;
}

/* dir + name, where dir may already end in a backslash (C:\) */
static void join(char *p, const char *dir, const char *name)
{
	int l = strlen(dir);
	sprintf(p, "%.500s%s%.255s", dir, l && (dir[l - 1] == '\\' || dir[l - 1] == ':') ? "" : "\\", name);
}

static void open_dialog(void)
{
	int n, i, selp = 0, top = 0, x = 12, y = 3, w = 56, h = H - 6, rows = h - 5;
	int lastclick = -1;
	double lastt = 0;
	for (;;) {
		DIR *d = opendir(curdir);
		struct dirent *e;
		ULONG dsk = 0, map = 0;
		n = 0;
		if (!d) status("can't read %.60s", curdir);
		while (d && (e = readdir(d))) {
			int l = strlen(e->d_name), isdir = (e->d_attr & _A_SUBDIR) != 0;
			if (!strcmp(e->d_name, ".")) continue;
			if (!strcmp(e->d_name, "..") && strlen(curdir) <= 3) continue;
			if (!isdir && !(l > 4 && (!stricmp(e->d_name + l - 4, ".mid") || !stricmp(e->d_name + l - 4, ".rmi")))) continue;
			add_ent(&n, e->d_name, isdir);
		}
		if (d) closedir(d);
		DosQueryCurrentDisk(&dsk, &map);
		for (i = 0; i < 26; i++) if (map & (1UL << i)) {
			char dn[4];
			sprintf(dn, "%c:\\", 'A' + i);
			if (toupper((unsigned char)curdir[0]) != dn[0]) add_ent(&n, dn, 2);
		}
		qsort(ents, n, sizeof *ents, dcmp);
		if (selp >= n) selp = n - 1;
		if (selp < 0) selp = 0;
		for (;;) {
			int k, go = 0;
			h = H - 6; rows = h - 5;
			if (selp < top) top = selp;
			if (selp >= top + rows) top = selp - rows + 1;
			draw_all();
			dialog(x, y, w, h, "Open MIDI file");
			at(x + 2, y + 1, A(LCYAN, BLUE)); pr("%.*s", w - 4, curdir);
			hl(x + 1, y + 2, w - 2, U_H, A(CYAN, BLUE));
			for (i = 0; i < rows && top + i < n; i++) {
				struct dent *de = &ents[top + i];
				unsigned char a = top + i == selp ? T_SEL : de->dir ? A(WHITE, BLUE) : A(LGRAY, BLUE);
				fill(x + 1, y + 3 + i, w - 2, 1, ' ', a);
				at(x + 3, y + 3 + i, a);
				if (de->dir) { pr(de->dir == 2 ? "%.*s" : "%.*s\\", w - 8, de->name); }
				else { put(x + 2, y + 3 + i, U_NOTE, top + i == selp ? A(BLUE, CYAN) : A(CYAN, BLUE)); pr("%.*s", w - 8, de->name); }
			}
			if (n > rows) {	/* scrollbar */
				int th = rows * rows / n, ty = (rows - th) * top / (n - rows);
				if (th < 1) th = 1;
				for (i = 0; i < rows; i++) put(x + w - 2, y + 3 + i, i >= ty && i < ty + th ? U_FULL : U_SHADE, A(CYAN, BLUE));
			}
			if (!n) { at(x + 3, y + 3, A(LGRAY, BLUE)); s_("no .mid files here"); }
			at(x + 2, y + h - 2, A(LCYAN, BLUE)); s_("Enter");
			at(cx + 1, y + h - 2, A(LGRAY, BLUE)); s_("open   ");
			at(cx, y + h - 2, A(LCYAN, BLUE)); s_("Bksp");
			at(cx + 1, y + h - 2, A(LGRAY, BLUE)); s_("up   ");
			at(cx, y + h - 2, A(LCYAN, BLUE)); s_("Esc");
			at(cx + 1, y + h - 2, A(LGRAY, BLUE)); s_("cancel   or double-click");
			present();
			k = getkey(80);
			if (k == K_ESC) return;
			if (k == K_MOUSE) {
				int row = ms.y - (y + 3);
				if (ms.kind != MS_PRESS) continue;
				if (ms.x < x || ms.x >= x + w || ms.y < y || ms.y >= y + h) return;
				if (n > rows && ms.x == x + w - 2 && row >= 0 && row < rows) { selp = (n - 1) * row / (rows - 1); continue; }
				if (row >= 0 && row < rows && top + row < n && ms.x > x && ms.x < x + w - 2) {
					int idx = top + row;
					if (idx == lastclick && now() - lastt < 0.5) go = 1;
					selp = idx; lastclick = idx; lastt = now();
					if (!go) continue;
				} else continue;
			}
			if (k == K_UP && selp > 0) selp--;
			else if (k == K_DOWN && selp < n - 1) selp++;
			else if (k == K_PGUP) selp = selp > rows ? selp - rows : 0;
			else if (k == K_PGDN) selp = selp + rows < n ? selp + rows : n - 1;
			else if (k == K_HOME) selp = 0;
			else if (k == K_END) selp = n - 1;
			else if (k == K_BS || ((k == K_ENTER || go) && n && ents[selp].dir)) {
				char p[1024];
				if (k == K_BS) join(p, curdir, "..");
				else if (ents[selp].dir == 2) strcpy(p, ents[selp].name);
				else join(p, curdir, ents[selp].name);
				if (!_fullpath(curdir, p, sizeof curdir)) strcpy(curdir, "C:\\");
				selp = top = 0; lastclick = -1;
				break;
			} else if ((k == K_ENTER || go) && n) {
				char p[1024];
				join(p, curdir, ents[selp].name);
				if (!open_song(p)) { transport_play(); return; }
			} else if (k > 32 && k < 127) {
				for (i = 0; i < n; i++) if ((ents[i].name[0] | 32) == (k | 32)) { selp = i; break; }
			}
		}
	}
}

/* ------------------------------------------------------------------ commands */
#define VMAX 16
static void relink_voices_(int n)
{
	int i;
	unsigned short z[VCBW];
	syn_all_off();
	nv = n;
	memset(z, 0, sizeof z);
	for (i = 0; i < nv; i++) {
		z[0] = (unsigned short)(i + 1 < nv ? vcb0 + 2 * VCBW * (i + 1) : 0);
		dwrn(vcb0 + 2 * VCBW * i, z, VCBW);
		vo[i].on = 0; vo[i].age = 0;
	}
	if (drv_open) dwr(sym("TASK.SYN22K.tcb"), (unsigned short)(0xaf + 0x174 * nv));
}
static void relink_voices(int n) { lock(); relink_voices_(n); unlock(); }

static double bar_len(void) { return have_song ? 4.0 * cur_us / 1e6 : 2; }

static void set_speed(int s)
{
	if (s < 25 || s > 200) return;
	lock();
	transport_tick();		/* brings songt up to now */
	basesong = songt; basewall = tnow(); speed = s;
	unlock();
}

static void command(int cmd)
{
	int c;
	switch (cmd) {
	case C_OPEN: open_dialog(); break;
	case C_RELOAD: if (songpath[0]) { char p[512]; strcpy(p, songpath); open_song(p); } break;
	case C_QUIT: quit = 1; break;
	case C_PLAY: transport_play(); break;
	case C_STOP: transport_stop(); break;
	case C_REW: seek_to(0); break;
	case C_BACK: if (have_song) seek_to(songt - bar_len()); break;
	case C_FWD: if (have_song) seek_to(songt + bar_len()); break;
	case C_LOOP: looping = !looping; break;
	case C_PANIC: lock(); syn_all_off(); unlock(); status("All notes off"); break;
	case C_MUTE: user_mute[sel] = !user_mute[sel]; apply_mute(); break;
	case C_SOLO: solo = solo == sel ? -1 : sel; apply_mute(); break;
	case C_UNMUTE: for (c = 0; c < 16; c++) user_mute[c] = 0; solo = -1; apply_mute(); break;
	case C_RESETVOL: for (c = 0; c < 16; c++) set_chgain(c, 100); break;
	case C_VOICES: relink_voices(nv >= VMAX ? 4 : nv + 4); status("%d voices", nv); break;
	case C_VOLUP: set_master(gain + 0x7fff / 20); break;
	case C_VOLDN: set_master(gain - 0x7fff / 20); break;
	case C_TRUP: if (transpose < 12) { transpose++; if (have_song) { load_samples(); seek_to(songt); } } break;
	case C_TRDN: if (transpose > -24) { transpose--; if (have_song) { load_samples(); seek_to(songt); } } break;
	case C_SPUP: set_speed(speed + 5); break;
	case C_SPDN: set_speed(speed - 5); break;
	case C_HELP: help_dialog(); break;
	case C_ABOUT: about_dialog(); break;
	}
	lock(); syn_flush(); unlock();
}

static void key(int k);

/* mouse on the main screen */
static int drag_id, drag_arg;

static void drag_to(int x, int y)
{
	switch (drag_id) {
	case R_FADER: set_chgain(drag_arg, (MY + 4 - y) * 50); break;
	case R_MASTER: set_master(0x7fffL * (x - RX + 1) / 8); break;
	case R_SEEK:
		if (have_song) { double f = (double)(x - 2) / (W - 5); seek_to(f < 0 ? 0 : f > 1 ? song.len : f * song.len); }
		break;
	}
}

static void mouse(void)
{
	struct region *r = hit(ms.x, ms.y);
	if (menu_open >= 0) {
		if (r && r->id == R_MENUITEM) {
			menu_item = r->arg;
			if (ms.kind == MS_PRESS || (ms.kind == MS_RELEASE && ms.b == 0)) { int cmd = mlist[menu_open][menu_item].cmd; menu_open = -1; command(cmd); }
		} else if (r && r->id == R_MENU && ms.kind != MS_RELEASE) {
			if (ms.kind == MS_PRESS && r->arg == menu_open) menu_open = -1;
			else { menu_open = r->arg; menu_item = 0; }
		} else if (ms.kind == MS_PRESS) menu_open = -1;
		return;
	}
	if (ms.kind == MS_RELEASE) { drag_id = 0; return; }
	if (ms.kind == MS_DRAG) { if (drag_id) drag_to(ms.x, ms.y); return; }
	if (ms.kind != MS_PRESS || !r) return;
	if (ms.b == 2) {	/* right click: mute */
		if (r->id == R_CHAN || r->id == R_FADER || r->id == R_VOL) { sel = r->arg; command(C_MUTE); }
		return;
	}
	switch (r->id) {
	case R_MENU: menu_open = r->arg; menu_item = 0; break;
	case R_BTN: command(r->arg); break;
	case R_KEY: key(r->arg); break;
	case R_CHAN: sel = r->arg; break;
	case R_FADER: sel = r->arg; drag_id = R_FADER; drag_arg = r->arg; drag_to(ms.x, ms.y); break;
	case R_VOL: sel = r->arg; set_chgain(r->arg, 100); break;
	case R_MUTE: sel = r->arg; command(C_MUTE); break;
	case R_SOLO: sel = r->arg; command(C_SOLO); break;
	case R_MASTER: drag_id = R_MASTER; drag_to(ms.x, ms.y); break;
	case R_SEEK: drag_id = R_SEEK; drag_to(ms.x, ms.y); break;
	}
}

static void menu_key(int k)
{
	int n = menu_n(menu_open);
	if (k == K_LEFT) { menu_open = (menu_open + NMENU - 1) % NMENU; menu_item = 0; }
	else if (k == K_RIGHT) { menu_open = (menu_open + 1) % NMENU; menu_item = 0; }
	else if (k == K_UP) menu_item = (menu_item + n - 1) % n;
	else if (k == K_DOWN) menu_item = (menu_item + 1) % n;
	else if (k == K_ESC || k == K_F10) menu_open = -1;
	else if (k == K_ENTER) { int cmd = mlist[menu_open][menu_item].cmd; menu_open = -1; command(cmd); }
}

static void key(int k)
{
	if (k == K_MOUSE) { mouse(); return; }
	if (menu_open >= 0) { menu_key(k); return; }
	switch (k) {
	case ' ': command(C_PLAY); break;
	case 's': case 'S': command(C_STOP); break;
	case K_HOME: command(C_REW); break;
	case K_PGUP: command(C_BACK); break;
	case K_PGDN: command(C_FWD); break;
	case K_LEFT: sel = (sel + 15) % 16; break;
	case K_RIGHT: case '\t': sel = (sel + 1) % 16; break;
	case K_UP: set_chgain(sel, chgain[sel] + 5); break;
	case K_DOWN: set_chgain(sel, chgain[sel] - 5); break;
	case 'm': case 'M': command(C_MUTE); break;
	case 'o': case 'O': command(C_SOLO); break;
	case 'u': case 'U': command(C_UNMUTE); break;
	case 'r': case 'R': command(C_RESETVOL); break;
	case 'l': case 'L': command(C_LOOP); break;
	case 'p': case 'P': command(C_PANIC); break;
	case 'v': case 'V': command(C_VOICES); break;
	case '+': case '=': command(C_VOLUP); break;
	case '-': case '_': command(C_VOLDN); break;
	case ']': command(C_TRUP); break;
	case '[': command(C_TRDN); break;
	case '>': case '.': command(C_SPUP); break;
	case '<': case ',': command(C_SPDN); break;
	case 18: command(C_RELOAD); break;		/* Ctrl-R */
	case 12: memset(old, 0, sizeof old); force = 1; break;	/* Ctrl-L */
	case K_F1: command(C_HELP); break;
	case K_F2: command(C_OPEN); break;
	case K_F10: case 'f': case 'F': menu_open = 0; menu_item = 0; break;
	case 'q': case 'Q': case 3: case K_ESC: quit = 1; break;
	}
}

static void onsig(int s) { (void)s; quit = 1; }

/* ------------------------------------------------------------------ sequencer thread */
static double tick_ms;			/* what DosSleep(1) really takes */

static double until_next(void)		/* seconds to the next event; < 0 none coming */
{
	double d = -1;
	lock();
	if (playing && !paused) {
		if (pos < song.nev) {
			d = (song.ev[pos].t - (basesong + (tnow() - basewall) * speed / 100.0)) * 100.0 / speed;
			if (d < 0) d = 0;
		} else d = 0.05;
	}
	unlock();
	return d;
}

/* DosSleep wakes on clock ticks, up to 32 ms apart. Sleep while the next event
   is more than a tick away, then yield (DosSleep(0)) until it is due. */
static void seq_thread(void *arg)
{
	(void)arg;
	while (!quit) {
		double d = until_next();
		if (d < 0) DosSleep(20);
		else if (d * 1000 > 2 * tick_ms) DosSleep((ULONG)(d * 1000 > 100 ? 50 : 1));
		else if (d > 0) DosSleep(0);
		transport_tick();
	}
}

static void exe_dir(char *d)
{
	PTIB t;
	PPIB p;
	char *s;
	strcpy(d, ".");
	DosGetInfoBlocks(&t, &p);
	if (!DosQueryModuleName(p->pib_hmte, 256, d) && (s = strrchr(d, '\\'))) *s = 0;
}

static int is_dir(const char *p) { struct stat st; return !stat(p, &st) && S_ISDIR(st.st_mode); }

/* The samples, DSP image and cache belong to OwlWave: use the directory
   owlmidi.exe is in if it is OwlWave's, else \\OWLWAVE on that drive or on C:. */
static void owlwave_dir(char *d)
{
	char exe[260], p[300], drives[2];
	int i;
	exe_dir(exe);
	drives[0] = exe[1] == ':' ? exe[0] : 'C'; drives[1] = 'C';
	strcpy(d, exe);
	for (i = 0; i < 3; i++) {
		sprintf(p, "%s\\SAMPLES", d);
		if (is_dir(p)) return;
		if (i < 2) sprintf(d, "%c:\\OWLWAVE", drives[i]);
	}
}

static void usage(void)
{
	fprintf(stderr, "owlmidi " VERSION " - MIDI player for the Mwave wavetable synth (OwlWave)\n"
		"usage: owlmidi [options] [FILE.MID | DIRECTORY]\n"
		"  -x          quit at the end of the song\n"
		"  -n N        voices, 1 to 16 (default 16)\n"
		"  -d DIR      IBM's sample WAVs   (default SAMPLES in OwlWave's directory)\n"
		"  -c DIR      converted samples   (default CACHE there)\n"
		"  -i FILE     DSP image           (default SYNI.IMG there)\n"
		"  -s FILE     its symbol file     (default SYNI.SYM there)\n"
		"  -b HEX      DSP port base       (default 4e30)\n"
		"  -nodsp      no sound: try the screen without the hardware\n");
}

int main(int argc, char **argv)
{
	static char home[260], dir[260], img[260], symf[260];
	const char *start = 0;
	int i, k, tid;
	double lastdraw = 0, lastvu = 0, t;
	DosError(FERR_DISABLEHARDERR);		/* an empty drive A: is not worth a pop-up */
	owlwave_dir(home);
	sprintf(dir, "%s\\SAMPLES", home); sprintf(cachedir, "%s\\CACHE", home);
	sprintf(img, "%s\\SYNI.IMG", home); sprintf(symf, "%s\\SYNI.SYM", home);
	for (i = 1; i < argc; i++) {
		char *a = argv[i];
		if (*a != '-' && *a != '/') { start = a; continue; }
		a++;
		if (*a == '-') a++;
		if (!stricmp(a, "nodsp")) syn_nodsp = 1;
		else if (!stricmp(a, "x")) exit_at_end = 1;
		else if (!a[0] || a[1] || !strchr("ndcisb", *a) || i + 1 >= argc) { usage(); return 2; }
		else {
			char *v = argv[++i];
			switch (*a) {
			case 'n': nv = atoi(v); break;
			case 'd': strncpy(dir, v, 255); break;
			case 'c': strncpy(cachedir, v, 255); break;
			case 'i': strncpy(img, v, 255); break;
			case 's': strncpy(symf, v, 255); break;
			case 'b': dsp_base = (unsigned short)strtoul(v, 0, 16); break;
			}
		}
	}
	if (cachedir[0] && !is_dir(cachedir) && mkdir(cachedir)) cachedir[0] = 0;	/* read-only disk: no cache */
	if (con_alloc() || DosCreateMutexSem(0, &synlock, 0, FALSE)) { fprintf(stderr, "owlmidi: out of memory\n"); return 1; }
	if (!syn_nodsp) fprintf(stderr, "Starting the Mwave synth...\n");
	if (syn_init(img, symf, dir)) { fprintf(stderr, "owlmidi: %s\n", syn_err); return 1; }
	syn_progress = progress;
	signal(SIGINT, onsig); signal(SIGTERM, onsig); signal(SIGBREAK, onsig);
	DosSleep(1);
	t = now();
	for (i = 0; i < 8; i++) DosSleep(1);
	tick_ms = (now() - t) * 1000 / 8;
	if (!getcwd(curdir, sizeof curdir)) strcpy(curdir, "C:\\");
	if (con_on()) { fprintf(stderr, "owlmidi: needs an 80-column text screen\n"); return 1; }
	tid = _beginthread(seq_thread, 0, 65536, 0);
	if (tid == -1) { con_off(); fprintf(stderr, "owlmidi: can't start the sequencer thread\n"); return 1; }
	if (start) {
		if (is_dir(start)) { if (!_fullpath(curdir, start, sizeof curdir)) strcpy(curdir, start); open_dialog(); }
		else if (!open_song(start)) transport_play();
	}
	while (!quit) {
		double tn2;
		k = getkey(30);
		while (k) {
			key(k);
			if (quit) break;
			k = getkey(0);
		}
		tn2 = now();
		if (tn2 - lastvu > 0.05) {
			int c, d = (int)((tn2 - lastvu) * 160);
			for (c = 0; c < 16; c++) vu[c] = vu[c] > d ? vu[c] - d : 0;
			lastvu = tn2;
		}
		if (tn2 - lastdraw > 0.07) { draw_all(); present(); lastdraw = tn2; }
	}
	{ TID w = tid; DosWaitThread(&w, DCWW_WAIT); }
	syn_all_off();
	con_off();
	printf("\n%lu notes played", notes_played);	/* below the session title line */
	if (late_n) printf(", events late by %.1f ms on average, %.1f ms at worst (clock tick %.1f ms)",
		late_sum * 1000 / late_n, late_max * 1000, tick_ms);
	printf("%s\n", errident ? "\nThe DSP reported a DMA error." : "");
	return 0;
}
