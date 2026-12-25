/* sndscheme.cmd - apply an OS/2 WPS system-sound scheme to the active events.
 * Usage:  sndscheme [Desktop|Ocean|Garden|Space]   (default Desktop)
 * Uses the Prf profile API (SysIni) - safe and reversible, no INI byte-editing.
 * A scheme lives in OS2SYS.INI app PM_SOUNDS_<NAME>, keys 0..12 (one per PM event,
 * value = WAV path + NUL). Applying = copy those into OS2.INI (USER) PM_SoundEvents
 * and set PM_SOUND_SCHEMES_LIST:SoundSchemeName. Reboot (or relog the WPS) after.
 * Needs the Desktop scheme's WAVs present under \MMOS2\SOUNDS\<name>\.
 * SPDX-License-Identifier: GPL-2.0-only  (C) 2026 Paul Khoury */
call RxFuncAdd 'SysLoadFuncs','RexxUtil','SysLoadFuncs'
call SysLoadFuncs
parse arg name
if name='' then name='Desktop'
app='PM_SOUNDS_'translate(name)
list=SysIni('SYSTEM','PM_SOUND_SCHEMES_LIST',name)
if list\='ERROR:' then app=strip(list,,'00'x)
n=0
do i=0 to 12
  v=SysIni('SYSTEM',app,i)
  if v\=='ERROR:' then do; call SysIni 'USER','PM_SoundEvents',i,v; n=n+1; end
end
call SysIni 'SYSTEM','PM_SOUND_SCHEMES_LIST','SoundSchemeName',name||'00'x
say 'Applied scheme "'name'" ('app'): 'n' events -> USER:PM_SoundEvents'
say 'Reboot (cold - DSP) to let the WPS pick it up.'
exit
