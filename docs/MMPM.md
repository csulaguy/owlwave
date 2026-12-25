# MMPM/2 audio VSD (owlvsd.dll) — plan

Goal: make ordinary OS/2 multimedia — system sounds, the media player, WarpAmp,
any MCI/`DosMCI` app, and video audio — come out of our driver. Today those are
silent because nothing bridges MMPM/2 to `OWLMW$`; our test tools (`owlplay`,
`owlsyn`) talk to the driver directly and bypass MMPM/2 entirely.

## What a Mwave audio VSD is (established from IBM's own)

IBM's `MWAVEVSD.DLL` (in `ibm/os2/aud/f/DLL/`) is a **32-bit LX DLL that exports
exactly one entry point: `VSDEntry @1`.** That is the OS/2 audio-VSD (Virtual
Stream Device) convention: the MMPM/2 **Sync/Stream Manager (SSM)** and the audio
stream handler load the VSD and drive it entirely through `VSDEntry(function,
pParm1, pParm2)`, dispatching on a VSD function code. The VSD is the physical
layer under the generic audio MCD; it owns the hardware.

- The VSD plugs into the SSM: `ssm.h` defines `VSD_DCB` (the VSD device control
  block) and `DCB_AUDIOSH` (the audio stream-handler DCB). Our DLL includes
  `ssm.h` / `os2me.h` / `mmdrvos2.h` (all present in `/opt/watcom/h/os2`).
- IBM's VSD also carries General MIDI (`VSDGMPower`/`VSDGMRAD` strings), so the
  same DLL can eventually route MIDI to SYN22K — but PCM first.

## The one real blocker: the VSD function-code spec

`VSDEntry`'s function codes and their parameter structs (`VSD_OPEN`, `VSD_CLOSE`,
`VSD_SETUP`, `VSD_START`/`STOP`/`PAUSE`, `VSD_WRITE`, `VSD_STATUS`,
`VSD_CONTROL` …) are **not** in the Watcom headers — only `VSD_DCB` is. They live
in the IBM **Multimedia Device Driver Reference** (the MMDDK `AUDIOVSD` spec).
Two ways to get them, both real work:
1. **Find the IBM MMDDK** "OS/2 Multimedia Device Driver Reference" (the audio
   VSD/PDD toolkit). Then it's a straight implementation.
2. **Reverse IBM's `VSDEntry`** — disassemble `MWAVEVSD.DLL` (LX, i386) to
   recover the function-code switch and the parm structs. Concrete, slower.

Until one of those is in hand, the DLL skeleton (export table, DLL init, a stub
`VSDEntry` logging each call) and the `OWLMW$` streaming back-end can be built
and unit-checked, but the real dispatch can't be finished.

## Architecture (once the codes are known)

```
MMPM/2 MCI app ─ DosMCI ─► audio MCD ─ SSM ─► owlvsd.dll:VSDEntry ─ DosDevIOCtl ─► OWLMW$
```

- `VSDEntry(VSD_WRITE,…)` hands us a PCM buffer; we stream it to `OWLMW$` with the
  same ioctl path `owlplay` already proves (so the hard DSP side is done).
- `VSD_SETUP` carries the PCM format (rate/bits/channels) → our driver already
  does 44.1k/16/stereo; map other formats or let the MCD convert.
- Volume (`VSD_CONTROL` set-volume) → `MWDD_VOLUME` ioctl (already in the driver).
- Status/position → from bytes streamed.

## Registration

IBM installs via MINSTALL `.SCR` scripts (`ibm/os2/aud/f/CONTROL.SCR`,
`MWVSFILS.SCR`, `VSD.RSP`): the DLL goes to `\MMOS2\DLL\MWAVEVSD.DLL` and an audio
adapter group is registered in `MMPM2.INI`. For us, the quickest route on a box
that already has MMPM/2 up is to **register our DLL as the audio VSD** (install a
new amp-mixer device, or substitute our DLL under a registered VSD name) rather
than run the full IBM installer. Details TBD with the registration spec.

## Milestones

1. DLL skeleton: LX 32-bit, export `VSDEntry @1`, DLL init/term, stub dispatch
   that logs function codes (prove MMPM/2 loads and calls us).
2. Get the VSD function-code spec (MMDDK or reverse IBM's VSDEntry).
3. PCM playback path: `VSD_SETUP`/`START`/`WRITE`/`STOP` → stream to `OWLMW$`;
   volume via `MWDD_VOLUME`. Make a `.WAV` play through the media player.
4. System sounds + video audio (same path, driven by the MCD).
5. (Later) MIDI via the VSD → SYN22K, reusing the owlsyn/owlmidi engine.

## Build

32-bit: `wcc386 -bt=os2 -bd` + `wlink ... system os2v2_dll export VSDEntry.1`.
Headers: `/opt/watcom/h/os2/{os2me.h,mmdrvos2.h,ssm.h,mmioos2.h}`.
Reference DLL: `ibm/os2/aud/f/DLL/MWAVEVSD.DLL` (IBM, LX, exports `VSDEntry @1`).
