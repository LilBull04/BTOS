#!/bin/sh
# Tests du système de fichiers FAT32 de BTOS (PC Linux avec gcc, dosfstools et mtools).
cd "$(dirname "$0")"
T=/tmp/btos-fat; mkdir -p $T
dd if=/dev/zero of=$T/disque.img bs=1M count=64 status=none
gcc -O1 -g -DFAT_TEST -Wall -Wextra -fsanitize=address,undefined -I. -I../../kernel test.c ../../kernel/fat.c -o $T/test || exit 1
$T/test $T/disque.img | tail -8 || exit 1
dd if=$T/disque.img of=$T/part.img bs=512 skip=2048 status=none
echo "--- fsck.fat (vérification officielle de Linux)"
/usr/sbin/fsck.fat -n -v $T/part.img | tail -4
echo "--- mtools (lecture par Linux)"
MTOOLS_SKIP_CHECK=1 mdir -i $T/part.img ::/Documents
MTOOLS_SKIP_CHECK=1 mtype -i $T/part.img "::/Documents/Été à la plage.txt"; echo
