OwlMwave audio driver for OS/2  -  ThinkPad 755CD/CE/CV/CX (Mwave DSP)
Part of the OWL suite.   Copyright (C) 2026 Paul Khoury.   GPL-2.0.

WHAT THIS IS
  One .SYS that replaces IBM's 15-file OS/2 Mwave stack for audio.  At boot it
  loads the DSP firmware itself and brings the chip all the way up, then plays
  16-bit stereo PCM written to its device node OWLMW$.  Data goes to the DSP
  through the I/O ports (no ISA DMA), so IBM's >16 MB problem does not apply.

FILES (all go in  C:\OWLWAVE\ )
  OWLMWDD.SYS   the driver (boots the DSP + PCM output)
  OWLMW.IMG     DSP firmware image     [see FIRMWARE NOTICE below]
  OWLPLAY.EXE   simple WAV player
  TEST.WAV      a short 440 Hz test tone (44.1 kHz stereo)

INSTALL
  1. On the ThinkPad, make the directory:   C:\OWLWAVE
     and copy all four files above into it.
     OWLMW.IMG MUST end up at exactly  C:\OWLWAVE\OWLMW.IMG  on the boot drive -
     the driver opens that path by name at boot.
  2. Add ONE line to C:\CONFIG.SYS (anywhere among the DEVICE= lines):
         DEVICE=C:\OWLWAVE\OWLMWDD.SYS
     (Back up CONFIG.SYS first:  COPY C:\CONFIG.SYS C:\CONFIG.OWL  )
  3. Reboot.  During boot you should see:
         OwlMwave audio driver for OS/2 v0.1 - OWL suite (Paul Khoury) ...
           control register   = 0xNNNN        (NOT 0xffff)
           chip id             = 0x29
           booting Mwave DSP with OwlMwave firmware...
           firmware loaded: NNNN DSP words
           DSP OS running
           board init ok
           CDDAC frame manager installed
           codec powered up
           --> OwlMwave DSP is up: PCM output ready on OWLMW$.

PLAY
  C:
  CD \OWLWAVE
  OWLPLAY TEST.WAV            play the test tone
  OWLPLAY SONG.WAV           play any PCM WAV (8/16-bit, mono/stereo, any rate)
  OWLPLAY /vol 50 SONG.WAV   half volume

IF SOMETHING'S WRONG
  - "no Mwave DSP responding": I/O base isn't 0x4E30 or the chip is powered off.
  - boot stops at a step (e.g. "board init failed"): tell me which line was last;
    each step is a named checkpoint so we can pinpoint it.
  - To back out completely: remove the DEVICE=C:\OWLWAVE\OWLMWDD.SYS line (or
    restore CONFIG.OWL) and reboot.  Nothing else is touched.
  - IOPL=YES is NOT required (the driver does all port I/O at ring 0).
  - This takes over the DSP for audio; don't also load IBM's MWAVE drivers.

FIRMWARE NOTICE
  OWLMW.IMG is assembled from IBM Mwave DSP modules and contains microcode that
  is Copyright IBM Corp.  It is provided solely to make Mwave hardware you
  already own work under OS/2, carries no warranty, and will be removed at the
  request of the copyright holder.  OWLMW.IMG and the driver's baked-in symbol
  addresses are one matched set - replace them together.
