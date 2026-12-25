# Our OS/2 Mwave audio driver (one .SYS + one VSD)

Goal: replace IBM's 15-file OS/2 Mwave stack (bloated, flaky, cripples >16 MB)
with our own, for the ThinkPad 755CD/CE/CV/CX. Easy one-step install, PCM **and**
MIDI/wavetable synth, all samples bundled (copyright IBM, takedown notice), like
the Linux package.

## Why one .SYS works
IBM needs 15 modules because that stack also does fax, data modem, V.34, games,
and DOS/WinOS2 virtual drivers, each split out and loaded by a manager. We keep
only audio. One physical device driver (`OWLMW$`) boots the DSP and does PCM +
MIDI itself, replacing MWAVEDD.SYS + MEIO0430.SYS + MWBD0400.SYS + the DSP-loader
and wavetable DLLs. The DSP images and samples ship as data files.

**Data path is I/O ports, not ISA bus-master DMA** (proven by `os2/mwplay.exe` on
hardware). So the >16 MB DMA limit that cripples IBM's driver never applies -
ours works wherever OS/2 loads it. No VMDHA_16M needed.

The one unavoidable extra: MMPM/2 vendor drivers (VSDs) must be a **DLL**, not a
.SYS. So for WarpAmp / system sounds / any MCI app you need `OWLMW$` **+ one small
VSD DLL**. Through our own player, the .SYS alone is enough.

## Build (Open Watcom, cross from Linux) - see `os2/dd/build.sh`
- 16-bit DDK headers in `$WATCOM/h/os21x` (NOT `h/os2`, the PM set - mixing them
  double-defines, because `os21x/os2def.h` has no include guard). Order:
  `-i=$WATCOM/h/os21x -i=$WATCOM/h -bt=os2 -ms`. Include `devdefs.h` exactly once
  per .c; our `mwdd.h` must not re-include it.
- Link: `wlink name owlmwdd.sys sys os2 dll initglobal option protmode stack=0 lib os2`
  + objs + `segment type DATA SHARED PRELOAD` + `_TEXT`/`_INITCODE` PRELOAD IOPL.
- Template: `/opt/watcom/samples/os2/pdd` (devhdr/devreqp/devaux/devsegs reused).

## Status
1. DONE - PCM playback on real 755CX via `os2/mwplay.exe` (DSP boot + CDDAC + vGPC).
2. DONE - single-.SYS skeleton `os2/dd/owlmwdd.sys` builds (valid NE): device `OWLMW$`,
   INIT probes the DSP, IOCtl category 0x90: PROBE/DWRITE/DREAD/RESET/START.
3. NEXT - move the DSP boot (MWOS2780 OS + INIX0430 board init + CDDAC frame
   manager + silent vGPC ring) into the driver; PCM streaming via RP_WRITE / an
   IOCtl, internal ring fed on a timer (DevHlp SetTimer). Test on the 755CX.
4. MIDI/wavetable synth task (STP22S -> INT2244 -> CDDAC) + samples; IOCtl for MIDI.
5. MMPM/2 VSD DLL (`os2me.h`, `mmdrvos2.h`) binding to `OWLMW$` so MCI apps work.
6. APM resume hook: reload the DSP after suspend (same bug the Linux pkg has).
7. Package: one installer - CONFIG.SYS `DEVICE=OWLMWDD.SYS`, VSD registered with
   MMPM/2, DSP images + 569 WAV samples + IBM NOTICE/takedown. Mirror the .deb.

## Interfaces
- Device: `OWLMW$`, char, open/close, level 1.  Name is internal: nothing in OS/2
  opens the audio PDD by name - apps go app -> MMPM/2 -> VSD DLL -> PDD, and only
  the VSD opens the node.  So the name is ours to choose, free of clashes.
- IBM's real PDD node (for reference only; we do NOT emulate it) is `DSPMGR$`
  (MWAVEDD.SYS / MEIO0430.SYS), with internal `MWBIOS0$`, `APM$`.  Matching it
  would only matter if we wanted to drive our .SYS with IBM's MWAVEVSD.DLL, which
  we are not - we ship our own VSD.
- IOCtl category 0x90: 01 PROBE (data=MWDD_PROBEINFO), 02 DWRITE / 03 DREAD
  (parm=MWDD_XFER{base,addr,count}, data=words), 04 RESET (halted), 05 START.
- Reuse the port protocol from `os2/mwhwos2.h` / `mwtools/mwhw.h`.
