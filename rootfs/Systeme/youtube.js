// BTOS — affichage de YouTube.
// Ce script est exécuté par le moteur JavaScript de BTOS juste après les données que YouTube
// place dans sa page (ytInitialData, ytInitialPlayerResponse). Il construit une page simple
// avec les vraies vidéos : recherche, miniatures, titres, chaînes, page de vidéo.

function txt(t) {
  if (!t) return "";
  if (typeof t === "string") return t;
  if (t.simpleText) return t.simpleText;
  if (t.content) return t.content;
  if (t.runs) return t.runs.map(r => r.text || "").join("");
  return "";
}

function esc(s) {
  return String(s).split("&").join("&amp;").split("<").join("&lt;").split(">").join("&gt;").split('"').join("&quot;");
}

function groupe(n) {                       // 1234567 -> "1 234 567"
  const s = String(n);
  let out = "";
  for (let i = 0; i < s.length; i++) {
    if (i && (s.length - i) % 3 === 0) out += " ";
    out += s[i];
  }
  return out;
}

function duree(sec) {
  sec = Number(sec) || 0;
  const h = Math.floor(sec / 3600), m = Math.floor(sec / 60) % 60, s = sec % 60;
  const ss = (s < 10 ? "0" : "") + s;
  if (h) return h + ":" + (m < 10 ? "0" : "") + m + ":" + ss;
  return m + ":" + ss;
}

// cherche la première valeur d'une clé dans un objet (parcours sans récursion)
function trouve(racine, cle, limite) {
  const pile = [racine];
  let n = 0;
  while (pile.length && n++ < (limite || 2000)) {
    const o = pile.pop();
    if (!o || typeof o !== "object") continue;
    if (!Array.isArray(o) && o[cle] !== undefined) return o[cle];
    const ks = Object.keys(o);
    for (let i = ks.length - 1; i >= 0; i--) pile.push(o[ks[i]]);
  }
  return undefined;
}

// récupère toutes les vidéos d'une réponse YouTube, dans l'ordre de la page
function videos(racine) {
  const res = [], vu = {}, pile = [racine];
  let n = 0;
  while (pile.length && n++ < 300000 && res.length < 40) {
    const o = pile.pop();
    if (!o || typeof o !== "object") continue;
    if (Array.isArray(o)) { for (let i = o.length - 1; i >= 0; i--) pile.push(o[i]); continue; }
    const v = o.videoRenderer || o.compactVideoRenderer || o.gridVideoRenderer;
    if (v && v.videoId) {
      if (!vu[v.videoId]) {
        vu[v.videoId] = 1;
        res.push({ id: v.videoId, titre: txt(v.title), chaine: txt(v.ownerText || v.longBylineText || v.shortBylineText),
                   vues: txt(v.shortViewCountText || v.viewCountText), date: txt(v.publishedTimeText), duree: txt(v.lengthText) });
      }
      continue;
    }
    const l = o.lockupViewModel;                          // format récent de YouTube
    if (l && l.contentId && String(l.contentType || "").indexOf("VIDEO") >= 0) {
      if (!vu[l.contentId]) {
        vu[l.contentId] = 1;
        const meta = (l.metadata && l.metadata.lockupMetadataViewModel) || {};
        const lignes = (meta.metadata && meta.metadata.contentMetadataViewModel && meta.metadata.contentMetadataViewModel.metadataRows) || [];
        const parts = lignes.map(r => (r.metadataParts || []).map(p => txt(p.text)).join(" · "));
        const badge = trouve(l.contentImage, "thumbnailBadgeViewModel", 400);
        res.push({ id: l.contentId, titre: txt(meta.title), chaine: parts[0] || "", vues: parts.slice(1).join(" · "),
                   date: "", duree: badge ? txt(badge.text) : "" });
      }
      continue;
    }
    const ks = Object.keys(o);
    for (let i = ks.length - 1; i >= 0; i--) pile.push(o[ks[i]]);
  }
  return res;
}

function carte(v, largeur) {
  const h = Math.round(largeur * 9 / 16);
  const infos = [v.chaine, v.vues, v.date, v.duree].filter(x => x).map(esc).join(" · ");
  return `<p><a href="/watch?v=${esc(v.id)}"><img src="https://i.ytimg.com/vi/${esc(v.id)}/mqdefault.jpg" width="${largeur}" height="${h}"></a><br>` +
         `<a href="/watch?v=${esc(v.id)}"><b>${esc(v.titre || "(sans titre)")}</b></a><br>${infos}</p>`;
}

const recherches = ["musique", "jeux vidéo", "Minecraft", "actualités", "science", "cuisine", "football", "documentaires"];
let page = "";
const donnees = typeof ytInitialData !== "undefined" ? ytInitialData : null;
const lecteur = typeof ytInitialPlayerResponse !== "undefined" ? ytInitialPlayerResponse : null;
const details = lecteur && lecteur.videoDetails;

if (details) {
  // ---------- page d'une vidéo ----------
  page += `<title>${esc(details.title)} - YouTube</title>`;
  page += `<h1>${esc(details.title)}</h1>`;
  page += `<p><img src="https://i.ytimg.com/vi/${esc(details.videoId)}/hqdefault.jpg" width="480" height="360"></p>`;
  page += `<p><b>${esc(details.author || "")}</b> · ${groupe(details.viewCount || 0)} vues · ${duree(details.lengthSeconds)}</p>`;
  page += `<p>La lecture de la vidéo n'est pas encore possible dans BTOS : il faut d'abord un décodeur vidéo (prochaine grande étape).</p>`;
  if (details.shortDescription) {
    page += `<h2>Description</h2><p>${esc(details.shortDescription).split("\n").join("<br>")}</p>`;
  }
  const suite = donnees ? videos(donnees).filter(v => v.id !== details.videoId) : [];
  if (suite.length) {
    page += `<h2>Vidéos suggérées</h2>`;
    for (const v of suite.slice(0, 12)) page += carte(v, 240);
  }
} else {
  // ---------- accueil ou recherche ----------
  const liste = donnees ? videos(donnees) : [];
  const requete = trouve(donnees, "originalQuery", 50) || "";
  page += `<title>${requete ? esc(requete) + " - " : ""}YouTube</title>`;
  page += `<h1>YouTube</h1>`;
  page += `<p>Affiché par le moteur JavaScript de BTOS à partir des vraies données de YouTube. ` +
          `Pour chercher, tapez vos mots-clés dans la barre d'adresse.</p>`;
  if (liste.length) {
    page += `<h2>${requete ? "Résultats pour « " + esc(requete) + " »" : "Vidéos"}</h2>`;
    for (const v of liste.slice(0, 20)) page += carte(v, 320);
  } else {
    page += `<p>Sans compte, la page d'accueil de YouTube ne propose plus de vidéos : commencez par une recherche.</p>`;
  }
  page += `<h2>Idées de recherche</h2><ul>`;
  for (const r of recherches) page += `<li><a href="/results?search_query=${encodeURIComponent(r)}">${esc(r)}</a></li>`;
  page += `</ul>`;
}

document.write(page);
