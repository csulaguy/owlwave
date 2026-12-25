#!/bin/sh
# Build owlvsd.dll - the OwlWave MMPM/2 audio VSD (32-bit LX DLL, exports
# VSDEntry @1).  Cross-built with Open Watcom on Linux.
set -e
WATCOM=${WATCOM:-/opt/watcom}; export WATCOM
PATH=$WATCOM/binl64:$PATH; export PATH
INCLUDE=$WATCOM/h/os2:$WATCOM/h; export INCLUDE
cd "$(dirname "$0")"
mkdir -p out

wcc386 -bt=os2 -bd -mf -6r -zq -wx -fo=out/owlvsd.obj owlvsd.c

wlink op q system os2v2_dll name out/owlvsd.dll \
  op map=out/owlvsd.map file out/owlvsd.obj \
  export 'VSDEntry'.1

echo "built: $(ls -l out/owlvsd.dll | awk '{print $5, $NF}')"
