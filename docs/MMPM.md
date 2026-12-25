# MMPM/2 audio VSD (owlvsd.dll) — plan

Goal: make ordinary OS/2 multimedia — system sounds, the media player, WarpAmp,
any MCI/`DosMCI` app, and video audio — come out of our driver. Today those are
silent because nothing bridges MMPM/2 to `OWLMW$`; our test tools (`owlplay`,
`owlsyn`, owlmidi) talk to the driver directly and bypass MMPM/2 entirely.

## What a Mwave audio VSD is

IBM's `MWAVEVSD.DLL` (in `ibm/os2/aud/f/DLL/`) is a 32-bit LX DLL that exports
exactly one entry point, `VSDEntry @1`. The MMPM/2 amp-mixer MCD + Sync/Stream
Manager (SSM) load the VSD and drive it entirely through that one function. The
VSD is the physical layer that owns the hardware. IBM's exports confirm it also
carries General MIDI (`VSDGMPower`/`VSDGMRAD`), so the same DLL can later route
MIDI to SYN22K.

## The VSD interface (recovered from the EDM2 MMPM/2 Device Driver Reference)

Entry point — all traffic goes through:
```c
#define INCL_AUDIO_VSD      /* then include VSDCMDS.H, OS2MIXER.H */
ULONG APIENTRY VSDEntry(HVSD hvsd, ULONG ulFunc, ULONG ulFlags, PVOID pRequest);
```
`hvsd` = instance handle (out of VSD_OPEN); `ulFunc` = command; `ulFlags` =
subcommand/qualifier; `pRequest` = per-command request struct. Returns a
`VSDERR_*` code (VSD-specific codes begin at `VSDERR_BASE`). The caller does
`DosLoadModule` + `DosQueryProcAddr` for "VSDEntry" before any command.

Top-level commands (R = required to implement):
- `VSD_OPEN` (R) — pRequest `VSD_OPEN_PARMS`; for audio its `pDevInfo` points at
  `VSD_AUDIOOPEN_PARMS` (sampling rate, bits, channels, datatype, operation
  VSD_PRODUCE/CONSUME, device id, INI parm string, resource DLL). Must NOT grab
  hardware here.
- `VSD_RESTORE` (R) — actually acquire hardware / load the DSP here.
- `VSD_SAVE` (R) — release hardware. `VSD_CLOSE` (R) — free, invalidate hvsd.
- `VSD_GETDEVCAPS` (R) — `VSD_GETDEVCAPS_PARMS` (DC_* capability array;
  DC_CANSTREAM→VSD_DDCMD, DC_HASVOLUME→VSD_SET/QUERYVOLUME).
- `VSD_RESOURCE` (R) — `VSD_RESOURCE_PARMS`.
- `VSD_QUERY` (R) / `VSD_SET` (R) — ulFlags picks the sub-op:
  SET/QUERY {VOLUME, CONNECTOR, DATATYPE, AUDIOATTRIBUTES, MONITOR,
  MIXCONTROL, MIXCONNECTIONS, MIXLINE}. Volume = `VSD_VOLUME_PARMS`
  (ulVolume 0–100, fMute). PCM format = `VSD_AUDIODATATYPE_PARMS`
  (ulSamplingRate/ulBitsPerSample/ulChannels/ulDataType=DATATYPE_WAVEFORM).
- `VSD_DDCMD` (R) — **the data path** (below). `VSD_ESCAPE`/`VSD_USER` optional.

The streaming data path — `VSD_DDCMD`, ulFlags = a `DDCMD_*` subcode, pRequest a
struct whose first two fields are `DDCMDCOMMON { ulFunction; hStream; }`:
- `DDCMD_REG_STREAM` — `DDCMDREGISTER`: the SSM registers a stream. Carries
  `pSHDEntryPoint` (callback to report completion), `ulStreamOperation`
  (STREAM_OPERATION_CONSUME = playback), `spcbkey`, `ulBufSize`, `ulNumBufs`,
  `ulAddressType` (VIRTUAL/PHYSICAL/LINEAR), `E_DCB dcbAudio`, `hid`. Store
  hStream/hid/pSHDEntryPoint.
