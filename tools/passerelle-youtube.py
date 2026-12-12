#!/usr/bin/env python3
"""BTOS — passerelle YouTube.

Tourne sur le PC (hôte de QEMU). BTOS la joint à l'adresse 10.0.2.2:8090.
yt-dlp s'occupe de YouTube (protections, signatures), ffmpeg convertit la vidéo
dans un format très simple que BTOS sait lire tout seul :

  flux « BTV1 » = en-tête + paquets entrelacés
    en-tête : b"BTV1" largeur(u16) hauteur(u16) fps*100(u16) frequence_audio(u32) duree_ms(u32) debut_ms(u32)
    paquet  : type(1 octet : V, A ou E) horodatage_ms(u32) longueur(u32) données
              V = une image JPEG baseline, A = son PCM 16 bits stéréo, E = fin
  (entiers en petit-boutiste)

Pages servies (HTML simple, lisible par le navigateur de BTOS) :
  /                       accueil
  /results?search_query=  recherche
  /watch?v=ID             page de la vidéo avec le lecteur
  /thumb?v=ID             miniature JPEG
  /stream?v=ID&...        flux vidéo BTV1
Seuls la bibliothèque standard de Python, yt-dlp et ffmpeg sont nécessaires.
"""
import html, json, os, queue, shutil, struct, subprocess, sys, threading, time, urllib.parse, urllib.request
from concurrent.futures import ThreadPoolExecutor
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(os.environ.get("BTOS_PASSERELLE_PORT", "8090"))
YTDLP = os.environ.get("YTDLP", shutil.which("yt-dlp") or os.path.expanduser("~/.local/bin/yt-dlp"))
FFMPEG = os.environ.get("FFMPEG", shutil.which("ffmpeg") or "ffmpeg")
THUMB_URL = os.environ.get("BTOS_THUMB_URL", "https://i.ytimg.com/vi/{id}/mqdefault.jpg")
QUALITES = {  # largeur, images/s, qualité JPEG (2 = meilleure, 31 = pire)
    "basse": (320, 12, 7),
    "moyenne": (480, 15, 5),
    "haute": (640, 20, 4),
}
cache_infos, cache_miniatures = {}, {}
verrou = threading.Lock()
pool = ThreadPoolExecutor(6)


def journal(*a):
    print(time.strftime("[%H:%M:%S]"), *a, flush=True)


def ytdlp(args, timeout=90):
    r = subprocess.run([YTDLP, "--no-warnings", "--ignore-config", *args],
                       capture_output=True, text=True, timeout=timeout)
    if r.returncode != 0:
        raise RuntimeError((r.stderr or "yt-dlp a échoué").strip().splitlines()[-1][:300])
    return r.stdout


def recherche(q, n=18):
    out = ytdlp(["--flat-playlist", "-J", f"ytsearch{n}:{q}"])
    res = []
    for e in json.loads(out).get("entries") or []:
        if not e or not e.get("id") or len(e["id"]) != 11:
            continue
        res.append(e)
    return res


def infos(vid):
    with verrou:
        c = cache_infos.get(vid)
        if c and time.time() - c[0] < 3 * 3600:
            return c[1]
    fmt = "18/b[height<=480][vcodec!=none][acodec!=none]/bv*[height<=480]+ba/b"
    data = json.loads(ytdlp(["-j", "--no-playlist", "-f", fmt, f"https://www.youtube.com/watch?v={vid}"]))
    with verrou:
        cache_infos[vid] = (time.time(), data)
    return data


def miniature(vid):
    with verrou:
        if vid in cache_miniatures:
            return cache_miniatures[vid]
    try:
        req = urllib.request.Request(THUMB_URL.format(id=vid), headers={"User-Agent": "Mozilla/5.0"})
        brut = urllib.request.urlopen(req, timeout=15).read()
        # ré-encodage en JPEG « baseline » 320x180 : le décodeur de BTOS le lit à coup sûr
        r = subprocess.run([FFMPEG, "-nostdin", "-loglevel", "error", "-i", "pipe:0", "-vf", "scale=320:180",
                            "-q:v", "4", "-pix_fmt", "yuvj420p", "-f", "mjpeg", "pipe:1"],
                           input=brut, capture_output=True, timeout=20)
        jpg = r.stdout if r.returncode == 0 and r.stdout[:2] == b"\xff\xd8" else None
    except Exception as e:
        journal("miniature", vid, e)
        jpg = None
    with verrou:
        cache_miniatures[vid] = jpg
    return jpg


# ------------------------------------------------------------------ pages HTML
def esc(s):
    return html.escape(str(s or ""), quote=True)


