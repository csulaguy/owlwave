#!/bin/sh
# build.sh - OWLMW$ single-file OS/2 physical device driver -> out/owlmwdd.sys
set -e
cd "$(dirname "$0")"
WATCOM=${WATCOM:-/opt/watcom}; export WATCOM
PATH=$WATCOM/binl64:$PATH; export PATH
mkdir -p out
CF="-i=$WATCOM/h/os21x -i=$WATCOM/h -bt=os2 -ms -5 -omi -s -zdp -zff -zgf -zu -zl -zq -wx"
# SHUTDOWN=1 ./build.sh builds the EXPERIMENTAL level-3 + CAP_SHUTDOWN header (RP_SHUTDOWN
# silences the DSP at shutdown). Default off: the shipped driver stays level-1. See header.c.
[ "${SHUTDOWN:-0}" = "1" ] && CF="$CF -dOWL_SHUTDOWN=1"
wasm -q -fo=out/devsegs.obj devsegs.asm
for f in header strategy stratini owlpcm owlboot owldma; do wcc $CF -fo=out/$f.obj $f.c; done
cd out
wlink name owlmwdd.sys sys os2 dll initglobal \
  option protmode option quiet option map option stack=0 \
  lib os2 \
  file devsegs.obj file header.obj file strategy.obj file stratini.obj file owlpcm.obj file owlboot.obj file owldma.obj \
  segment type DATA SHARED PRELOAD \
  segment '_TEXT' PRELOAD IOPL \
  segment '_INITCODE' PRELOAD IOPL
ls -l owlmwdd.sys
