#!/bin/sh
# build.sh - OS/2 Mwave tools with Open Watcom (cross from Linux). Output: out/
set -e
cd "$(dirname "$0")"
WATCOM=${WATCOM:-/opt/watcom}; export WATCOM
PATH=$WATCOM/binl64:$PATH; export PATH
INCLUDE=$WATCOM/h:$WATCOM/h/os21x; export INCLUDE
mkdir -p out
CF="-q -bt=os2 -ml -2 -fpi87 -fp3 -os -s -wx -we -zq"
# the IOPL segment runs on a ring-2 stack: SS != DGROUP
wcc $CF -zu -fo=out/mwio.obj mwio.c
wcc $CF -fo=out/mwplay.obj mwplay.c
wlink op q system os2 name out/mwplay.exe op stack=16384 op map=out/mwplay.map \
  file out/mwplay.obj,out/mwio.obj \
  segment MWIO_TEXT iopl \
  export mwio_in_.1 0, mwio_out_.2 0, mwio_x_.3 0

# driver-backed build: drives the OWLMW$ .SYS via DosDevIOCtl, no IOPL segment
wcc $CF -DUSE_DRIVER -fo=out/mwplayd.obj mwplay.c
wlink op q system os2 name out/mwplayd.exe op stack=16384 op map=out/mwplayd.map \
  file out/mwplayd.obj

# owlplay: thin player for the self-booting driver - just streams a WAV to OWLMW$
wcc $CF -fo=out/owlplay.obj owlplay.c
wlink op q system os2 name out/owlplay.exe op stack=16384 op map=out/owlplay.map \
  file out/owlplay.obj

# owlsyn: boot the SYN22K wavetable synth via OWLMW$ (driver-backed, no IOPL)
wcc $CF -fo=out/owlsyn.obj owlsyn.c
wlink op q system os2 name out/owlsyn.exe op stack=16384 op map=out/owlsyn.map \
  file out/owlsyn.obj
ls -l out/*.exe
