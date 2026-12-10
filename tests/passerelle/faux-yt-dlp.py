#!/usr/bin/env python3
"""Imite yt-dlp pour tester la passerelle sans Internet : renvoie une vidéo locale."""
import json, os, sys
VIDEO = os.environ.get("FAUSSE_VIDEO", "/tmp/vid/test.mp4")
a = sys.argv[1:]
cible = a[-1]
if cible.startswith("ytsearch"):
    q = cible.split(":", 1)[1]
    n = int(cible[8:].split(":")[0] or 5)
    ent = [{"id": f"test{i:07d}", "title": f"{q} : vidéo de test n°{i + 1}", "channel": "Chaîne BTOS",
            "view_count": 1234567 * (i + 1), "duration": 40} for i in range(min(n, 6))]
    print(json.dumps({"entries": ent}))
else:
    vid = cible.split("v=")[1]
    print(json.dumps({"id": vid, "title": "Vidéo de test (mire + la 440 Hz)", "channel": "Chaîne BTOS",
                      "view_count": 4242, "duration": 40, "upload_date": "20261210",
                      "description": "Une mire animée et un son de 440 Hz.\nGénérée par ffmpeg pour tester le lecteur de BTOS.",
                      "url": VIDEO, "vcodec": "avc1", "acodec": "mp4a", "http_headers": {}}))
