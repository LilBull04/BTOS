#!/bin/sh
# BTOS — installe puis démarre la passerelle YouTube sur le PC.
#
# Usage : sh tools/passerelle-youtube.sh
#
# Le navigateur de BTOS passe par cette passerelle pour youtube.com : yt-dlp (sur le PC) gère YouTube,
# ffmpeg convertit la vidéo en flux « BTV1 » que BTOS lit lui-même (images JPEG + son PCM).
# La passerelle n'écoute que sur ce PC (127.0.0.1:8090) ; QEMU y accède par l'adresse 10.0.2.2.

DIR="$(cd "$(dirname "$0")" && pwd)"
BIN="$HOME/.local/bin"
mkdir -p "$BIN"
export PATH="$BIN:$HOME/.deno/bin:$PATH"

demander() {   # demander "question" -> vrai si oui
  printf "%s [o/N] " "$1"
  read rep
  case "$rep" in o|O|oui|Oui) return 0 ;; *) return 1 ;; esac
}

echo "== 1/4 ffmpeg =="
if ! command -v ffmpeg >/dev/null 2>&1; then
  echo "ffmpeg n'est pas installé (ton mot de passe va être demandé)."
  sudo apt install -y ffmpeg || { echo "Échec de l'installation de ffmpeg."; exit 1; }
fi

echo "== 2/4 yt-dlp =="
if ! command -v yt-dlp >/dev/null 2>&1; then
  echo "Téléchargement de yt-dlp dans $BIN..."
  curl -fL -o "$BIN/yt-dlp" https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp || exit 1
  chmod +x "$BIN/yt-dlp"
fi

echo "== 3/4 moteur JavaScript pour yt-dlp (deno) =="
if ! command -v deno >/dev/null 2>&1; then
  echo "YouTube impose maintenant un moteur JavaScript à yt-dlp (deno)."
  echo "Installation officielle : curl -fsSL https://deno.land/install.sh | sh"
  if demander "L'installer maintenant ?"; then
    curl -fsSL https://deno.land/install.sh | sh -s -- -y || echo "(deno non installé : certaines vidéos risquent de ne pas se lire)"
  else
    echo "(deno non installé : certaines vidéos risquent de ne pas se lire)"
  fi
fi

echo "== 4/4 mise à jour de yt-dlp et démarrage =="
yt-dlp -U >/dev/null 2>&1 || true
if curl -s --max-time 2 http://127.0.0.1:8090/ping 2>/dev/null | grep -q BTOS; then
  echo "La passerelle tourne déjà sur 127.0.0.1:8090."
  exit 0
fi
exec python3 "$DIR/passerelle-youtube.py"
