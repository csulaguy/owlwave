<p align="center"><img src="art/owlwave-banner.png" alt="OwlWave" width="800"></p>

# OwlWave

A single-file **OS/2** audio driver for the **IBM Mwave DSP** in the ThinkPad 755CD/CE/CV/CX.
One `.SYS` boots the DSP and plays PCM — replacing IBM's entire 15-module Mwave stack.

IBM's OS/2 Mwave stack is big (fax + data modem + V.34 + games + DOS/WinOS2 virtual drivers,
all to get a beep out), installs badly, and is flaky: dead silent on one 755CX, fine on another
with the same Warp drive — while Linux plays on both, so the hardware is fine. The cause is an
allocation bug: IBM feeds the DSP by ISA DMA but lets the buffer land wherever OS/2 puts it, and
above 16&nbsp;MB it's unreachable by ISA DMA. OwlWave keeps only the audio, and streams the DSP's
ring over port I/O, so there's no >16&nbsp;MB buffer to get wrong.

## What it does

- **PCM playback** — boots the Mwave DSP and streams 16-bit stereo PCM through the on-DSP
  CDDAC ring. Tested with tones and real recorded speech on a 755CX.
- **Hardware volume** — a Q15 gain on the DSP's output (`MUTEVGPC`), no software scaling.
- **Clean stop / instant restart** — stop unlinks the playback task and leaves the DSP booted,
  so the next play starts instantly instead of re-booting the DSP.
- **Lazy DSP boot** — the board isn't powered at driver-init time (IBM's board driver enables it
  late in boot), so OwlWave stages the firmware at init and boots the DSP on first open of `OWLMW$`.
- **One file** — `OWLMWDD.SYS` is the whole audio driver. The only IBM module still needed is the
  board-power driver `MWBD0400.SYS`.

**Planned:** DSP-native wavetable MIDI (IBM's SYN22K synth, ported from the Linux side — see the
port plan in [`docs/MIDI.md`](docs/MIDI.md)), an MMPM/2 VSD so system sounds and MCI apps route
through it, APM suspend/resume reload, and **OwlAmp**, a skinned MP3 player (libmad) that reads
Winamp 2.x classic skins.

## Status

**Works on real hardware** — ThinkPad 755CX under OS/2 Warp. Clean PCM playback (tones and
real recorded speech), working volume, clean stop + instant restart, boots unattended.
APM suspend/resume reload is in progress (dead-DSP detection works; the codec re-init on reload
is being finished). MIDI files play on the DSP's wavetable synth with [`owlmidi`](owlmidi/README.md)
(IBM's instrument samples are not included). The MMPM/2 VSD is next.

## Build

Cross-built from Linux with [Open Watcom](http://openwatcom.org/) (16-bit, OS/2 target):

```sh
dd/build.sh      # -> dd/out/owlmwdd.sys   (the driver)
./build.sh       # -> out/owlplay.exe      (a thin WAV player over OWLMW$)
```

The driver uses only the `h/os21x` DDK headers and avoids the C runtime and 32-bit mul/div
(no `__U4M`/`__U4D`) to stay inside the small-model DGROUP. See [`docs/OS2DRV.md`](docs/OS2DRV.md)
for the design and [`docs/DSPINIT.md`](docs/DSPINIT.md) for the DSP boot/mixer details.

## Install (on the 755)

1. Copy `OWLMWDD.SYS`, the DSP image `OWLMW.IMG`, and `OWLPLAY.EXE` to `C:\OWLWAVE\`.
2. In `CONFIG.SYS`, keep only IBM's board-power line and add OwlWave:
   ```
   DEVICE=C:\MWAVEOS2\BIN\MWBD0400.SYS BUS=1150000
   DEVICE=C:\OWLWAVE\OWLMWDD.SYS
   ```
   REM-out every other IBM Mwave `DEVICE=`/`RUN=` line (`MWAVEDD`, `MWIOVDD`, `MWAGWVDD`,
   `MEIO0430`, `MWSTART`, …) — `MWAVEDD` in particular stops boot with an Enter prompt.
3. Reboot, then `OWLPLAY C:\OWLWAVE\VOICE.WAV`.

A ready-to-use install floppy is in [`deploy/owlwave.img`](deploy/owlwave.img).

## Layout

| Path | What |
|---|---|
| `dd/` | the driver: `header.c` (device header `OWLMW$`), `strategy.c` (dispatch + DSP port protocol), `stratini.c` (init), `owlboot.c` (DSP boot/stop/start), `owlpcm.c` (ring streaming), `build.sh` |
| `owlplay.c`, `build.sh` | a thin user-mode WAV player that streams to `OWLMW$` |
| [`owlmidi/`](owlmidi/README.md) | **owlmidi**, the included MIDI player: tracker-style text-mode screen and mixer; works on a 755CX |
| `mwplay.c`, `mwio.*` | the earlier user-mode PIO player (IOPL ports, no driver) — how the DSP protocol was proven |
| `deploy/` | ready-built `OWLMWDD.SYS`, `OWLPLAY.EXE`, the DSP image, and an install floppy |
| `owlamp/` | OwlAmp work-in-progress (libmad) |
| `docs/` | design (`OS2DRV.md`) and DSP init/mixer notes (`DSPINIT.md`) |

## Related

Part of the **Owl** family of ThinkPad 755 drivers:

<ul>
  <li>🐧 <a href="https://github.com/csulaguy/tp755cx-mwave-linux"><b>tp755cx-mwave-linux</b></a> — the Linux side: the same Mwave DSP driven under Linux (OSS <code>/dev/dsp</code>, <code>/dev/sequencer</code> wavetable MIDI, the <code>mwtrk</code> tracker), and where the DSP code/firmware was reverse-engineered.</li>
  <li>📡 <a href="https://github.com/csulaguy/airowl"><b>AIROWL</b></a> — an NDIS 2.0.1 OS/2 driver for the Cisco Aironet 340/350 PC Card on the same machine.</li>
</ul>

## IBM material

This repository includes IBM's Mwave DSP microcode (the `OWLMW.IMG` image and the `owlfw.c`
array built from it) so the hardware can actually run. **It is the property of IBM, not of this
project's author, and is not covered by this project's license.** Details and a takedown contact:
[`NOTICE.md`](NOTICE.md).

## License

OwlWave's own code and documentation: Copyright © 2026 csulaguy, licensed under the
**GNU General Public License, version 2** ([`LICENSE`](LICENSE)). Each source file carries an
`SPDX-License-Identifier: GPL-2.0-only` line. The IBM material in `NOTICE.md` is **not** covered
by this license.