- `DDCMD_SETUP` — `DDCMDSETUP` (stream time/flags).
- `DDCMD_WRITE` — `DDCMDREADWRITE`: **a PCM buffer to play** (pBuffer,
  ulBufferSize, pProcessLin ring-3 ptr, fEOS). Arrives on a time-critical SSM
  thread. We stream it to `OWLMW$`, then report completion back by calling
  `pSHDEntryPoint`/`SpiSendMsg` with `SHD_REPORTINT` (ulFlag SHD_WRITE_COMPLETE).
  Return the original pBuffer, never pProcessLin.
- `DDCMD_READ` (record), `DDCMD_CONTROL` (`DDCMDCONTROL.ulCmd` =
  DDCMD_START/STOP/PAUSE/RESUME), `DDCMD_STATUS` (stream time), `DDCMD_DEREG_STREAM`.

Note: there is **no** VSD_WRITE/VSD_STATUS/VSD_START — those map onto
`VSD_DDCMD`+`DDCMD_*`. Volume → `MWDD_VOLUME` ioctl; PCM → the `OWLMW$` stream
path `owlplay` already proves.

## Numeric constants — RESOLVED (IBM OS/2 Toolkit 4.5, public mirror)

The MMPM/2 Toolkit headers Open Watcom omits are public at
**github.com/bitwiseworks/os2tk45** (IBM Developer's Toolkit 4.5). Stashed
locally for the build at `/root/os2tk45/h/` (reference only). Values in hand:

- `vsdcmds.h` — VSDEntry commands: VSD_OPEN=3, VSD_CLOSE=4, VSD_RESOURCE=5,
  VSD_SAVE=7, VSD_RESTORE=8, VSD_GETDEVCAPS=10, VSD_ESCAPE=11, VSD_SET=26,
  VSD_QUERY=27, VSD_DDCMD=31, VSD_STOP=40, VSD_USER=1000; all VSDERR_* (0..36+);
  and the VSD_*_PARMS structs.
- `shdd.h` — DDCMD data path: DDCMD_SETUP=0, READ=1, WRITE=2, STATUS=3,
  CONTROL=4, REG_STREAM=5, DEREG_STREAM=6; DDCMDCONTROL.ulCmd START=1/STOP=2/
  PAUSE=3/RESUME=4; structs DDCMDCOMMON, DDCMDREADWRITE, DDCMDREGISTER,
  DDCMDCONTROL, DDCMDSETUP, DDCMDSTATUS.
- `os2medef.h`, `os2mixer.h`, `spcb.h`, `acb.h`, `dcb.h`, `audio.h` — types,
  mixer, stream/device control blocks.
- `samples/mm/admct/` — a complete working audio **MCD** (audiomcd.c, admcplay.c,
  admcopen.c, DDCMD handling): the reference for how the MCD drives VSDEntry.

Licensing: we do NOT vendor IBM's headers into this public repo. We author our
own minimal `owlvsd` interface header (Paul Khoury copyright) with just the
constants/struct layouts we use, exactly as the driver's `mwdd.h` does, and keep
IBM's headers local as reference. (Fallback never needed: the DLL-reverse of
`MWAVEVSD.DLL` is moot now.)

## Registration (step 2) — mechanism + on-box plan

An audio VSD is bound to an amp-mixer device record in **`\MMOS2\MMPM2.INI`**
(a binary PM profile, edited with `PrfWriteProfileString` / the MMPM install
APIs, not a text editor). IBM's installer (`MINSTALL` reading `CONTROL.SCR` +
`CARDINFO.DLL`) writes that record; the `CARDINFO` RCDATA block carries the VSD
driver name and the `RESOURCEDLL=`/`RCID=` pointer to the datatype/rate table.
IBM's 755 install registered an amp-mixer (`AMPMIX01`?) bound to its Mwave VSD.

Two ways to point MMPM/2 at `owlvsd.dll` — both need the 755 and a round or two
of iterate-and-test, so they are NOT done offline:

