#!/bin/sh
# BTOS — installe et démarre une IA locale sur le PC (Ollama), utilisée par l'« Assistant IA » de BTOS.
#
# Usage : sh tools/ia-locale.sh [modèle]
#   modèle par défaut : llama3.2:3b (≈ 2 Go, rapide, correct en français)
#   autres idées      : mistral (≈ 4 Go, très bon en français), qwen2.5:7b, gemma3:4b
#
# L'IA écoute uniquement sur ce PC (127.0.0.1:11434). QEMU y accède par l'adresse 10.0.2.2 :
# rien ne part sur Internet pendant les discussions (seul le téléchargement du modèle utilise le réseau).

MODELE="${1:-llama3.2:3b}"

if ! command -v ollama >/dev/null 2>&1; then
  echo "Ollama n'est pas installé."
  echo "Installation officielle : curl -fsSL https://ollama.com/install.sh | sh"
  printf "L'installer maintenant ? [o/N] "
  read rep
  case "$rep" in
    o|O|oui) curl -fsSL https://ollama.com/install.sh | sh || exit 1 ;;
    *) echo "Annulé."; exit 1 ;;
  esac
fi

if ! curl -s http://127.0.0.1:11434/api/tags >/dev/null 2>&1; then
  echo "Démarrage du serveur Ollama..."
  ollama serve >/dev/null 2>&1 &
  for i in 1 2 3 4 5 6 7 8 9 10; do
    sleep 1
    curl -s http://127.0.0.1:11434/api/tags >/dev/null 2>&1 && break
  done
fi
curl -s http://127.0.0.1:11434/api/tags >/dev/null 2>&1 || { echo "Le serveur Ollama ne démarre pas."; exit 1; }

echo "Téléchargement du modèle $MODELE (une seule fois)..."
ollama pull "$MODELE" || exit 1

echo
echo "IA locale prête (modèle : $MODELE)."
echo "Dans BTOS : double-clic sur « Assistant IA », ou dans le Terminal : ia ta question"