def duree(s):
    if not s:
        return ""
    s = int(s)
    h, m, sec = s // 3600, s // 60 % 60, s % 60
    return f"{h}:{m:02}:{sec:02}" if h else f"{m}:{sec:02}"


def vues(n):
    if n is None:
        return ""
    if n >= 1_000_000_000:
        return f"{n / 1e9:.1f} Md de vues".replace(".", ",")
    if n >= 1_000_000:
        return f"{n / 1e6:.1f} M de vues".replace(".", ",")
    if n >= 1000:
        return f"{n // 1000} k vues"
    return f"{n} vues"


def entete(titre, hote, q=""):
    cats = ["Musique", "Jeux vidéo", "Actualités", "Sport", "Science", "Humour", "Cuisine"]
    liens = " · ".join(f'<a href="https://www.youtube.com/results?search_query={urllib.parse.quote(c)}">{c}</a>' for c in cats)
    return (f"<title>{esc(titre)}</title><h1>YouTube</h1>"
            f"<p>{liens}</p>"
            "<p>Pour chercher : tapez <b>yt</b> puis vos mots dans la barre d'adresse (exemple : <b>yt minecraft</b>).</p><hr>")


def liste(entrees, hote):
    vids = [e["id"] for e in entrees]
    list(pool.map(miniature, vids))           # miniatures préparées en parallèle
    h = []
    for e in entrees:
        u = f"https://www.youtube.com/watch?v={e['id']}"
        meta = " · ".join(x for x in [esc(e.get("channel") or e.get("uploader")), vues(e.get("view_count")), duree(e.get("duration"))] if x)
        h.append(f'<p><a href="{u}"><img src="http://{hote}/thumb?v={e["id"]}" width="320" height="180" alt="miniature"></a><br>'
                 f'<a href="{u}"><b>{esc(e.get("title"))}</b></a><br>{meta}</p>')
    return "".join(h) or "<p>Aucun résultat.</p>"


def page_recherche(q, hote):
    return entete(f"{q} - YouTube", hote) + f"<h2>Résultats pour « {esc(q)} »</h2>" + liste(recherche(q), hote)


def page_accueil(hote):
    return entete("YouTube", hote) + "<h2>À la une</h2>" + liste(recherche("tendances france", 12), hote)


def page_video(vid, q, hote):
    fut_info = pool.submit(infos, vid)
    d = fut_info.result()
    autres = []
    try:
        if d.get("channel"):
            autres = [e for e in recherche(d["channel"], 7) if e["id"] != vid][:6]
    except Exception:
        pass
    if q not in QUALITES:
        q = "moyenne"
    w = QUALITES[q][0]
    hq = w * 9 // 16
    desc = esc(d.get("description") or "").replace("\n", "<br>")
    date = d.get("upload_date") or ""
    if len(date) == 8:
        date = f"{date[6:]}/{date[4:6]}/{date[:4]}"
    qual = " · ".join(f'<a href="https://www.youtube.com/watch?v={vid}&amp;q={k}">{"<b>" + k + "</b>" if k == q else k}</a>' for k in QUALITES)
    return (entete(f"{d.get('title')} - YouTube", hote)
            + f'<video src="http://{hote}/stream?v={vid}&amp;q={q}" width="{max(640, w)}" height="{max(360, hq)}" '
              f'data-duree="{int(d.get("duration") or 0)}"></video>'
            + f"<h2>{esc(d.get('title'))}</h2>"
            + f"<p><b>{esc(d.get('channel') or d.get('uploader'))}</b> · {vues(d.get('view_count'))} · {date}</p>"
            + f"<p>Qualité : {qual}. Cliquez sur la vidéo pour la mettre en pause, sur la barre pour avancer.</p>"
            + f"<h2>Description</h2><p>{desc}</p>"
            + (f"<h2>Plus de vidéos de {esc(d.get('channel'))}</h2>" + liste(autres, hote) if autres else ""))


# ------------------------------------------------------------------ données pour la vue YouTube de BTOS
# Format texte très simple (BTOS n'a pas d'analyseur JSON dans le noyau) :
#   première ligne « BTYT1 », puis une ligne par élément, champs séparés par des tabulations :
#   T titre_page | Q recherche | V id titre chaîne vues durée | P url_flux largeur hauteur durée_s
#   I id titre chaîne vues date qualité | D ligne_de_description


# caractères absents des polices de BTOS : remplacés, ou retirés (émojis, symboles)
REMPLACE = {"€": "EUR", "…": "...", "’": "'", "‘": "'", "“": '"', "”": '"', "–": "-", "—": "-", "•": "-", "\u00a0": " "}


