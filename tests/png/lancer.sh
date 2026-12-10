#!/bin/sh
# Tests du décodeur PNG et de la décompression (à lancer sur un PC Linux avec gcc, Python 3 et Pillow).
cd "$(dirname "$0")"
T=/tmp/btos-png; rm -rf $T
python3 fabrique.py $T || exit 1
gcc -O1 -g -DINFLATE_TEST -Wall -Wextra -fsanitize=address,undefined -I../../kernel test.c ../../kernel/png.c ../../kernel/inflate.c -o /tmp/btos-pngtest || exit 1
/tmp/btos-pngtest $(ls $T/*.png $T/*.gz | grep -v rgba)
