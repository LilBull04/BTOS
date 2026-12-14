#!/bin/sh
# Tests du moteur CSS de BTOS (à lancer sur un PC Linux avec gcc).
cd "$(dirname "$0")"
gcc -O1 -g -DCSS_TEST -Wall -Wextra -fsanitize=address,undefined -I../../kernel test.c ../../kernel/css.c -o /tmp/btos-css || exit 1
/tmp/btos-css
