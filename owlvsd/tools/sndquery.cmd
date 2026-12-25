/* sndquery.cmd - dump the current OS/2 system-sound config (read-only).
 * SPDX-License-Identifier: GPL-2.0-only  (C) 2026 Paul Khoury */
call RxFuncAdd 'SysLoadFuncs','RexxUtil','SysLoadFuncs'
call SysLoadFuncs
say 'SoundSchemeName=['SysIni('SYSTEM','PM_SOUND_SCHEMES_LIST','SoundSchemeName')']'
say '--- active events (USER:PM_SoundEvents) ---'
rc=SysIni('USER','PM_SoundEvents','ALL:','k.')
if symbol('K.0')=='VAR' then do j=1 to k.0
  say '  ['k.j'] = 'left(SysIni('USER','PM_SoundEvents',k.j),55)
end
else say '  (empty = system sounds not configured)'
exit
