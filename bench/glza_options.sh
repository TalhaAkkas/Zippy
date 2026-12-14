#!/bin/bash
G=~/ext/kq_GLZA/GLZA
for f in dickens mozilla mr nci ooffice osdb reymont samba sao webster x-ray xml; do
  for opt in "" "-C0" "-C0 -l0" "-C0 -l0 -d0" "-C0 -l0 -d0 -m0"; do
    nice -n 19 $G c $opt ~/data/silesia/$f /tmp/glza_$$.o > /dev/null 2>&1
    nice -n 19 $G d /tmp/glza_$$.o /tmp/glza_$$.u > /dev/null 2>&1
    cmp -s /tmp/glza_$$.u ~/data/silesia/$f && ok=1 || ok=0
    echo -e "$f\t$opt\t$(stat -c%s /tmp/glza_$$.o)\t$ok"
  done
done