1. **Quick repoint (try first).** The box already has a Mwave amp-mixer record in
   MMPM2.INI from IBM's install. Dump that record, find the key naming the VSD
   DLL, and repoint it to `OWLVSD.DLL` with a tiny REXX
   (`SysIni`) or C (`PrfWriteProfileString`). No MINSTALL. Fastest path to a
   first sound; good enough to validate the DLL.
2. **Clean install.** A `CARDINFO.RC`/`CONTROL.SCR` pair declaring an OwlWave
   amp-mixer device (device name, ID, the 44100/16/2 RIFF datatype row, VSD
   driver = owlvsd) run through `MINSTALL`. The shippable one-step installer;
   model on the toolkit `samples/mm` + IBM's `aud/f/CONTROL.SCR`.

**Exact first on-box action (needs box, no reboot):** copy `OWLVSD.DLL` to
`\MMOS2\DLL`, then dump the amp-mixer section of `MMPM2.INI` to read the real
app/key names and current VSD binding:

```rexx
/* list MMPM2.INI apps, then keys of the amp-mixer app */
call RxFuncAdd 'SysLoadFuncs','RexxUtil','SysLoadFuncs'; call SysLoadFuncs
apps = SysIni('C:\MMOS2\MMPM2.INI','ALL:')
/* find the amp-mixer app, enumerate its keys, print the VSD-DLL value */
```

Picking up a new/changed VSD binding generally needs the multimedia subsystem to
restart — i.e. a desktop restart, which the user does (house rule: no remote
reboot). Expect to iterate here: the DC_* devcaps index map and the amp-mixer
app/key names get confirmed from the live INI during this step.

## Module shape (mirrors IBM's audio sample)

`AUDIOIF.C` routes VSDEntry by ulFunc → `VSDOPEN.C` (OPEN), `VSDMAN.C`
(RESTORE/SAVE/CLOSE/RESOURCE), `VSDSET.C`/`VSDQUERY.C` (SET/QUERY sub-ops),
`VSDCAP.C` (GETDEVCAPS), `DDCMD.C` (the DDCMD_* streaming → talks to the PDD),
`VSDINI.C` (vendor INI / resource table). We collapse the PDD chatter into
`OWLMW$` ioctls.

## Milestones

1. DLL skeleton: 32-bit LX, export `VSDEntry @1`, stub that logs ulFunc/ulFlags
   (prove MMPM/2 loads + calls us). Needs only the entry prototype — buildable now.
2. Get the numeric constants (toolkit headers, or reverse IBM's VSDEntry).
3. Playback: VSD_OPEN/RESTORE + VSD_DDCMD{REG_STREAM, SETUP, WRITE, CONTROL,
   DEREG} → stream to `OWLMW$`, report completion via pSHDEntryPoint. Make a
   `.WAV` play in the system media player. Volume via VSD_SETVOLUME→`MWDD_VOLUME`.
4. System sounds + video audio (same path via the amp-mixer MCD).
5. (Later) MIDI via the VSD → SYN22K, reusing the owlsyn/owlmidi engine.

## Build

32-bit: `wcc386 -bt=os2 -bd` + `wlink ... system os2v2_dll export VSDEntry.1`.
Headers: Watcom's `/opt/watcom/h/os2/` for the base/PM/MCI layer; the VSD layer
(`vsdcmds.h`/`shdd.h`/`os2mixer.h`/`spcb.h`) from `/root/os2tk45/h/` for reference
while we write owlvsd's own interface header.
Reference DLL: `ibm/os2/aud/f/DLL/MWAVEVSD.DLL` (IBM, LX, exports `VSDEntry @1`).
Reference MCD: `os2tk45 samples/mm/admct/` (full audio MCD that drives a VSD).

---

# Technical notes: VSD bring-up journey (2026-12-26)

How `owlvsd` went from "MMPM loads us but everything is silent" to a full WAV
playing and stopping cleanly through `OWLMW$`. Written so the next person (or the
next card — see "Porting" below) doesn't have to re-derive any of it. Everything
here was diagnosed from the VSD's own `C:\OWLWAVE\OWLVSD.LOG` trace (every
`VSDEntry` call logs `ulFunc`/`ulFlags`, every DDCMD logs its sub-op) cross-checked
against the EDM2 MMPM/2 Device Driver Reference and `shdd.h`.

