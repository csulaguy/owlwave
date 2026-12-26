/* OwlMwave installer  -  OS/2 Warp 3+   (ThinkPad 755CD/CE/CV/CX, Mwave DSP) */
/* Part of the OWL suite.  Copyright (C) 2026 Paul Khoury.                     */
/* SPDX-License-Identifier: GPL-2.0-only                                      */
/*                                                                            */
/* Comments out IBM's Mwave audio drivers in CONFIG.SYS, KEEPS the board-     */
/* enable (MWBD0400.SYS - it powers the DSP I/O window), adds our             */
/* OWLMWDD.SYS, and copies the OWL files into place.  Idempotent: safe to     */
/* run more than once.  It never touches anything but CONFIG.SYS and the      */
/* files it copies, and it backs CONFIG.SYS up first.                         */
/*                                                                            */
/*   INSTALL           install (run it from the directory holding the files)  */
/*   INSTALL /U        undo - restore CONFIG.SYS from the backup              */

call RxFuncAdd 'SysLoadFuncs', 'REXXUTIL', 'SysLoadFuncs'
call SysLoadFuncs

parse arg opt
opt = translate(strip(opt))

boot = SysBootDrive()                 /* e.g. "C:" */
cfg  = boot'\CONFIG.SYS'
bak  = boot'\CONFIG.OWL'

parse source . . cmdfull
srcdir = filespec('D', cmdfull) || filespec('P', cmdfull)   /* ...\  trailing */

say 'OwlMwave installer (OWL suite)  -  boot drive' boot
say ''

/* ---------------------------------------------------------------- undo --- */
if opt = '/U' | opt = '-U' | opt = 'UNINSTALL' then do
   if stream(bak,'c','query exists') = '' then do
      say 'No backup' bak '- nothing to undo.'
      exit 1
   end
   '@copy' bak cfg '1>nul 2>&1'
   say 'Restored' cfg 'from' bak'.'
   say 'Reboot to go back to the previous CONFIG.SYS.'
   exit 0
end

/* ------------------------------------------------- read CONFIG.SYS ------- */
if stream(cfg,'c','query exists') = '' then do
   say 'ERROR: cannot find' cfg
   exit 1
end
n = 0
do while lines(cfg) > 0
   n = n + 1
   line.n = linein(cfg)
end
line.0 = n
call stream cfg,'c','close'

/* ------------------------------------------------- one-time backup ------- */
if stream(bak,'c','query exists') = '' then do
   '@copy' cfg bak '1>nul 2>&1'
   say 'Backed up' cfg '->' bak
end
else
   say 'Backup' bak 'already exists - keeping it.'

/* ------------------------- comment out the IBM Mwave audio modules ------- */
/* MWBD0400.SYS is deliberately NOT in this list - we still need it.        */
kill.1 = 'MWAVEDD.SYS'       /* IBM main Mwave driver        */
kill.2 = 'MEIO0430.SYS'      /* IBM Mwave I/O manager        */
kill.3 = 'MWAVEVDD.SYS'      /* DOS/WinOS2 virtual driver    */
kill.4 = 'MWAGWVDD.SYS'      /* games virtual driver         */
kill.5 = 'MWIOVDD.SYS'       /* I/O virtual driver           */
kill.6 = 'MWSTART.EXE'       /* IBM DSP loader (RUN=)        */
kill.7 = 'MIDIDMON.EXE'      /* IBM Mwave MIDI monitor (RUN=)*/
kill.8 = 'QRYMMCD.EXE'       /* IBM Mwave MMCD query (RUN=)  */
kill.0 = 8

changed = 0
haveOwl = 0
do i = 1 to line.0
   up = translate(strip(line.i))
   if pos('OWLWAVE\OWLMWDD.SYS', up) > 0 then haveOwl = 1
   if left(up,3) = 'REM' | left(up,1) = ';' then iterate   /* already off */
   do k = 1 to kill.0
      if pos(kill.k, up) > 0 then do
         line.i = 'REM [OwlMwave]' line.i
         changed = changed + 1
         say '  disabled:' kill.k
         leave
      end
   end
end

/* -------------------------------- add our driver if not already there --- */
if haveOwl = 0 then do
   n = line.0
   n = n + 1 ; line.n = 'REM --- OwlMwave audio driver (OWL suite) - replaces IBM Mwave ---'
   n = n + 1 ; line.n = 'DEVICE='boot'\OWLWAVE\OWLMWDD.SYS'
   line.0 = n
   changed = changed + 1
   say '  added:    DEVICE='boot'\OWLWAVE\OWLMWDD.SYS'
end
else
   say '  OWLMWDD.SYS already in CONFIG.SYS - left as is.'

/* ------------------------------------- write CONFIG.SYS back (via tmp) --- */
if changed > 0 then do
   tmp = boot'\CONFIG.OWN'
   '@del' tmp '1>nul 2>&1'
   do i = 1 to line.0
      call lineout tmp, line.i
   end
   call stream tmp,'c','close'
   '@copy' tmp cfg '1>nul 2>&1'
   '@del' tmp '1>nul 2>&1'
   say 'Updated' cfg '('changed 'change(s)).'
end
else
   say cfg 'already set up - no CONFIG.SYS changes.'

/* ------------------------------------------------- copy the files -------- */
owldir = boot'\OWLWAVE'
call SysMkDir owldir
say ''
say 'Copying files into' owldir'...'
call cpfile srcdir'OWLMWDD.SYS', owldir'\OWLMWDD.SYS'
call cpfile srcdir'OWLMW.IMG',   owldir'\OWLMW.IMG'
call cpfile srcdir'OWLPLAY.EXE', owldir'\OWLPLAY.EXE'
call cpfile srcdir'TEST.WAV',    owldir'\TEST.WAV'

/* MMPM/2 VSD for system sounds / Sound Recorder / any MCI app.  Optional:  */
/* only copied if present next to this script.  Registration in MMPM2.INI   */
/* is a separate step - see INSTALL.md, "System sounds".                    */
dll = boot'\MMOS2\DLL'
if stream(srcdir'OWLMWVSD.DLL','c','query exists') \= '' then do
   call cpfile srcdir'OWLMWVSD.DLL', dll'\OWLMWVSD.DLL'
   say '  (VSD copied - still must be registered in MMPM2.INI, see INSTALL.md)'
end

/* IBM MIDI instrument samples (569 WAVs) -> C:\OWLWAVE\SAMPLES, if shipped. */
if stream(srcdir'SAMPLES\ACCORD46.WAV','c','query exists') \= '' then do
   smpdir = owldir'\SAMPLES'
   call SysMkDir smpdir
   '@copy' srcdir'SAMPLES\*.WAV' smpdir '1>nul 2>&1'
   say '  copied MIDI samples to' smpdir
end

say ''
say 'Done.  Reboot the ThinkPad to load the driver.'
say 'After it is up:   C: & CD \OWLWAVE & OWLPLAY TEST.WAV'
exit 0

/* --------------------------------------------------------------- subs --- */
cpfile:
   parse arg from, to
   if stream(from,'c','query exists') = '' then do
      say '  skip (not found):' filespec('N',from)
      return
   end
   '@copy' from to '1>nul 2>&1'
   say '  copied' filespec('N',from)
   return
