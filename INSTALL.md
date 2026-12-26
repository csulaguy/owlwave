<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Copyright (C) 2026 Paul Khoury -->

# Installing OwlMwave (OS/2 Warp 3+)

OwlMwave replaces IBM's 15-file OS/2 Mwave stack with our own audio driver for
the ThinkPad 755CD/CE/CV/CX Mwave DSP. There are two pieces:

| File | Goes to | Does |
|------|---------|------|
| `OWLMWDD.SYS` | `C:\OWLWAVE\` | the driver (`OWLMW$`): boots the DSP, PCM out |
| `OWLMW.IMG`   | `C:\OWLWAVE\` | DSP firmware image the driver loads at boot |
| `OWLPLAY.EXE` | `C:\OWLWAVE\` | command-line WAV player (talks to `OWLMW$`) |
| `TEST.WAV`    | `C:\OWLWAVE\` | a short test tone |
| `OWLMWVSD.DLL`| `C:\MMOS2\DLL\` | MMPM/2 VSD: system sounds, Sound Recorder, any MCI app |
| `SAMPLES\*.WAV`| `C:\OWLWAVE\SAMPLES\` | IBM's 569 MIDI instrument samples, for `owlmidi`/`owlmseq` |

> **One honest caveat.** The audio path is entirely ours — but we still keep
> **one** IBM file loaded: `MWBD0400.SYS` (the board-enable). It powers the
> DSP's I/O window at `0x4E30`; without it the control register reads `0xFFFF`
> (chip dark). Everything else IBM is disabled. Folding the board-enable into
> `OWLMWDD.SYS` so `C:\MWAVEOS2\` can go away entirely is a planned next step,
> not done yet. So: **ours for audio, one IBM shim for power-on.**

---

## Quick install

Copy the whole `deploy\` directory onto the ThinkPad (any temp spot), then from
an OS/2 command line:

```
CD <wherever you copied it>
INSTALL
```

`INSTALL.CMD` is a REXX script. It:

1. Backs up `C:\CONFIG.SYS` to `C:\CONFIG.OWL` (once — never clobbers an existing backup).
2. Comments out the IBM Mwave audio lines (prefix `REM [OwlMwave]`):
   `MWAVEDD.SYS`, `MEIO0430.SYS`, `MWAVEVDD.SYS`, `MWAGWVDD.SYS`, `MWIOVDD.SYS`,
   `MWSTART.EXE` (RUN=), `MIDIDMON.EXE` (RUN=), `QRYMMCD.EXE` (RUN=).
3. **Leaves `MWBD0400.SYS` alone** (we need it — see caveat above).
4. Adds `DEVICE=C:\OWLWAVE\OWLMWDD.SYS`.
5. Copies the files into place.

It is **idempotent** — safe to run again; it won't double-comment or add a
second `DEVICE=` line. It only writes `CONFIG.SYS` and the files it copies.

Then **reboot**. On a clean start you'll see the driver's banner ending in
`--> OwlMwave DSP is up: PCM output ready on OWLMW$.` Test it:

```
C:
CD \OWLWAVE
OWLPLAY TEST.WAV
```

To back out: `INSTALL /U` (restores `CONFIG.OWL`), then reboot.

---

## System sounds (the VSD)

`OWLPLAY`, `OWLMIDI` and the synth talk to `OWLMW$` **directly** and don't need
the VSD. The VSD is only for apps that go through OS/2's multimedia layer
(MMPM/2): WPS system sounds, the Sound Recorder, WarpAmp, etc. Those route
MCI → MDM → the mixer → **our VSD** → `OWLMW$`.

`INSTALL.CMD` copies `OWLMWVSD.DLL` to `C:\MMOS2\DLL\` if it's present, but it
does **not** register it in `MMPM2.INI` — that registration is still manual /
box-specific. To make MMPM/2 use our VSD, the three `VSDDRIVER=` entries for the
Mwave audio device in `C:\MMOS2\MMPM2.INI` must name our DLL (8-char base name,
no extension), and the DLL's internal module name must match the filename.

On the working 755CX this is already done (the live DLL is registered as the
`VSDDRIVER` for the amp-mixer, waveaudio, and sequencer device entries). If you
move that **drive** to another machine, `MMPM2.INI` travels with it and system
sounds keep working — no re-registration. A from-scratch MMPM/2 registration
(fresh `\MMOS2`) is not scripted yet.

---

## Moving the drive between ThinkPads

The whole install lives on the one boot drive:

- `C:\CONFIG.SYS` (the edits)
- `C:\OWLWAVE\` (driver, firmware, players)
- `C:\MMOS2\DLL\OWLMWVSD.DLL` + `C:\MMOS2\MMPM2.INI` (the VSD + its registration)
- `C:\MWAVEOS2\BIN\MWBD0400.SYS` (the IBM board-enable we keep)

So if both machines are **755CX** (same Mwave board, same `0x4E30` window, same
`BUS=1150000`), pulling the drive and dropping it in the other one Just Works —
nothing to reinstall. That's the point: the config is on the disk, not in the
machine.

If the other ThinkPad is a **different** 755 variant (CD/CE/CV) or a different
Mwave board revision, revisit two things before trusting it: the
`MWBD0400.SYS BUS=` value and whether the DSP microcode in `OWLMW.IMG` matches
that board. On identical hardware, neither changes.

---

## Doing it by hand (no script)

If you'd rather edit `CONFIG.SYS` yourself, put `REM ` in front of every IBM
Mwave `DEVICE=`/`RUN=` line **except** `MWBD0400.SYS`, and add one line:

```
DEVICE=C:\OWLWAVE\OWLMWDD.SYS
```

Keep this one as-is (do **not** comment it out):

```
DEVICE=C:\MWAVEOS2\BIN\MWBD0400.SYS BUS=1150000
```

Back up first: `COPY C:\CONFIG.SYS C:\CONFIG.OWL`.

---

## Troubleshooting

- **`cannot open OWLMW$ - is OWLMWDD.SYS loaded?`** — the `DEVICE=` line is
  missing or the driver failed INIT. Check the boot banner.
- **Banner shows `control register = 0xffff`** — the DSP I/O window isn't
  powered. `MWBD0400.SYS` is probably commented out or missing. Un-comment it.
- **`OWLPLAY` works but system sounds are silent** — the VSD isn't registered
  (or names the wrong DLL) in `MMPM2.INI`. See "System sounds" above.
- **Back out completely** — `INSTALL /U` then reboot, or restore `CONFIG.OWL`.

See `NOTICE.md` for the firmware/microcode copyright notice.
