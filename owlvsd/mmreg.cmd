/* mmreg.cmd - inspect MMPM2.INI so we can bind owlvsd as the audio VSD.
 *
 * READ-ONLY by default: dumps every app in \MMOS2\MMPM2.INI and the keys that
 * look like they name a VSD / device driver, so we can see which amp-mixer
 * record IBM's install left and which key points at the VSD DLL. Writes
 * nothing. Run on the 755 (needs no reboot):  mmreg
 *
 * Once we can see the VSD-DLL key, the repoint to OWLVSD.DLL is a one-liner
 * (SysIni(ini, app, key, 'OWLVSD.DLL'||'00'x)); left commented until we know
 * the exact app/key, so this tool can never scribble the INI by accident.
 *
 * Copyright (C) 2026 Paul Khoury. SPDX: GPL-2.0-only */

ini = 'C:\MMOS2\MMPM2.INI'
call RxFuncAdd 'SysLoadFuncs','RexxUtil','SysLoadFuncs'
call SysLoadFuncs

say 'MMPM2.INI =' ini
Apps.0 = 0
r = SysIni(ini, 'ALL:', 'Apps.')
say 'all-apps: rc="'r'" Apps.0='Apps.0
if datatype(Apps.0,'W') = 0 then do
   say 'stem not populated - trying buffer form'
   buf = SysIni(ini, 'ALL:')
   say 'buffer len='length(buf)
   i = 0
   do while buf \= ''
      parse var buf one '00'x buf
      if one = '' then leave
      i = i + 1
      Apps.i = one
   end
   Apps.0 = i
   say 'parsed' i 'apps from buffer'
end

do a = 1 to Apps.0
   app = Apps.a
   /* show amp-mixer / audio / VSD-ish apps in full; just name the rest */
   up = translate(app)
   if pos('AMP',up)>0 | pos('AUDIO',up)>0 | pos('VSD',up)>0 ,
      | pos('MIX',up)>0 | pos('WAVE',up)>0 | pos('MWAVE',up)>0 then do
      say '==== app:' app '===='
      Keys.0 = 0
      rk = SysIni(ini, app, 'ALL:', 'Keys.')
      if datatype(Keys.0,'W') = 0 then do
         kbuf = SysIni(ini, app, 'ALL:')
         ki = 0
         do while kbuf \= ''
            parse var kbuf kone '00'x kbuf
            if kone = '' then leave
            ki = ki + 1
            Keys.ki = kone
         end
         Keys.0 = ki
      end
      do k = 1 to Keys.0
         key = Keys.k
         val = SysIni(ini,app,key)
         /* strip a trailing NUL; show printable, else just the length */
         if right(val,1) = '00'x then val = left(val,length(val)-1)
         pr = 1
         do i = 1 to length(val)
            c = substr(val,i,1)
            if c < ' ' | c > '~' then do; pr = 0; leave; end
         end
         if pr then say '   ' key '=' val
         else       say '   ' key '= <'length(val) 'bytes binary>'
      end
   end
   else say '(app:' app')'
end
say '----' Apps.0 'apps total. Look for the amp-mixer record and its VSD-DLL key.'
exit 0
