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
- **MMPM/2 audio** — a ring-3 VSD (`OWLMWVSn.DLL`) plugs the driver into OS/2's multimedia stack,
  so ordinary MCI apps play through it: WAVs play (and stop cleanly) in the **Multimedia Player**,
  and any app that opens "Digital Audio" works. Handles any PCM format (resamples to the DSP's
  native 44.1 kHz/16-bit/stereo), so 11 kHz/8-bit/mono system-sound WAVs play too.
- **MIDI, two ways** — [`owlmidi`](owlmidi/README.md) drives IBM's **SYN22K** wavetable synth on
  the DSP directly; [`owlmseq`](owlmidi/README.md) renders the same instrument samples **on the
  CPU** and streams the result as PCM through the normal audio path, so MIDI coexists with system
  sounds and needs no DSP image swap. (The IBM instrument samples **are** bundled — see `NOTICE.md`
  for their IBM copyright.)

**WPS system sounds work** — folder-open, errors, startup and the rest play through the VSD.
The audio stack is complete. Still on the roadmap (the stack is fully usable without them):
APM suspend/resume DSP reload, and **OwlAmp**, a skinned MP3 player (libmad) that reads
Winamp 2.x classic skins.

## Status

**The audio stack is complete and works on real hardware** — tested on a ThinkPad 755CX under
OS/2 Warp 4.52. Nothing here is fixpack-dependent: the PDD model, the MMPM/2 VSD interface, and
the 16-bit DevHlp calls it uses all shipped in **Warp 3**, so it's expected to run on Warp 3 and
up unchanged.

- **PCM playback** — clean, with working volume, clean stop + instant restart; boots unattended.
  No ring thrash before or after a clip. ✅
- **MMPM/2 audio (the VSD)** — WAVs play and stop cleanly in the OS/2 Multimedia Player and any
  other MCI app; any PCM format is resampled to the DSP's native rate. ✅
- **WPS system sounds** — folder-open, errors, startup and the rest play through the VSD. ✅
- **MIDI** — `owlmidi` (DSP SYN22K synth) and `owlmseq` (CPU software synth → PCM) both play MIDI
  files on the 755CX. ✅

Still on the roadmap, and not needed for the stack to work: **APM suspend/resume** DSP reload
(dead-DSP detection works; the codec re-init on in-place reload is being finished), and
**OwlAmp**, the skinned MP3 player.

IBM's instrument samples (needed for MIDI) are bundled in `deploy/SAMPLES/` — they're IBM's
property, included with attribution so one download is a complete install; see
[`NOTICE.md`](NOTICE.md).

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

The easy path: copy `deploy/` to the ThinkPad and run **`INSTALL`** (`deploy/INSTALL.CMD`, a REXX
script) — it backs up `CONFIG.SYS`, REM-outs IBM's Mwave audio lines, keeps the board-power driver,
adds OwlWave, and copies the files. `INSTALL /U` undoes it. See [`INSTALL.md`](INSTALL.md) for the
full walkthrough (and the VSD/`MMPM2.INI` step for system sounds). To do it by hand instead:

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

### MMPM/2 audio (play through the Multimedia Player, system sounds, MIDI)

To route OS/2's multimedia stack through OwlWave, install the VSD alongside the driver:

