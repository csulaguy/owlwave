#!/bin/sh
# gensym.sh - bake the DSP symbol addresses the boot needs into owlsym.h.
# Usage: ./gensym.sh [path/to/play.sym] > owlsym.h
SYM=${1:-/root/mwave/ibm/out/play.sym}
names="DONERT ERRIDENT TASK.INIX0430.dds NRT1FTCB DONEINIT RES.RING RES.RING.size \
RES.VGPC MWBI0401.FIRSTDAC RES.FM.CDDAC CDINT SCHEDLER FM ACTIVATE ACTLIST \
RES.FM.AIC1 AICINT1 TASK.MEIO.dds TASK.MEIO.tcb TASK.MEIO.actv MEIO0430.CD_Request \
MEIO0430.CD_State MEIO0430.MEIODATA MEIO0430.MEIO_CMD TASK.CDDAC000.dds \
TASK.CDDAC000.tcb TASK.CDDAC000.actv CDDACBUF"
echo "/* owlsym.h - generated from $(basename "$SYM") by gensym.sh; DO NOT EDIT. */"
echo "#ifndef OWLSYM_H"
echo "#define OWLSYM_H"
for n in $names; do
  v=$(awk -v k="$n" '$1==k{print $2; exit}' "$SYM")
  [ -z "$v" ] && { echo "gensym: symbol $n not found in $SYM" >&2; exit 1; }
  c=$(printf '%s' "$n" | tr '.a-z' '_A-Z')
  printf '#define SYM_%-22s 0x%sU\n' "$c" "$v"
done
echo "#endif"
