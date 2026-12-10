#!/bin/sh
# BTOS — lance un vrai navigateur (Chrome ou Chromium) sur un écran virtuel du PC,
# et le partage en VNC pour l'application « Écran distant » de BTOS.
#
# Usage : ./tools/chrome-distant.sh [adresse]      (par défaut : https://www.youtube.com)
# Puis, dans BTOS (lancé avec « make run ») : double-clic sur « Chrome distant ».
#
# Sécurité : le partage écoute uniquement sur 127.0.0.1 (ce PC). QEMU y accède par
# l'adresse 10.0.2.2 ; les autres machines du réseau ne peuvent pas s'y connecter.
# Arrêt : Ctrl+C dans ce terminal.

URL="${1:-https://www.youtube.com}"
ECRAN=":57"
TAILLE="980x620"
PORT=5905

for p in Xvfb x11vnc; do
  command -v "$p" >/dev/null 2>&1 || { echo "Il manque $p. Installe-le avec : sudo apt install xvfb x11vnc"; exit 1; }
done
NAV=""
for p in google-chrome google-chrome-stable chromium chromium-browser; do
  command -v "$p" >/dev/null 2>&1 && { NAV="$p"; break; }
done
[ -n "$NAV" ] || { echo "Aucun Chrome/Chromium trouvé. Installe-le (par exemple : sudo apt install chromium)."; exit 1; }

PROFIL="${XDG_CACHE_HOME:-$HOME/.cache}/btos-chrome-distant"
mkdir -p "$PROFIL"

echo "Écran virtuel $ECRAN ($TAILLE), navigateur : $NAV"
Xvfb "$ECRAN" -screen 0 "${TAILLE}x24" -nolisten tcp &
PID_X=$!
sleep 1
DISPLAY="$ECRAN" "$NAV" --user-data-dir="$PROFIL" --no-first-run --no-default-browser-check \
  --window-position=0,0 --window-size="$(echo $TAILLE | tr x ,)" --kiosk --lang=fr "$URL" >/dev/null 2>&1 &
PID_NAV=$!
x11vnc -display "$ECRAN" -localhost -rfbport "$PORT" -forever -shared -nopw -quiet -noxdamage &
PID_VNC=$!

trap 'kill $PID_VNC $PID_NAV $PID_X 2>/dev/null; exit 0' INT TERM
echo
echo "Prêt. Dans BTOS : double-clic sur « Chrome distant » (ou commande « distant » dans le Terminal)."
echo "Ctrl+C pour tout arrêter."
wait $PID_VNC
kill $PID_NAV $PID_X 2>/dev/null
