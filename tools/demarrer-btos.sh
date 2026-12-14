#!/bin/sh
# BTOS — démarrage sans terminal (utilisé par l'icône « BTOS » du PC).
# S'assure que la passerelle YouTube tourne, puis lance la dernière image BTOS dans QEMU.
DIR="$(cd "$(dirname "$0")" && pwd)"
export PATH="$HOME/.local/bin:$HOME/.deno/bin:$PATH"

# passerelle YouTube : service automatique s'il est installé, sinon lancée ici en arrière-plan
if ! curl -s --max-time 1 http://127.0.0.1:8090/ping 2>/dev/null | grep -q BTOS; then
  systemctl --user start btos-passerelle.service 2>/dev/null \
    || nohup python3 "$DIR/passerelle-youtube.py" >/tmp/btos-passerelle.log 2>&1 &
fi

# image la plus récente : celle compilée dans le dépôt, ou la dernière BTOS-*.iso de Téléchargements
ISO="$DIR/../build/btos.iso"
DERNIERE="$(ls -1t "$HOME"/Téléchargements/BTOS-*.iso 2>/dev/null | head -1)"
if [ -n "$DERNIERE" ] && { [ ! -f "$ISO" ] || [ "$DERNIERE" -nt "$ISO" ]; }; then ISO="$DERNIERE"; fi
[ -f "$ISO" ] || { notify-send "BTOS" "Aucune image BTOS trouvée." 2>/dev/null; exit 1; }

# son : PulseAudio/PipeWire si disponible, sinon sans son
SON="-audiodev pa,id=son -device AC97,audiodev=son"
pactl info >/dev/null 2>&1 || SON=""

exec qemu-system-i386 -cdrom "$ISO" -m 1G -name BTOS -k fr \
     -nic user,model=rtl8139 -machine accel=kvm:tcg $SON
