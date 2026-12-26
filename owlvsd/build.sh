#!/bin/sh
# Build owlvsd.dll - the OwlWave MMPM/2 audio VSD (32-bit LX DLL, exports
# VSDEntry @1).  Cross-built with Open Watcom on Linux.
set -e
WATCOM=${WATCOM:-/opt/watcom}; export WATCOM
PATH=$WATCOM/binl64:$PATH; export PATH
INCLUDE=$WATCOM/h/os2:$WATCOM/h; export INCLUDE
# MMPM/2 import library (SpiSendMsg etc.) from the IBM OS/2 Toolkit 4.5,
# kept locally (not vendored into the repo). See docs/MMPM.md.
MMPM2LIB=${MMPM2LIB:-/root/os2tk45/lib/mmpm2.lib}
cd "$(dirname "$0")"
mkdir -p out

# Logging is compiled OUT by default (no disk I/O, no CPU on the audio thread).
# For field debugging: LOG=1 ./build.sh  -> compiles it in, runtime-gated by the
# 7th int in C:\OWLWAVE\OWLVSD.CFG (0 silent / 1 control path / 2 + data path).
LOGDEF=""
[ "${LOG:-0}" = "1" ] && LOGDEF="-dOWL_LOG=1"

# -s: NO stack-overflow checks. A VSD runs on the MCD / stream-manager's own
# thread, whose stack the __CHK prologue misjudges and faults (seen as an
# access violation in __CHK). Mandatory for a DLL that runs on foreign threads.
wcc386 -bt=os2 -bd -mf -6r -zq -wx -s $LOGDEF -fo=out/owlvsd.obj owlvsd.c

# Registered VSD name is OWLMWVSD: an 8-char swap-in for IBM's MWAVEVSD so the
# MMPM2.INI VSDDRIVER= values can be repointed cleanly. See docs/MMPM.md.
wlink op q system os2v2_dll name out/owlmwvsd.dll \
  op map=out/owlmwvsd.map file out/owlvsd.obj \
  library "$MMPM2LIB" \
  export 'VSDEntry'.1

echo "built: $(ls -l out/owlmwvsd.dll | awk '{print $5, $NF}')"