1. Copy the VSD DLL to `C:\MMOS2\DLL\` (8-char name, e.g. `OWLMWVSR.DLL`).
2. In `C:\MMOS2\MMPM2.INI`, point the **Waveaudio** and **Ampmix** devices' `VSDDRIVER=` at that
   name. (OS/2 pins the INI and the DLL, so this is a cold-boot change.)
3. Cold-boot. WAVs now play in the Multimedia Player; MIDI plays with
   [`owlmseq`](owlmidi/README.md) (software synth, coexists with PCM) or
   [`owlmidi`](owlmidi/README.md) (DSP synth).

The release bundle ships the DLL and the exact INI lines so you don't hand-edit the binary INI;
competent hands can of course just drop the files in and edit `CONFIG.SYS`/`MMPM2.INI` directly.

## Download

**One file:** [`releases/OWLWAVE.EXE`](https://github.com/csulaguy/owlwave/raw/main/releases/OWLWAVE.EXE)
— a self-extracting installer (OS/2) carrying the whole stack: driver, VSD, players, DSP images,
`INSTALL.CMD`, and IBM's 569 samples. On the ThinkPad: run `OWLWAVE.EXE`, then `INSTALL`, then
reboot. *(v0.1 pre-release — built and archive-verified; not yet run on real hardware.)*

Prebuilt binaries live in [`deploy/`](deploy/): the driver (`OWLMWDD.SYS`), the VSD DLL
(`OWLMWVSD.DLL`), the players (`OWLPLAY.EXE`, `OWLMIDI.EXE`, `OWLMSEQ.EXE`), the DSP image, IBM's
569 instrument samples in `deploy/SAMPLES/`, and a bootable install floppy (`owlwave.img`).
`deploy/INSTALL.CMD` does the whole install (see [`INSTALL.md`](INSTALL.md)). The MIDI samples are
IBM's property, included with attribution (see `NOTICE.md`), so **one download is a complete
install** — no hunting down IBM's drivers first.

## Layout

| Path | What |
|---|---|
| `dd/` | the driver: `header.c` (device header `OWLMW$`), `strategy.c` (dispatch + DSP port protocol), `stratini.c` (init), `owlboot.c` (DSP boot/stop/start), `owlpcm.c` (ring streaming), `build.sh` |
| `owlvsd/` | the **MMPM/2 VSD** (`owlvsd.c` → `OWLMWVSn.DLL`): bridges MCI/MMPM audio to `OWLMW$`, resamples any PCM format; `tools/` has REXX sound-scheme helpers |
| `owlplay.c`, `build.sh` | a thin user-mode WAV player that streams to `OWLMW$` |
| [`owlmidi/`](owlmidi/README.md) | **owlmidi** (DSP SYN22K wavetable synth) and **owlmseq** (`owlsoft.h`: CPU software synth → PCM through the sound path) — two MIDI players; both work on a 755CX |
| `mwplay.c`, `mwio.*` | the earlier user-mode PIO player (IOPL ports, no driver) — how the DSP protocol was proven |
| `deploy/` | ready-built binaries (`OWLMWDD.SYS`, the VSD DLL, players, DSP image) and an install floppy |
| `owlamp/` | OwlAmp work-in-progress (libmad) |
| [`remd/`](remd/README.md) | **test tool, not part of the driver** — a tiny OS/2 remote-command + FTP server for pushing/pulling files to the test ThinkPad while iterating. **Zero security, on purpose** (see its README); isolated lab LAN only, never in a shipping install |
| `docs/` | design (`OS2DRV.md`), DSP init/mixer notes (`DSPINIT.md`), the MMPM/VSD story (`MMPM.md`), MIDI port plan (`MIDI.md`) |

## Beyond Mwave: porting other sound hardware to OS/2

Could this help bring **Windows-only PC Card sound devices** to OS/2? Partly — and the reusable
part is the larger part.

What is **Mwave-specific** and does not transfer: the DSP firmware boot, the CDDAC ring, the
SYN22K wavetable engine, and the port protocol at `0x4E30`. Any other card has its own hardware,
so that layer is new work — the equivalent of our DSP reverse-engineering (done from the card's
Windows driver or a datasheet).

What **does** transfer is the whole OS/2-integration half, which is most of the effort once the
hardware itself is understood:

- **The VSD** (`owlvsd/`) is a generic bridge from OS/2's multimedia stack (MCI → MDM → mixer) to
  a device node. Point its backend at a different driver and you inherit the Multimedia Player,
  **system sounds** (including the resource-arbitration handling that was the system-sounds fix),
  and the any-format PCM resampler for free.
- **The PDD skeleton** — device header, IOCtl dispatch, INIT-time setup, and the sub-16&nbsp;MB
  contiguous DMA buffer via the 16-bit `AllocPhys` DevHlp — is a ready template for any
  bus-mastering card (ISA and PCMCIA buffers both land under 16&nbsp;MB this way).
- **PC Card plumbing already exists**: OS/2's PCMCIA Card Services handle socket and resource
  setup, and we've driven them before for the Cisco Aironet in
  [AIROWL](https://github.com/csulaguy/airowl).
- **The install + remote-test machinery** (the `CONFIG.SYS` surgery in `deploy/INSTALL.CMD`, the
  `MMPM2.INI` VSD registration, the `remd`/`rem.py` harness) is card-agnostic.

So OwlWave doubles as a **worked example of a complete, modern OS/2 audio driver**: for a new
card, the hard remaining work is reverse-engineering *that card's* registers — the OS/2 side is a
template to lift.

## Related

Part of the **Owl** family of ThinkPad 755 drivers:

<ul>
  <li>🐧 <a href="https://github.com/csulaguy/tp755cx-mwave-linux"><b>tp755cx-mwave-linux</b></a> — the Linux side: the same Mwave DSP driven under Linux (OSS <code>/dev/dsp</code>, <code>/dev/sequencer</code> wavetable MIDI, the <code>mwtrk</code> tracker), and where the DSP code/firmware was reverse-engineered.</li>
  <li>📡 <a href="https://github.com/csulaguy/airowl"><b>AIROWL</b></a> — an NDIS 2.0.1 OS/2 driver for the Cisco Aironet 340/350 PC Card on the same machine.</li>
</ul>

## IBM material

This repository includes IBM's Mwave DSP microcode (the `OWLMW.IMG`/`SYNI.IMG` images and the
`owlfw.c` array built from them) and IBM's 569 wavetable instrument samples (`deploy/SAMPLES/`) so
the hardware can actually run and play MIDI out of the box. **These are the property of IBM, not of
this project's author, and are not covered by this project's license** — they're included
unmodified, with attribution, solely so this abandoned hardware stays usable. Full list and a
takedown contact: [`NOTICE.md`](NOTICE.md).

## License

OwlWave's own code and documentation: Copyright © 2026 csulaguy, licensed under the
**GNU General Public License, version 2** ([`LICENSE`](LICENSE)). Each source file carries an
`SPDX-License-Identifier: GPL-2.0-only` line. The IBM material in `NOTICE.md` is **not** covered
by this license.
