# owlmidi

Tracker-style MIDI player and mixer for OS/2, on the Mwave DSP's wavetable synth (IBM's SYN22K).
It is the OS/2 version of `mwtrk` / `mwtrk-seq` from
[tp755cx-mwave-linux](https://github.com/csulaguy/tp755cx-mwave-linux). 32-bit, text mode, runs full
screen or in a window; keyboard and mouse.

## Install

`OWLMIDI.EXE` is only the player and can go anywhere. The rest belongs to OwlWave and stays in its
directory, `\OWLWAVE` on the same drive or on `C:`:

| File | What |
|---|---|
| `OWLMIDI.EXE` | this program |
| `SYNI.IMG`, `SYNI.SYM` | the DSP image and its symbols (`deploy/`) |
| `SAMPLES\*.WAV` | IBM's 569 instrument samples (7 MB, not in this repository) |
| `CACHE\` | made by owlmidi there: converted samples, so each is converted only once |

It needs `MWBD0400.SYS` for board power, and `OWLMWDD.SYS` built from commit d12a5da or later. Older
drivers leave the DSP's DMA channel on after the synth has run, and a restart may then hang the machine.

owlmidi is meant to play through any sound device in the end. For now the Mwave synth is its only output.

 `owlmidi` alone lists its keys under F1; `owlmidi -?` lists the options.

PCM and the synth can't play at the same time: owlmidi loads its own DSP image over the driver's and
halts the DSP when it exits. The driver reloads its PCM image at the next open.

## Source

| File | What |
|---|---|
| `owlmidi.c` | screen, mixer, transport, sequencer thread |
| `owleng.h` | the synth engine: sample conversion, page tables, voices (from `syneng.h`) |
| `owldrv.h` | `OWLMW$` IOCtls and DSP bring-up (the 32-bit twin of `owlsyn.c`) |
| `oscon.h` | VIO, KBD and MOU |
| `midicom.h` | MIDI file parser, sample index, GM map (from `mwcommon.h`) |

Unlike `mwtrk-seq`, notes don't go out through a MIDI port: OS/2 has no such port for the Mwave
without IBM's stack, so owlmidi drives the synth itself, as `mwtrk` does.

Timing: `DosSleep` wakes on a 31 ms tick. The sequencer thread sleeps only when the next event is more
than two ticks off, then yields (`DosSleep(0)`) until it is due. The exit line reports how late events were.

Build: `./build.sh` (Open Watcom).
