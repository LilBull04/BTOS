#!/bin/sh
# Compare le moteur JavaScript de BTOS à Node.js (à lancer sur un PC Linux avec gcc et node).
cd "$(dirname "$0")"
gcc -O1 -DJS_TEST -w -I../../kernel hote.c ../../kernel/js.c ../../kernel/regex.c -o /tmp/btos-js || exit 1
for t in base avance; do
  /tmp/btos-js $t.js > /tmp/btos.txt 2>&1
  node $t.js > /tmp/node.txt 2>&1
  if diff -q /tmp/btos.txt /tmp/node.txt > /dev/null; then echo "$t : identique à Node.js"; else echo "$t : DIFFÉRENCES"; diff /tmp/btos.txt /tmp/node.txt; fi
done
# L'examen et les suspensions n'ont pas besoin de Node.js.
python3 examen.py /tmp/btos-js
/tmp/btos-js suspensions.js | grep -E "ECHEC|ERREUR" || echo "suspensions : tout va bien"
