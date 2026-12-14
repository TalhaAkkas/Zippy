#!/bin/bash
# run1.sh FILE CONFIG ARGS... : compress+decompress one file with zippy12, append a TSV line (resumable)
f=$1; cfg=$2; shift 2
EXE=${WORK:-$HOME/work}/cpp12/zippy12; D=${SILESIA:-$HOME/data/silesia}; O=${WORK:-$HOME/work}/b12/out
TSV=${WORK:-$HOME/work}/b12/silesia_v12.tsv
grep -q "^$f	$cfg	" $TSV 2>/dev/null && exit 0
z=$O/$f.$cfg.zp; r=$O/$f.$cfg.out
rm -f $O/$f.$cfg.clog $O/$f.$cfg.dlog
/usr/bin/time -f "%e %M" -a -o $O/$f.$cfg.clog $EXE c "$@" $D/$f $z 2>> $O/$f.$cfg.clog
ct=$(tail -1 $O/$f.$cfg.clog); info=$(grep "flags" $O/$f.$cfg.clog | sed 's/.*flags \([-0-9]*\) stride \([-0-9]*\)/\1\t\2/')
/usr/bin/time -f "%e %M" -o $O/$f.$cfg.dlog $EXE d $z $r 2>/dev/null; dt=$(tail -1 $O/$f.$cfg.dlog)
ok=$(cmp -s $r $D/$f && echo ok || echo FAIL)
n=$(stat -c%s $D/$f); c=$(stat -c%s $z)
printf "%s\t%s\t%s\t%s\t%.4f\t%s\t%s\t%s\t%s\t%s\n" $f $cfg $n $c $(echo "$c/$n" | bc -l) "$(echo $ct | tr ' ' '\t')" "$(echo $dt | tr ' ' '\t')" "$info" $ok >> $TSV
rm -f $r
