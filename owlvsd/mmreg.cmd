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
apps = SysIni(ini,'ALL:')
if apps = 'ERROR:' then do
   say 'cannot read' ini '- is MMPM/2 installed?'
   exit 1
end

n = 0
do while apps \= ''
   parse var apps app '00'x apps
   if app = '' then iterate
   n = n + 1
   /* show amp-mixer / audio / VSD-ish apps in full; just name the rest */
   up = translate(app)
   if pos('AMP',up)>0 | pos('AUDIO',up)>0 | pos('VSD',up)>0 ,
      | pos('MIX',up)>0 | pos('WAVE',up)>0 | pos('MWAVE',up)>0 then do
      say '==== app:' app '===='
      keys = SysIni(ini,app,'ALL:')
      do while keys \= ''
         parse var keys key '00'x keys
         if key = '' then iterate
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
say '----' n 'apps total. Look for the amp-mixer record and its VSD-DLL key.'
exit 0