## The full playback chain (what actually happens on `play`)

```
MCI app -> MDM -> AUDIOMCD/AMPMXMCD -> owlvsd (VSDEntry) -> SSM -> OWLMW$ -> DSP
```

1. `open "x.wav" ... shareable` -> rc=0. A *shareable* MCI open is **inactive**
   until acquired; `play` on it returns 70570 "Instance inactive." This is NOT a
   PM-focus problem — a foreground app with focus still fails.
2. `MCI_ACQUIREDEVICE` (message 23, flag `MCI_ACQUIRE_QUEUE` 0x400) -> rc=0.
   This is what makes the instance active. `owlmcipm.exe` does it explicitly; most
   apps let MDM do it on the active instance.
3. VSD sees `VSD_RESTORE` (become active), then `VSD_SET`/SETDATATYPE negotiating
   44100/16/2, then the `VSD_DDCMD` stream sequence, then `VSD_CLOSE`.

## Wall 1 — `ERROR_INVALID_SPCBKEY` (71047) at play

The MCD builds the SSM stream protocol key (`SPCBKEY {ulDataType, ulDataSubType,
ulIntKey}`) from the datatype fields the VSD returns. We stored rate/bits/chan but
left `ulDataSubType` = 0, so the key never matched a registered protocol.

Fix: on **both** `VSD_SETDATATYPE` and `VSD_QUERYDATATYPE` output (an amp-mixer,
DEVICETYPE 9, must implement both), fill `ulDataSubType` = `WAVE_FORMAT_*` plus
`ulBlockAlignment` and `ulAverageBytesPerSec`. `wave_subtype(rate,bits,chan)` maps
to the os2medef.h tiers (e.g. 44.1k/16/2 = `WAVE_FORMAT_4S16` = 0x0c). Setting it
only at `VSD_OPEN` is not enough — the MCD uses the SETDATATYPE-returned values.

## Wall 2 — stream registers, then stops with no `DDCMD_WRITE`

After Wall 1 the trace reached `DDCMD_REG_STREAM` -> `DDCMD_SETUP` -> `DDCMD_CONTROL
cmd 2` (= `DDCMD_STOP`) -> `DDCMD_DEREG_STREAM`. No `DDCMD_START`, no data: the
stream was being torn down before the pump ran.

Cause: `DDCMD_REG_STREAM` (`DDCMDREGISTER`) has PDD **output** fields the stream
handler needs to build its SPCB buffer pool and pace the pump. We returned them 0:
- `ulBytesPerUnit` / `mmtimePerUnit` (REQUIRED): the data rate. We now return
  `rate*frame` bytes per **3000** MMTIME units (MMTIME is 1/3000 s, so 3000 = 1 s).
  0/0 = undefined geometry -> stream stopped before any WRITE.
- `ulBufSize` / `ulNumBufs` (optional, but 0/0 can starve the pool): 8192 x 4.
- `ulAddressType` = `ADDRESS_TYPE_LINEAR` (we're a 32-bit ring-3 consumer; use
  `w->pProcessLin` for a flat pointer `DosWrite` can take).

With geometry filled, the trace became `REG -> SETUP -> STOP -> WRITE(0x89d0) ->
START -> DEREG` and `play` returned rc=0. `TEST.WAV` is 35324 bytes; minus the
44-byte header = 35280 = 0x89d0 = the single WRITE: **the whole file reached the
DSP in one buffer.** (A longer file simply yields more WRITEs, paced by the
WRITE-complete report we send back via `SpiSendMsg(SHC_REPORT_INT)`.)

## Wall 3 — audio plays but the DSP loops forever (stuck tone)

