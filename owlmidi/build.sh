#!/bin/sh
# build.sh - owlmidi.exe (32-bit OS/2) with Open Watcom, cross from Linux. Output: out/
set -e
cd "$(dirname "$0")"
WATCOM=${WATCOM:-/opt/watcom}; export WATCOM
PATH=$WATCOM/binl64:$PATH; export PATH
INCLUDE=$WATCOM/h:$WATCOM/h/os2; export INCLUDE
mkdir -p out
wcc386 -q -bt=os2 -bm -5r -mf -fp5 -fpi87 -ox -s -wx -we -wcd=202 -fo=out/owlmidi.obj owlmidi.c
wlink op q system os2v2 name out/owlmidi.exe op stack=131072 op map=out/owlmidi.map file out/owlmidi.obj
ls -l out/owlmidi.exe
