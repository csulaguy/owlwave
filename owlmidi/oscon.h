/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* oscon.h - the OS/2 text console for owlmidi: VIO cells out, KBD and MOU in.
 *
 * Every buffer handed to a 16-bit call (Vio/Kbd/Mou, and the driver's IOCtls)
 * lives in one DosAllocMem block. Those start on a 64 KB boundary, so the
 * 16:16 pointer the thunk makes never wraps in the middle of a buffer.
 */
struct low {
	unsigned char cells[MAXH * W * 2];	/* row images for VioWrtCellStr */
	KBDKEYINFO key;
	KBDINFO kinfo;
	MOUEVENTINFO mev;
	NOPTRRECT nrect;
	PTRLOC ploc;
	VIOMODEINFO vmode;
	VIOCURSORINFO vcur;
	USHORT us;
	HMOU hmou;
};
static struct low *lo;
static int con_up, have_mouse, kbd_saved;
static USHORT kbd_oldmask, cur_oldattr;
static unsigned codepage = 437;

enum { K_NONE = 0, K_UP = 1000, K_DOWN, K_LEFT, K_RIGHT, K_PGUP, K_PGDN, K_HOME, K_END, K_INS, K_DEL,
       K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_ESC, K_ENTER, K_BS, K_MOUSE };
enum { MS_PRESS = 1, MS_RELEASE, MS_DRAG, MS_MOVE };
static struct { int x, y, b, kind; } ms;	/* last mouse event; b: 0 left, 1 middle, 2 right */

/* glyph -> cell byte. The half blocks DD/DE are letters in code page 850. */
static unsigned char cell_of(int u)
{
	int i;
	if (u < 0x80) return (unsigned char)(u < 32 ? ' ' : u);
	if (codepage != 437 && (u == U_LH || u == U_RH)) return 0xdb;
	for (i = 0; gmap[i].u; i++) if (gmap[i].u == u) return gmap[i].cp;
	return '?';
}

static void present(void)
{
	int x, y, a, b, hid = 0, px = -1, py = -1;
	if (have_mouse && !MouGetPtrPos(&lo->ploc, lo->hmou)) { px = lo->ploc.col; py = lo->ploc.row; }
	for (y = 0; y < H; y++) {
		unsigned char *row = lo->cells + y * W * 2;
		for (a = 0; a < W; a++) if (force || scr[y][a].c != old[y][a].c || scr[y][a].a != old[y][a].a) break;
		if (a == W) continue;
		for (b = W - 1; b > a; b--) if (force || scr[y][b].c != old[y][b].c || scr[y][b].a != old[y][b].a) break;
		for (x = a; x <= b; x++) {
			row[2 * x] = cell_of(scr[y][x].c);
			row[2 * x + 1] = scr[y][x].a;
			old[y][x] = scr[y][x];
		}
		/* take the pointer off the screen only when we draw under it */
		if (!hid && y == py && px >= a && px <= b) {
			lo->nrect.row = 0; lo->nrect.col = 0;
			lo->nrect.cRow = (USHORT)(H - 1); lo->nrect.cCol = W - 1;
			MouRemovePtr(&lo->nrect, lo->hmou);
			hid = 1;
		}
		VioWrtCellStr((PCH)(row + 2 * a), (USHORT)(2 * (b - a + 1)), (USHORT)y, (USHORT)a, 0);
	}
	if (hid) MouDrawPtr(lo->hmou);
	force = 0;
}

static int kbd_event(void)
{
	static const struct { unsigned char scan; short k; } ext[] = {
		{ 0x48, K_UP }, { 0x50, K_DOWN }, { 0x4b, K_LEFT }, { 0x4d, K_RIGHT }, { 0x49, K_PGUP }, { 0x51, K_PGDN },
		{ 0x47, K_HOME }, { 0x4f, K_END }, { 0x52, K_INS }, { 0x53, K_DEL }, { 0, 0 } };
	int c, s, i;
	lo->key.fbStatus = 0;
	if (KbdCharIn(&lo->key, IO_NOWAIT, 0) || !(lo->key.fbStatus & KBDTRF_FINAL_CHAR_IN)) return K_NONE;
	c = lo->key.chChar; s = lo->key.chScan;
	if (c == 0 || (c == 0xe0 && s)) {
		if (s >= 0x3b && s <= 0x44) return K_F1 + (s - 0x3b);
		for (i = 0; ext[i].scan; i++) if (ext[i].scan == s) return ext[i].k;
		return K_NONE;
	}
	if (c == 13 || c == 10) return K_ENTER;
	if (c == 8) return K_BS;
	if (c == 27) return K_ESC;
	return c;
}

/* MOU reports button levels with every event; turn the changes into press/release */
static int mou_event(void)
{
	static int held;			/* bit 0 left, 1 middle, 2 right */
	int f, now_, chg, i, mx, my;
	if (!have_mouse) return K_NONE;
	lo->us = 0;				/* don't wait */
	lo->mev.time = 0;
	if (MouReadEventQue(&lo->mev, &lo->us, lo->hmou) || !lo->mev.time) return K_NONE;
	f = lo->mev.fs; mx = lo->mev.col; my = lo->mev.row;
	now_ = (f & 0x06 ? 1 : 0) | (f & 0x60 ? 2 : 0) | (f & 0x18 ? 4 : 0);
	chg = now_ ^ held;
	if (!chg && mx == ms.x && my == ms.y) return K_NONE;
	ms.x = mx; ms.y = my;
	held = now_;
	if (chg) {
		for (i = 0; i < 2; i++) if (chg & (1 << i)) break;
		ms.b = i;
		ms.kind = (now_ & (1 << i)) ? MS_PRESS : MS_RELEASE;
	} else {
		ms.b = now_ & 1 ? 0 : now_ & 4 ? 2 : 1;
		ms.kind = now_ ? MS_DRAG : MS_MOVE;
	}
	return K_MOUSE;
}

/* a key or mouse event, waiting at most t ms */
static int getkey(int t)
{
	double t0 = now();
	int k;
	for (;;) {
		if ((k = kbd_event()) != K_NONE) return k;
		if ((k = mou_event()) != K_NONE) return k;
		if ((now() - t0) * 1000 >= t) return K_NONE;
		DosSleep(10);
	}
}

static int con_alloc(void)
{
	return DosAllocMem((PPVOID)&lo, sizeof *lo, PAG_READ | PAG_WRITE | PAG_COMMIT) ? -1 : 0;
}

static int con_on(void)
{
	lo->vmode.cb = sizeof lo->vmode;
	if (VioGetMode(&lo->vmode, 0)) return -1;
	if (lo->vmode.col != W || lo->vmode.row < 24) {
		lo->vmode.cb = 8;		/* up to and including .row */
		lo->vmode.fbType = 1; lo->vmode.color = 4;
		lo->vmode.col = W; lo->vmode.row = 25;
		if (VioSetMode(&lo->vmode, 0)) return -1;
	}
	H = lo->vmode.row > MAXH ? MAXH : lo->vmode.row;
	lo->us = 0;
	if (!VioGetCp(0, &lo->us, 0) && lo->us) codepage = lo->us;
	if (!VioGetCurType(&lo->vcur, 0)) {
		cur_oldattr = lo->vcur.attr;
		lo->vcur.attr = 0xffff;		/* hidden */
		VioSetCurType(&lo->vcur, 0);
	}
	lo->kinfo.cb = sizeof lo->kinfo;
	if (!KbdGetStatus(&lo->kinfo, 0)) {	/* binary: Ctrl-C and Ctrl-S arrive as keys */
		kbd_oldmask = lo->kinfo.fsMask; kbd_saved = 1;
		lo->kinfo.fsMask = (USHORT)((kbd_oldmask & ~(KEYBOARD_ECHO_ON | KEYBOARD_ASCII_MODE))
			| KEYBOARD_ECHO_OFF | KEYBOARD_BINARY_MODE);
		KbdSetStatus(&lo->kinfo, 0);
	}
	if (!MouOpen(0, &lo->hmou)) { have_mouse = 1; MouDrawPtr(lo->hmou); }
	con_up = force = 1;
	return 0;
}

static void con_off(void)
{
	if (!con_up) return;
	con_up = 0;
	if (have_mouse) { MouClose(lo->hmou); have_mouse = 0; }
	lo->cells[0] = ' '; lo->cells[1] = 0x07;
	VioScrollUp(0, 0, 0xffff, 0xffff, 0xffff, (PBYTE)lo->cells, 0);
	VioSetCurPos(0, 0, 0);
	if (!VioGetCurType(&lo->vcur, 0)) { lo->vcur.attr = cur_oldattr; VioSetCurType(&lo->vcur, 0); }
	if (kbd_saved) { lo->kinfo.cb = sizeof lo->kinfo; lo->kinfo.fsMask = kbd_oldmask; KbdSetStatus(&lo->kinfo, 0); }
}
