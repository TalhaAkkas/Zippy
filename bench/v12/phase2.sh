#!/bin/bash
cd ${WORK:-$HOME/work}/b12
while [ ! -f phase1.done ]; do sleep 10; done
jobs=""
for cfg in v11 v11lit v11mix v11nary v11litmix; do
  case $cfg in v11) a="-v 11";; v11lit) a="-v 11 +lit";; v11mix) a="-v 11 +mix";; v11nary) a="-v 11 +nary";; v11litmix) a="-v 11 +lit +mix";; esac
  for f in mozilla webster nci samba osdb dickens mr x-ray sao reymont ooffice xml; do
    s=$(awk -F'\t' -v f=$f '$1==f && $2=="v12" {print $11}' silesia_v12.tsv); [ -z "$s" -o "$s" = "-1" ] && s=0
    echo "$f $cfg $a -s $s"
  done
done | xargs -P 3 -L 1 ./run1.sh
echo done > phase2.done
