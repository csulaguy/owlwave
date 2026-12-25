# OwlWave MIDI — DSP-native wavetable synth (SYN22K) on OS/2

**Path A.** The Mwave DSP runs IBM's **SYN22K** wavetable synth task and does all the synthesis;
the host only loads instrument samples into RAM and writes per-voice control blocks. This is the
authentic Mwave way (near-zero host CPU), ported from the Linux side (`syneng.h` / `mwsyn`,
see the companion repo <https://github.com/csulaguy/tp755cx-mwave-linux>).

## The crux: SYN22K fetches samples by ISA bus-master DMA

Unlike OwlWave's PCM path (which streams the CDDAC ring over port I/O, no host DMA), **SYN22K reads
sample data straight out of host physical RAM** — the DSP masters the ISA bus, and each voice's
sample is described by a **PFT** (page frame table) of *physical* addresses. So MIDI forces us to
build the thing the plan always flagged and IBM got wrong:

> A **locked, physically-contiguous, sub-16 MB** DMA buffer, allocated **at driver INIT**
> (low memory, unfragmented) and held for the driver's life.

- OS/2: DevHlp **VMAlloc** with `VMDHA_FIXED | VMDHA_CONTIG | VMDHA_16M` → a locked contiguous
  buffer under 16 MB, plus its physical address. (If it can't be contiguous, fall back to a
  block list and a PFT that never lets one sample's run cross a page — `syneng.h:pft_add` already
  does exactly that, so a scatter buffer is fine as long as we hand the user the physical block map,
  the OS/2 analogue of Linux's `/proc/mwdma`.)
- Set the ISA DMA controller to **cascade** on the DSP's channel (Linux: "DMA ch7 in cascade"),
  so the DSP can master the bus. Program this once at synth boot.
- This is precisely IBM's bug: they DMA too, but let the buffer land >16 MB. We allocate correctly
  at init, so it can't.

## DSP image and symbols

Boot `syni.img` (the SYN22K synth image) the same way `owlboot.c` boots the CDDAC/PCM image, then
start the `SYN22K` task. From `ibm/out/syni.sym` (companion repo):

| Symbol | Value (word addr) | Use |
|---|---|---|
| `SYN22K.GLOBAL` | `0x1632` | GLOBAL+0 = first VCB addr; GLOBAL+0xA = "VCBs changed" kick flag |
| `TASK.SYN22K.tcb` | `0x1622` | CPU budget: `0xAF + 0x174 * nvoices` |
| `TASK.SYN22K.dds` | `0x1632` | task link (dds), for start/stop like CDDAC |
| `TASK.SYN22K.actv`/`.stnd` | `0x111c`/`0x1113` | active / standby links |
| `RES.VCB0` | `0x1a00` (size `0x500`) | voice control blocks: `0x28` words each, needs ≥ `0x50*nv` |
| `RES.DBUF` | `0x1f00` (size `0x800`) | per-voice DMA scratch: needs ≥ `0x80*nv` |

Output routing: the synth has its own vGPC input (`synvgpc` on Linux) → mixer "SYNTH" level, and can
be chained *before* CDDAC so PCM and synth mix. v1 can boot the synth image alone (MIDI only); a
combined PCM+synth image is a later build.

## Sample format (from `syneng.h`)

- **Signed 8-bit**, two samples per 16-bit word (low byte first), **22050 Hz** at pitch 0.
- IBM's 569 WAVs are 16-bit/22050; peak-normalize to 8 bits, recover the boost in the level word
  (`gadj`, log units).
- SYN22K fetches ≤ 12 words/tick → can pitch a source **up only ~7 semitones**; higher notes play
  from **decimated** copies (pre-halved `shift` octaves). Pitches **down** 3 octaves fine.
- Loops must land on whole, even word counts (`syneng.h` repeats a short loop K times to stay in
  tune); one-shots get 256 words of looped silence appended.
- Conversion is heavy (float/log, ~36 s for a full GM bank on a P75) → **cache converted samples
  on disk** (`WMS1` magic), ~1 s to reload.

## VCB layout (0x28 words, from `syneng.h`)

`+0` next-VCB byte addr · `+1` level (0..0x7fff, **log**, +0x1000 = 6 dB) · `+2` env rate
(0 hold; key-up := `+3` release-rate word, 0x100) · `+4` pan (0x4000 centre, 0x2000 right,
0x6000 left) · `+5` pitch (0x1000/octave, 0 = source rate) · `+8/+9` PFT phys addr · `+0xA` entries
before loop · `+0xB/+0xC` loop PFT addr · `+0xD` loop entries · `+0xE` command (0x1C on, 0 hard
stop) · `+0xF` DMA-buffer word addr `| 0x8000`. Kick GLOBAL+0xA after writing VCBs.
Start voices ≥ 3 ms apart or the frame's DMA overruns (ERRIDENT 0x0100; read errors at D-store `0x158`).

## SYN22K boot recipe (reverse-engineered)

The synth image's boot is our existing PCM boot (`owlboot.c:boot_steps`) **through codec
power-up** (identical: reset → load image → start OS → INIX0430 board init → silent vGPC →
CDDAC frame manager → MEIO/AIC1 codec up), then instead of the silent ring + bare CDDAC000:

1. **Output ring = `RES.SBUF`** (not the host-fed PCM ring). SYN22K synthesizes into SBUF; a vGPC
   points CDDAC000 at it, so the chain is **SYN22K → SBUF → vGPC → CDDAC000 → codec**.
   The pokes (decoded against `syn.sym`, where `RES.SBUF`=0x1700, `RES.VGPC`=0x1622,
   `SYN22K.GLOBAL`=0x1558) were, in the RE scratch:
   - `VGPC+4 (DPTR) := SBUF` , `VGPC+6 (size) := 0x100` , `GLOBAL+0x20 := SBUF`
   Use the **syni.sym** addresses for our build; the method is what matters.
2. **Link SYN22K** onto the CDDAC frame manager, same pattern as any FM task:
   ```
   dwr(TASK.SYN22K.tcb + 0x0e, TASK.SYN22K.actv);
   dwr(TASK.SYN22K.tcb + 0x0c, drd(fmcd + 0x18));   /* old head */
   dwr(fmcd + 0x18, TASK.SYN22K.dds);               /* link at head */
   ```
   then link **CDDAC000** too (it reads SBUF). Check `health()` (DONERT advancing, ERRIDENT 0).
3. **ISA DMA cascade** so the DSP can bus-master: on the 2nd 8237 —
   `outb(0x07,0xd4); outb(0xc3,0xd6); outb(0x03,0xd4)` (mask ch7 / ch3=cascade / unmask).
   Do this with ch7 **masked first**, before linking (the scratch's "SAFE ORDER").
4. **Host side** (`syneng.h:syn_init`): link the VCBs (`RES.VCB0`, 0x28 words each, next-ptr chain),
   set the CPU budget `dwr(TASK.SYN22K.tcb, 0xAF + 0x174*nv)`, and `dwr(SYN22K.GLOBAL, RES.VCB0)`.

Reference command that did this on Linux:
`mwplay 0x4e30 syni.img syni.sym --hold --meio 0000,00ff --task SYN22K --poke <VGPC+4>=<SBUF> ...`
(`mwplay.c --task NAME` links an arbitrary FM task; `--poke` sets D-store words; `--hold` leaves it
running with no host streaming — the synth feeds itself from the DMA buffer.)

## Driver vs. user split

Mirror Linux: the heavy, floaty, file-I/O logic stays in **user space**; the driver only does what
needs ring 0.

**Driver (`owlmwdd.sys`) — new work:**
1. `VMAlloc(FIXED|CONTIG|16M)` DMA buffer at INIT; lock it; keep phys addr + block map.
2. New IOCtls: `MWDD_DMAINFO` (return buffer size + physical block list + a mapped flat pointer the
   caller can write samples through), `MWDD_BOOTSYN` (boot `syni.img`, set DMA cascade, start
   SYN22K, write the tcb budget + GLOBAL), and reuse existing `DWRITE`/`DREAD` for VCB/D-store pokes.
   (Optional later: `MWDD_SYNNOTE` to move note-on/off into the driver.)

**User (`owlsyn.exe`) — port of `syneng.h`:**
- Read `MWDD_DMAINFO`; `index_dir` the samples; `load_wav` → 8-bit pairs into the buffer; `pft_add`
  physical PFT entries; write VCBs via `DWRITE`; parse the MIDI file; pace events.
- Then port `mwtrk.c`'s tracker UI on top (talks to the same driver).

## Chosen approach (decided 2026-12-25)

Three DSP images exist (`tools/mkimages.sh`): `play.img` (PCM only — what the driver boots now),
`syni.img` (wavetable synth alone), `syna.img` (**both** PCM + synth, synth plus a separate PCM vGPC).

**`owlsyn.exe` boots `syni.img` itself via IOPL ports** — reusing the *proven* `mwplay.c` boot
(reset → load → INIX → codec, all port I/O) plus the SYN22K additions above — and uses the driver
**only for the sub-16MB DMA buffer** (`MWDD_DMAINFO` + `MWDD_DMAWRITE`, already built & verified).
So **no further driver changes or reboots** are needed to iterate the synth: just rerun `owlsyn`.
This keeps the working PCM driver untouched (no regression risk) and mirrors the Linux split
(`syneng.h` is user-space; the kernel only provides DMA + ports).

Later, once the synth works, fold it into the driver by booting `syna.img` (one image → PCM *and*
MIDI through `OWLMW$`, for the MMPM/2 VSD). That needs the resident firmware buffer grown to ~26 KB
and the symbols regenerated from `syna.sym`.

## Milestones (next-session order)

1. **DMA buffer** in the driver (VMAlloc + lock + phys block map) + `MWDD_DMAINFO`; verify over remd.
2. **Boot `syni.img` + SYN22K** (`MWDD_BOOTSYN`) + DMA cascade; hand-write one VCB → **one note sounds**.
3. **`owlsyn.exe`**: port `syneng.h` (sample convert/cache, PFT, VCBs) → play a `.MID`.
4. **mwtrk UI** port.
5. Combined PCM+synth image so system sounds + MIDI mix; MMPM/2 VSD MIDI.

## Open questions

- `syni.img` vs `syna.img` (both ~25 KB) — which task set / routing? (check both `.sym` maps).
- Where the 569 samples live on the 755 (a few MB) + the convert cache dir.
- Whether one image can carry CDDAC **and** SYN22K, or we switch images per mode.
