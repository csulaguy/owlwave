# Third-party material: copyright notice

This repository contains files that are **not** the work of this project's author and are
**not** covered by this project's license. All rights in them remain with their owners. The
author of this project claims no ownership of them, no right to license them, and no affiliation
with or endorsement by their owners. They are included unmodified (or, where noted, mechanically
converted or relocated) solely so that this abandoned hardware can still be used, studied and
preserved.

| Material | Where | Owner |
|---|---|---|
| Mwave DSP memory image (`OWLMW.IMG`), produced by this project's linker from IBM's DSP modules: it consists of IBM's code and data, placed and relocated | `deploy/OWLMW.IMG` | Copyright © International Business Machines Corporation |
| The same IBM DSP code emitted as a C array for optional single-file embedding | `dd/owlfw.c` | Copyright © International Business Machines Corporation |
| Mwave DSP memory image for the wavetable synth (`SYNI.IMG`) and its symbol table (`SYNI.SYM`), likewise linked by this project from IBM's DSP modules (INIX0430, MWBI0401, MEIO0430, INT2244S, SYN22K): IBM's code and data, placed and relocated | `dsp/syni.img`, `dsp/syni.sym` | Copyright © International Business Machines Corporation |
| Mwave wavetable instrument samples — IBM's 569-sample General&nbsp;MIDI set (extracted from IBM's `mwmidwin` Mwave MIDI sample package), the recorded instrument sounds the wavetable synth plays; included unmodified so MIDI works out of the box | `deploy/SAMPLES/*.WAV` | Copyright © International Business Machines Corporation |
| The install floppy image, which carries `OWLMW.IMG` (IBM DSP code) alongside this project's own driver | `deploy/owlwave.img` | the IBM portions: Copyright © International Business Machines Corporation |
| libmad — fixed-point MPEG audio decoder, used by the OwlAmp player; GPL-2.0, carries its own copyright headers | `owlamp/libmad/` | Copyright © Underbit Technologies, Inc. |

IBM, Mwave and ThinkPad are trademarks or registered trademarks of International Business Machines
Corporation (ThinkPad now of Lenovo) in the United States and/or other countries. Other names are
trademarks of their respective owners. Their use here is only to identify the hardware and software
this project works with.

These files are provided "as is", without warranty of any kind. The author of this project gives
no permission to use them beyond what their owners' own terms and applicable law allow; anyone who
copies or uses them is responsible for doing so lawfully.

**Rights holders:** if you own any of this material and want it removed, open an issue on this
repository and it will be taken down.
