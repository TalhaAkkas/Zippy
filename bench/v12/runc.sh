#!/bin/bash
# runc.sh DIR FILE TOOLNAME TSV ARGS... -> line in bench_speed format: file size tool bytes c_s c_kb d_s d_kb ok
D=$1; f=$2; tool=$3; TSV=$4; shift 4
EXE=${WORK:-$HOME/work}/cpp12/zippy12; O=${WORK:-$HOME/work}/b12/out2
grep -q "^$f	[0-9]*	$tool	" $TSV 2>/dev/null && exit 0
z=$O/$f.zp; r=$O/$f.out
/usr/bin/time -f "%e %M" -o $O/$f.ct $EXE c -q "$@" $D/$f $z
/usr/bin/time -f "%e %M" -o $O/$f.dt $EXE d $z $r 2>/dev/null
ok=$(cmp -s $r $D/$f && echo True || echo False)
read cs ck < <(tail -1 $O/$f.ct); read ds dk < <(tail -1 $O/$f.dt)
printf "%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n" $f $(stat -c%s $D/$f) "$tool" $(stat -c%s $z) $cs $ck $ds $dk $ok >> $TSV
rm -f $r $z
