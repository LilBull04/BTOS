#!/bin/sh
# BTOS — installe ce qu'il faut sur ce PC puis démarre BTOS avec BTIA (IA locale) et la passerelle YouTube.
# Usage : sh tools/lancer-btos.sh [modèle-ia]
DIR="$(cd "$(dirname "$0")" && pwd)"
ISO="$DIR/../build/btos.iso"
[ -f "$ISO" ] || ISO="$(ls -1 "$HOME"/Téléchargements/BTOS-*.iso 2>/dev/null | sort -V | tail -1)"
[ -n "$ISO" ] && [ -f "$ISO" ] || { echo "Aucune image BTOS trouvée (faites « make » d'abord)."; exit 1; }
MODELE="${1:-qwen2.5:7b}"

echo "== 1/5 Outils (QEMU) =="
if ! command -v qemu-system-i386 >/dev/null 2>&1; then
  echo "Installation de QEMU (ton mot de passe va être demandé)..."
  sudo apt install -y qemu-system-x86 || exit 1
fi

echo "== 2/5 IA locale (Ollama + modèle $MODELE) =="
sh "$DIR/ia-locale.sh" "$MODELE" || echo "(BTIA ne sera pas disponible, BTOS démarre quand même)"

echo "== 3/5 Passerelle YouTube (yt-dlp + ffmpeg) =="
if command -v ffmpeg >/dev/null 2>&1 && { command -v yt-dlp >/dev/null 2>&1 || [ -x "$HOME/.local/bin/yt-dlp" ]; }; then
  sh "$DIR/passerelle-youtube.sh" >/tmp/btos-passerelle.log 2>&1 &
  echo "Passerelle lancée en arrière-plan (journal : /tmp/btos-passerelle.log)."
else
  echo "Première installation : lancez une fois « sh tools/passerelle-youtube.sh » (il pose des questions)."
fi

echo "== 4/5 Chrome distant (facultatif) =="
if command -v Xvfb >/dev/null 2>&1 && command -v x11vnc >/dev/null 2>&1; then
  sh "$DIR/chrome-distant.sh" >/tmp/btos-chrome-distant.log 2>&1 &
  echo "Chrome distant lancé en arrière-plan."
else
  echo "Ignoré (pour l'activer : sudo apt install xvfb x11vnc)."
fi

echo "== 5/5 Démarrage de $ISO =="
exec qemu-system-i386 -cdrom "$ISO" -m 1G -nic user,model=rtl8139 -name BTOS \
     -machine accel=kvm:tcg -audiodev pa,id=son -device AC97,audiodev=son
