#!/bin/sh
# BTOS — installation sur le PC, à faire une seule fois :
#   - yt-dlp (pour YouTube) dans ~/.local/bin ;
#   - la passerelle YouTube en service automatique (démarre à chaque ouverture de session, écoute seulement 127.0.0.1) ;
#   - une icône « BTOS » dans le menu des applications et sur le Bureau.
# Ensuite : double-clic sur l'icône BTOS, puis YouTube dans BTOS. Aucune commande à taper.
# Pour tout retirer : sh tools/installer-pc.sh --retirer
DIR="$(cd "$(dirname "$0")" && pwd)"
SERVICE="$HOME/.config/systemd/user/btos-passerelle.service"
LANCEUR="$HOME/.local/share/applications/btos.desktop"
BUREAU="$(xdg-user-dir DESKTOP 2>/dev/null || echo "$HOME/Bureau")"

if [ "$1" = "--retirer" ]; then
  systemctl --user disable --now btos-passerelle.service 2>/dev/null
  rm -f "$SERVICE" "$LANCEUR" "$BUREAU/btos.desktop"
  systemctl --user daemon-reload 2>/dev/null
  echo "Service et icônes BTOS retirés."
  exit 0
fi

mkdir -p "$HOME/.local/bin" "$(dirname "$SERVICE")" "$(dirname "$LANCEUR")"

if [ ! -x "$HOME/.local/bin/yt-dlp" ] && ! command -v yt-dlp >/dev/null 2>&1; then
  echo "Téléchargement de yt-dlp..."
  curl -fL -o "$HOME/.local/bin/yt-dlp" https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp \
    && chmod +x "$HOME/.local/bin/yt-dlp"
fi
command -v ffmpeg >/dev/null 2>&1 || echo "Attention : ffmpeg manque (sudo apt install ffmpeg) ; les vidéos ne se liront pas."

cat > "$SERVICE" <<EOF
[Unit]
Description=Passerelle YouTube de BTOS (yt-dlp + ffmpeg, 127.0.0.1:8090)

[Service]
Environment=PATH=%h/.local/bin:%h/.deno/bin:/usr/local/bin:/usr/bin:/bin
ExecStartPre=-%h/.local/bin/yt-dlp -U
ExecStart=/usr/bin/python3 $DIR/passerelle-youtube.py
Restart=on-failure
RestartSec=5

[Install]
WantedBy=default.target
EOF
systemctl --user daemon-reload
systemctl --user enable --now btos-passerelle.service

cat > "$LANCEUR" <<EOF
[Desktop Entry]
Type=Application
Name=BTOS
Comment=Lancer BTOS (avec YouTube)
Exec=sh "$DIR/demarrer-btos.sh"
Icon=computer
Terminal=false
Categories=System;Emulator;
EOF
chmod +x "$LANCEUR"
if [ -d "$BUREAU" ]; then
  cp "$LANCEUR" "$BUREAU/btos.desktop"
  chmod +x "$BUREAU/btos.desktop"
  gio set "$BUREAU/btos.desktop" metadata::trusted true 2>/dev/null
fi

sleep 2
if curl -s --max-time 2 http://127.0.0.1:8090/ping | grep -q BTOS; then
  echo "C'est prêt : la passerelle YouTube tourne et démarrera toute seule."
else
  echo "La passerelle ne répond pas encore : voir « journalctl --user -u btos-passerelle »."
fi
echo "Lance BTOS avec l'icône « BTOS » (Bureau ou menu des applications)."
