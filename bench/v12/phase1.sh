#!/bin/bash
cd ${WORK:-$HOME/work}/b12
printf "%s\n" mozilla webster nci samba osdb dickens mr x-ray sao reymont ooffice | xargs -P 3 -I{} ./run1.sh {} v12
echo PHASE1_DONE > phase1.done