PCM played, but the CDDAC ring free-ran and looped the tail endlessly. The stop
path was issuing `MWDD_RESET` at `dev_close` — yet the DSP never halted.

Cause (subtle, cost us several reboots): `OWLMW$` (dd/strategy.c) overwrites its
internal `mw_base` with `x.base` on **every non-DMA ioctl**. `dev_close` and
`dev_volume` sent `x.base = 0`, so `MWDD_RESET` set `mw_base = 0` and
`hw_reset_halted()` drove port **0x0000** instead of 0x4e30 — the reset (and the
`RP_CLOSE` `owl_dsp_stop()` that followed, now also running with `mw_base=0`) missed
the hardware completely. PCM itself was fine because it flows through `RP_WRITE`,
which never touches `mw_base`.

Fix: pass the real base (`MWDD_IOBASE` 0x4e30, `OWLMWDD.SYS`'s own default for this
board) in both ioctls. Proper driver-side follow-up: treat `x.base == 0` as "keep
current" instead of clobbering, so no client can nuke the base.

## Wall 4 — reset now hits the hardware, but it's the *wrong* reset

With the base fixed the stuck loop turned into a sustained screaming tone — the
reset was finally reaching 0x4e30, but `MWDD_RESET` is the **hard image-swap reset**
(`hw_reset_halted`) meant for owlsyn/owlmidi taking the DSP to load their own image.
Two problems: it leaves the analog codec toning, and it sets
`owl_bootrc = OWLB_NOSTART`, which makes the very next `RP_CLOSE` **skip**
`owl_dsp_stop()` — `strategy.c` guards the clean stop on `owl_bootrc == OWLB_OK`.
So we were disabling the exact clean-stop that was about to run.

Fix: `dev_close` sends no ioctl — it just `DosClose`s the handle. `OWLMW$` stops
output cleanly on `RP_CLOSE` via `owl_dsp_stop()`: zero the ring, stop taking PCM,
unlink the CDDAC000 playback task so the DAC goes silent, DSP stays booted for an
instant restart. Since no base-0 ioctl is ever sent, `mw_base` stays 0x4e30 and the
close path drives the real hardware.

**Result: `TEST.WAV` plays through MMPM/2 and stops clean — no loop, no tone.** The
full MCI -> MDM -> MCD -> owlvsd -> SSM -> OWLMW$ -> DSP path works end to end.

## Operational lessons (the expensive ones)

- **Warm reboots hang this 755CX when the Mwave DSP has been touched.**
  `setboot /b` does not reset the DSP and can wedge the box mid-boot. Cold
  power-cycle only, and it's the only thing that clears a stuck tone.
- **VSDs must build `-s` (no stack-overflow checks).** A VSD runs on the MDM/SSM
  thread; the `__CHK` prologue misjudges that stack and faults (SYS3175 in the VSD,
  or in DOSCALL1 when driven from a bad context). Verify `grep -c __CHK out/*.map`
  is 0.
