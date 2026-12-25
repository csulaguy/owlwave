/* mmbind.cmd - read, or repoint, the MMPM/2 Mwave devices' VSD driver.
 *
 *   mmbind          - READ-ONLY: show each device's current VSDDRIVER
 *   mmbind SET      - repoint them to OWLMWVSD (our VSD)
 *   mmbind UNSET    - restore IBM's MWAVEVSD
 *
 * Uses the INI API (SysIni on a specific app/key), which respects the
 * multimedia subsystem's locking - a desktop restart is needed for MMPM/2 to
 * pick up the change. Back up MMPM2.INI first (we keep C:\OWLWAVE\MMPM2.OK).
 *
 * Copyright (C) 2026 Paul Khoury. SPDX: GPL-2.0-only */

parse upper arg mode
ini = 'C:\MMOS2\MMPM2.INI'
call RxFuncAdd 'SysLoadFuncs','RexxUtil','SysLoadFuncs'
call SysLoadFuncs

dev.1 = 'MwaveWaveAudio01'
dev.2 = 'MwaveAmpMixer01'
dev.3 = 'MwaveSequencer01'
dev.0 = 3

do i = 1 to dev.0
   cur = SysIni(ini, dev.i, 'VSDDRIVER')
   if cur = 'ERROR:' then do
      say dev.i ': cannot read VSDDRIVER (ERROR:)'
      iterate
   end
   if right(cur,1) = '00'x then cur = left(cur,length(cur)-1)
   say dev.i 'VSDDRIVER='cur

   if mode = 'SET' then do
      r = SysIni(ini, dev.i, 'VSDDRIVER', 'OWLMWVSD'||'00'x)
      say '    -> OWLMWVSD   (rc="'r'")'
   end
   else if mode = 'UNSET' then do
      r = SysIni(ini, dev.i, 'VSDDRIVER', 'MWAVEVSD'||'00'x)
      say '    -> MWAVEVSD   (rc="'r'")'
   end
end

if mode = 'SET' | mode = 'UNSET' then
   say 'Done. Restart the desktop (Shut Down) for MMPM/2 to pick it up.'
exit 0
