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

## THE remaining blocker: numeric constants + struct offsets

The EDM2 pages give every name and field list but **no numeric values** for any
`VSD_*`, `DDCMD_*`, `DC_*`, or `VSDERR_*`, and no struct binary layout. Those are
in the MMPM/2 Toolkit headers `VSDCMDS.H`, `OS2MEDEF.H`, `MCIOS2.H`, `SHDD.H`
(normally `\MMOS2\MMTOOLKT\H`). Confirmed NOT in Open Watcom's os2 headers
(`os2me.h`/`mmdrvos2.h`/`ssm.h`/`os2medef.h`/`mcios2.h` have the MCI layer but
none of the VSD command set). Two ways to get them:
1. **Find the IBM Device Driver Source Kit / MMPM/2 Toolkit** (ships VSDCMDS.H +
   the full audio-VSD sample: AUDIOIF.C, VSDOPEN.C, VSDSET.C, VSDMAN.C,
   DDCMD.C …). Clean path.
2. **Reverse IBM's `MWAVEVSD.DLL`** VSDEntry dispatch for the code values +
   offsets. Self-sufficient fallback; we have the DLL.

## Registration

Audio VSDs are registered through MMPM/2 install (MINSTALL + `CARDINFO.RC`):
RCDATA block names the VSD driver (IBM's is `AUDIOIF`), and MMPM2.INI gets
`RESOURCEDLL=`/`RCID=` for the VSD resource DLL (the RIFF datatype/rate table).
Quick manual swap on a box with MMPM/2 up: change the amp-mixer `VSDDRIVER=`
statement to our DLL. Full details need the toolkit's AUDINST/VSDRC samples.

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
Headers present: `/opt/watcom/h/os2/{os2me.h,mmdrvos2.h,ssm.h,mmioos2.h}` (MCI
layer only). Still needed: `VSDCMDS.H`/`OS2MEDEF.H`/`MCIOS2.H`/`SHDD.H` from the
MMPM/2 Toolkit, or their values recovered from `MWAVEVSD.DLL`.
Reference DLL: `ibm/os2/aud/f/DLL/MWAVEVSD.DLL` (IBM, LX, exports `VSDEntry @1`).
