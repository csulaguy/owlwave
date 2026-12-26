#!/bin/sh
# build.sh - remd.exe with Open Watcom (cross from Linux). Output: out/remd.exe
set -e
WATCOM=${WATCOM:-/opt/watcom}; export WATCOM
PATH=$WATCOM/binl64:$PATH; export PATH
INCLUDE=$WATCOM/h:$WATCOM/h/os2; export INCLUDE
mkdir -p out
rm -f out/tcpip.lib
# import library for IBM TCP/IP 3.0+, from names only (no IBM files needed)
wlib -q -n out/tcpip.lib $(for f in SOCK_INIT SOCKET BIND LISTEN ACCEPT CONNECT GETSOCKNAME SEND RECV SOCLOSE SOCK_ERRNO SELECT SETSOCKOPT; do printf '++%s.SO32DLL ' $f; done)
for f in remd ftpd; do wcc386 -q -bt=os2 -bm -3r -mf -os -wx -we -fo=out/$f.obj $f.c; done
wlink op q system os2v2 name out/remd.exe op stack=65536 file out/remd.obj,out/ftpd.obj library out/tcpip.lib
ls -l out/remd.exe