def nettoie(t):
    out = []
    for ch in t:
        if ch in REMPLACE:
            out.append(REMPLACE[ch])
        elif ord(ch) > 0xFFFF or 0x2190 <= ord(ch) <= 0x2BFF or ord(ch) in (0x200D, 0xFE0F, 0x20E3):
            continue
        else:
            out.append(ch)
    return "".join(out).strip() if len(out) != len(t) else "".join(out)


def champ(x):
    return nettoie(str(x if x is not None else "")).replace("\t", " ").replace("\r", " ").replace("\n", " ")


def ligne(*champs):
    return "\t".join(champ(c) for c in champs) + "\n"


def api_cartes(entrees):
    list(pool.map(miniature, [e["id"] for e in entrees]))      # miniatures préparées en parallèle
    return "".join(ligne("V", e["id"], e.get("title"), e.get("channel") or e.get("uploader"),
                         vues(e.get("view_count")), duree(e.get("duration"))) for e in entrees)


def api(chemin, a, hote):
    if chemin == "/results":
        q = a.get("search_query", "") or "tendances"
        return "BTYT1\n" + ligne("T", f"{q} - YouTube") + ligne("Q", q) + api_cartes(recherche(q, 16))
    if chemin == "/watch" and a.get("v"):
        vid, q = a["v"], a.get("q", "moyenne")
        if q not in QUALITES:
            q = "moyenne"
        d = infos(vid)
        autres = []
        try:
            if d.get("channel"):
                autres = [e for e in recherche(d["channel"], 11) if e["id"] != vid][:10]
        except Exception:
            pass
        w = QUALITES[q][0]
        date = d.get("upload_date") or ""
        if len(date) == 8:
            date = f"{date[6:]}/{date[4:6]}/{date[:4]}"
        out = ("BTYT1\n" + ligne("T", f"{d.get('title')} - YouTube")
               + ligne("P", f"http://{hote}/stream?v={vid}&q={q}", max(640, w), max(360, w * 9 // 16), int(d.get("duration") or 0))
               + ligne("I", vid, d.get("title"), d.get("channel") or d.get("uploader"), vues(d.get("view_count")), date, q))
        for l in (d.get("description") or "").splitlines()[:80]:
            out += ligne("D", l)
        return out + api_cartes(autres)
    return "BTYT1\n" + ligne("T", "YouTube") + ligne("Q", "") + api_cartes(recherche("tendances france", 16))


# ------------------------------------------------------------------ flux vidéo
def flux(sortie, vid, q, ar, debut):
    d = infos(vid)
    largeur, fps, qj = QUALITES.get(q, QUALITES["moyenne"])
    fmts = d.get("requested_formats") or [d]
    entrees = []
    for f in fmts:
        hdr = "".join(f"{k}: {v}\r\n" for k, v in (f.get("http_headers") or d.get("http_headers") or {}).items())
        if debut:
            entrees += ["-ss", str(debut)]
        if hdr:
            entrees += ["-headers", hdr]
        entrees += ["-i", f["url"]]
    iv = next((i for i, f in enumerate(fmts) if f.get("vcodec") not in (None, "none")), 0)
    ia = next((i for i, f in enumerate(fmts) if f.get("acodec") not in (None, "none")), None)
    if ia is None:
        ar = 0
    rv, wv = os.pipe()
    ra, wa = os.pipe() if ar else (None, None)
    cmd = [FFMPEG, "-nostdin", "-loglevel", "error", *entrees,
           "-map", f"{iv}:v:0", "-vf", f"scale={largeur}:-2:flags=bilinear,fps={fps}",
           "-c:v", "mjpeg", "-q:v", str(qj), "-pix_fmt", "yuvj420p", "-f", "mjpeg", f"pipe:{wv}"]
    if ar:
        cmd += ["-map", f"{ia}:a:0", "-ac", "2", "-ar", str(ar), "-f", "s16le", f"pipe:{wa}"]
    fds = (wv, wa) if ar else (wv,)
    proc = subprocess.Popen(cmd, pass_fds=fds)
    for f in fds:
        os.close(f)
    qv, qa = queue.Queue(90), queue.Queue(90)
    hauteur = [0]

    def lire_video():
        tampon, n = b"", 0
        with os.fdopen(rv, "rb", 0) as f:
            while True:
                bloc = f.read(65536)
                if not bloc:
                    break
                tampon += bloc
                while True:
                    fin = tampon.find(b"\xff\xd9")
                    if fin < 0:
                        break
                    img, tampon = tampon[:fin + 2], tampon[fin + 2:]
                    dbt = img.find(b"\xff\xd8")
                    if dbt < 0:
                        continue
                    img = img[dbt:]
                    if not hauteur[0]:
                        i = img.find(b"\xff\xc0")
                        if i > 0:
                            hauteur[0] = struct.unpack(">H", img[i + 5:i + 7])[0]
                    qv.put((n * 1000 // fps, b"V", img))
                    n += 1
        qv.put(None)

    def lire_audio():
        taille = ar // 20 * 4                # 50 ms
        total = 0
        with os.fdopen(ra, "rb", 0) as f:
            tampon = b""
            while True:
                bloc = f.read(taille - len(tampon))
                if not bloc:
                    break
                tampon += bloc
                if len(tampon) == taille:
                    qa.put((total * 1000 // ar, b"A", tampon))
                    total += taille // 4
                    tampon = b""
        qa.put(None)

    threading.Thread(target=lire_video, daemon=True).start()
    if ar:
        threading.Thread(target=lire_audio, daemon=True).start()
    try:
        tv = qv.get()
        ta = qa.get() if ar else None
        h = hauteur[0] or largeur * 9 // 16
        sortie.write(b"BTV1" + struct.pack("<HHHIII", largeur, h, fps * 100, ar,
                                           int((d.get("duration") or 0) * 1000), int(debut * 1000)))
        while tv is not None or ta is not None:
            if ta is None or (tv is not None and tv[0] <= ta[0]):
                p, tv = tv, qv.get()
            else:
                p, ta = ta, qa.get()
            sortie.write(p[1] + struct.pack("<II", p[0], len(p[2])) + p[2])
        sortie.write(b"E" + struct.pack("<II", 0, 0))
        sortie.flush()
    finally:
        proc.kill()
        proc.wait()


class Gestion(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, fmt, *a):
        journal(self.address_string(), fmt % a)

    def envoyer(self, code, ctype, corps):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(corps)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(corps)

    def do_GET(self):
        u = urllib.parse.urlsplit(self.path)
        a = {k: v[0] for k, v in urllib.parse.parse_qs(u.query).items()}
        hote = self.headers.get("Host") or f"10.0.2.2:{PORT}"
        try:
            if u.path == "/ping":
                return self.envoyer(200, "text/plain", b"BTOS-passerelle 1")
            if u.path.startswith("/api/"):
                return self.envoyer(200, "text/plain; charset=utf-8", api(u.path[4:], a, hote).encode())
            if u.path == "/thumb":
                jpg = miniature(a.get("v", ""))
                return self.envoyer(200, "image/jpeg", jpg) if jpg else self.envoyer(404, "text/plain", b"pas de miniature")
            if u.path == "/stream":
                self.send_response(200)
                self.send_header("Content-Type", "application/x-btos-video")
                self.end_headers()
                ar = int(a.get("ar", "0") or 0)
                ar = ar if ar in (0, 8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000) else 48000
                return flux(self.wfile, a.get("v", ""), a.get("q", "moyenne"), ar, max(0, int(float(a.get("t", "0") or 0))))
            if u.path == "/results":
                corps = page_recherche(a.get("search_query", "") or "tendances", hote)
            elif u.path == "/watch" and a.get("v"):
                corps = page_video(a["v"], a.get("q", "moyenne"), hote)
            else:
                corps = page_accueil(hote)
            self.envoyer(200, "text/html; charset=utf-8", corps.encode())
        except (BrokenPipeError, ConnectionResetError):
            pass
        except Exception as e:
            journal("erreur :", e)
            try:
                self.envoyer(502, "text/html; charset=utf-8",
                             (f"<title>Erreur YouTube</title><h1>La passerelle n'a pas pu joindre YouTube</h1>"
                              f"<p>{esc(e)}</p><p>Essayez de mettre à jour yt-dlp sur le PC : <b>yt-dlp -U</b></p>").encode())
            except Exception:
                pass


if __name__ == "__main__":
    if not os.path.exists(YTDLP) and not shutil.which(YTDLP):
        sys.exit("yt-dlp est introuvable (lancez tools/passerelle-youtube.sh pour l'installer)")
    adresse = os.environ.get("BTOS_PASSERELLE_ADRESSE", "127.0.0.1")
    journal(f"Passerelle YouTube de BTOS prête sur {adresse}:{PORT} (BTOS la voit en 10.0.2.2:{PORT})")
    ThreadingHTTPServer((adresse, PORT), Gestion).serve_forever()