- **A loaded VSD DLL can't be overwritten.** Each iteration ships a new 8-char name
  (`OWLMWVSD`, `...VS2`..`VS9`, `VSA`, `VSB`, `VSC`) and byte-patches the three
  `VSDDRIVER=` values in a fetched copy of `C:\MMOS2\MMPM2.INI` (same length, so a
  raw `put` works where SysIni can't open the locked live INI), then reboots. The
  name must stay exactly 8 chars for the same-length patch — `OWLMWVS10` (9) would
  break it, hence the jump to `VSA`.
- **Don't run the PM MCI tester (`owlmcipm`) detached (via remd).** With no desktop
  message queue the MCI/acquire calls fault. Launch it from the WPS desktop.

## Porting this VSD to another card

`owlvsd` is the reusable, hardware-agnostic half. Only three functions touch
hardware — `dev_open` (open the PDD), `DDCMD_WRITE` (feed PCM), `dev_volume` — all
via `OWLMW$` ioctls. To retarget another Windows-only PCMCIA codec under OS/2:
keep the entire MMPM/MCD/SSM/DDCMD machinery above verbatim and reimplement just
those three against the new card's PDD. The waveform/SPCB negotiation, the DDCMD
geometry, and the acquire/restore dance are card-independent.

---

# Technical notes: from "it plays" to "everything plays" (2026-12-26, cont.)

Wall 4 got a `.WAV` playing and stopping clean, but only for files that happen to be
44.1 kHz/16-bit/stereo. Making *arbitrary* audio (system sounds, voice, MP3-via-MCI)
play smoothly took three more steps, all in `owlvsd`.

## Wall 5 - format mismatch (garbage for every real sound)

`TEST.WAV` was 44.1/16/2 and played clean; every system sound is **11.025 kHz /
8-bit / mono** (`\MMOS2\SOUNDS\*.wav`). The DSP ring is hardwired to 44.1/16/stereo
(`dd/owlpcm.c`), and we wrote the raw bytes through - so they played ~4x too fast,
8-bit read as 16-bit, mono as stereo = garbage.

Fix: `write_pcm()` converts each buffer to 44.1/16/2 before it hits the ring -
nearest-neighbour resample via a 16.16 phase accumulator carried across buffers
(`step = inRate<<16 / 44100`), 8-bit unsigned -> 16-bit signed (centre 128), mono ->
stereo by duplication. Native 44.1/16/2 keeps a straight-through fast path.

## Wall 6 - continuous audio underran and thrashed

Short clips were clean; anything longer (startup sound, a voice clip, MP3) played and
then thrashed. The DSP ring is tiny (~0.07 s) and *fixed in the DSP image*. Our
`DDCMD_WRITE` drained each buffer synchronously on the SSM thread and only reported
complete at the end, so between buffers the SSM round-trip outlasted the ring and the
free-running CDDAC looped stale samples.

Fix: decouple SSM delivery from ring pacing (the model OwlAmp already uses - a
continuous feed loop).
- A background **drain thread** (DosCreateThread, time-critical so it preempts the
  resampler/SSM on the 75 MHz box) continuously moves PCM from a host FIFO into the
  DSP ring at playback pace.
- `DDCMD_WRITE` converts and appends to the FIFO (`sink_pcm`/`fifo_append`), then
  reports complete; it only blocks when the FIFO is near full.
- SPSC ring (one producer DDCMD_WRITE, one consumer thread), no semaphores.
- End-of-stream (`in->eos`, FIFO empty) -> flush a silence tail; `dev_close` drains
  the FIFO, joins the thread, then `DosClose` (clean `owl_dsp_stop`).

FIFO **size is the subtle part**: it is a *cushion*, not a deep buffer. 512 KB (~3 s)
buffered so far ahead that the MCD saw buffers complete early (teardown before the
audio finished) and stop left seconds of backlog draining as a long tone. 64 KB
(~0.37 s) is big enough to ride out the inter-buffer gap but small enough that the
producer blocks draining through it - so completion stays ~in step with real playback
and stop is responsive.

## System sounds (WPS events)

Separate from the VSD: on this box no scheme was applied - `SoundSchemeName` unset and
`OS2.INI:PM_SoundEvents` empty - so there were simply no event->WAV mappings and
nothing *could* play (not only the acquire question). Schemes live in
`OS2SYS.INI` app `PM_SOUNDS_<NAME>`, keys 0..12 (one per PM event: 0 Warning,
1 Info, 2 Error, 3 OpenWin, 4 CloseWin, 5 Drag, 6 Drop, 7 Startup, 8 Shutdown,
9 Shred, 10 Lockup, 11 Alarm, 12 ProgramError), value = WAV path + NUL. Applying a
scheme = copy those into `OS2.INI:PM_SoundEvents` + set `SoundSchemeName`. Do it with
the Prf API via REXX `SysIni` (`owlvsd/tools/sndscheme.cmd`) - NEVER byte-edit
`OS2SYS.INI` (a wrong offset there can make the box unbootable). Reboot after. A
window-less event sound still depends on the device being acquirable; the Media
Player's Play button (focused) is the reliable acquire path.
