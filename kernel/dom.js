// Le DOM des pages : ce que les scripts voient et modifient. Chargé seulement pour une page web.
// Les noeuds sont fabriqués par kernel/jsdom.h (lecture du HTML), qui les relit aussi pour l'affichage.
var __sale = false;                              // la page visible a-t-elle changé ?
var __Node = {}, __Element = Object.create(__Node), __Text = Object.create(__Node);
var __DOM = { Element: __Element, Text: __Text };

function __acces(o, nom, lire, ecrire) { Object.defineProperty(o, nom, { get: lire, set: ecrire || function () {} }); }
function __invisible(n) { var t = n.tagName; return t === 'SCRIPT' || t === 'LINK' || t === 'META' || t === 'IFRAME' || t === 'NOSCRIPT' || t === 'STYLE' || t === 'HEAD'; }
function __marquer(n) {
  if (__sale) return;
  while (n) { if (n === document.body) { __sale = true; return; } if (n.nodeType === 1 && __invisible(n)) return; n = n.parentNode; }
}

// ------------------------------------------------------------ arbre
function __detacher(n) {
  var p = n.parentNode;
  if (!p) return;
  var i = p.childNodes.indexOf(n);
  if (i >= 0) p.childNodes.splice(i, 1);
  __marquer(p);
  n.parentNode = null;
}
function __inserer(parent, n, avant) {
  if (typeof n !== 'object' || n === null) n = document.createTextNode('' + n);
  if (n.nodeType === 11) { var l = n.childNodes.slice(); for (var i = 0; i < l.length; i++) __inserer(parent, l[i], avant); return n; }
  if (n === parent || (n.contains && n.contains(parent))) throw new Error('insertion impossible : cycle');
  __detacher(n);
  var k = avant ? parent.childNodes.indexOf(avant) : -1;
  if (k < 0) parent.childNodes.push(n); else parent.childNodes.splice(k, 0, n);
  n.parentNode = parent;
  if (!(n.nodeType === 1 && __invisible(n))) __marquer(parent);
  return n;
}
__Node.appendChild = function (c) { return __inserer(this, c, null); };
__Node.insertBefore = function (c, r) { return __inserer(this, c, r); };
__Node.removeChild = function (c) { if (c && c.parentNode === this) __detacher(c); return c; };
__Node.replaceChild = function (n, ancien) { __inserer(this, n, ancien); __detacher(ancien); return ancien; };
__Node.remove = function () { __detacher(this); };
__Node.append = function () { for (var i = 0; i < arguments.length; i++) __inserer(this, arguments[i], null); };
__Node.prepend = function () { var p = this.childNodes[0]; for (var i = 0; i < arguments.length; i++) __inserer(this, arguments[i], p); };
__Node.before = function () { var p = this.parentNode; if (p) for (var i = 0; i < arguments.length; i++) __inserer(p, arguments[i], this); };
__Node.after = function () { var p = this.parentNode; if (!p) return; var s = this.nextSibling; for (var i = 0; i < arguments.length; i++) __inserer(p, arguments[i], s); };
__Node.replaceWith = function () { var p = this.parentNode; if (!p) return; for (var i = 0; i < arguments.length; i++) __inserer(p, arguments[i], this); __detacher(this); };
__Node.replaceChildren = function () { while (this.childNodes.length) __detacher(this.childNodes[0]); this.append.apply(this, arguments); };
__Node.contains = function (n) { while (n) { if (n === this) return true; n = n.parentNode; } return false; };
__Node.hasChildNodes = function () { return this.childNodes.length > 0; };
function __lignee(n) { var l = []; while (n) { l.unshift(n); n = n.parentNode; } return l; }
__Node.compareDocumentPosition = function (o) {
  if (o === this) return 0;
  var a = __lignee(this), b = __lignee(o), i = 0;
  if (a[0] !== b[0]) return 33;
  while (i < a.length && i < b.length && a[i] === b[i]) i++;
  if (i === a.length) return 20;
  if (i === b.length) return 10;
  var f = a[i - 1].childNodes;
  return f.indexOf(a[i]) < f.indexOf(b[i]) ? 4 : 2;
};
__Node.getRootNode = function () { return __lignee(this)[0]; };
__Node.isEqualNode = function (o) { return o === this || (!!o && __serialiser(o, false) === __serialiser(this, false)); };
__Node.isSameNode = function (o) { return o === this; };
__Node.normalize = __rien;
__Node.cloneNode = function (profond) {
  if (this.nodeType === 3) { var t = document.createTextNode(''); t.__brut = this.__brut; t.__data = this.__data; return t; }
  var c = this.nodeType === 11 ? document.createDocumentFragment() : document.createElement(this.localName);
  if (this.__a) for (var k in this.__a) c.__a[k] = this.__a[k];
  if (profond) for (var i = 0; i < this.childNodes.length; i++) { var f = this.childNodes[i].cloneNode(true); f.parentNode = c; c.childNodes.push(f); }
  return c;
};
function __voisin(n, pas, elements) {
  var p = n.parentNode; if (!p) return null;
  var l = p.childNodes, i = l.indexOf(n);
  for (i += pas; i >= 0 && i < l.length; i += pas) if (!elements || l[i].nodeType === 1) return l[i];
  return null;
}
__acces(__Node, 'firstChild', function () { return this.childNodes[0] || null; });
__acces(__Node, 'lastChild', function () { return this.childNodes[this.childNodes.length - 1] || null; });
__acces(__Node, 'nextSibling', function () { return __voisin(this, 1); });
__acces(__Node, 'previousSibling', function () { return __voisin(this, -1); });
__acces(__Node, 'nextElementSibling', function () { return __voisin(this, 1, true); });
__acces(__Node, 'previousElementSibling', function () { return __voisin(this, -1, true); });
__acces(__Node, 'parentElement', function () { var p = this.parentNode; return p && p.nodeType === 1 ? p : null; });
__acces(__Node, 'children', function () { return this.childNodes.filter(function (c) { return c.nodeType === 1; }); });
__acces(__Node, 'childElementCount', function () { return this.children.length; });
__acces(__Node, 'firstElementChild', function () { var l = this.childNodes; for (var i = 0; i < l.length; i++) if (l[i].nodeType === 1) return l[i]; return null; });
__acces(__Node, 'lastElementChild', function () { var l = this.childNodes; for (var i = l.length - 1; i >= 0; i--) if (l[i].nodeType === 1) return l[i]; return null; });
__acces(__Node, 'ownerDocument', function () { return document; });
__acces(__Node, 'isConnected', function () { var n = this; while (n.parentNode) n = n.parentNode; return n === document; });
__acces(__Node, 'textContent', function () {
  if (this.nodeType === 3) return this.__brut !== null ? __dechiffrer(this.__brut) : this.__data;
  return __texte(this);
}, function (v) {
  if (this.nodeType === 3) { this.__brut = null; this.__data = '' + v; __marquer(this.parentNode); return; }
  while (this.childNodes.length) __detacher(this.childNodes[0]);
  if (v !== null && v !== undefined && v !== '') __inserer(this, document.createTextNode(v), null);
});
function __alias(nom) { __acces(__Text, nom, function () { return this.textContent; }, function (v) { this.textContent = v; }); }
__alias('data'); __alias('nodeValue');
__acces(__Element, 'innerText', function () { return this.textContent; }, function (v) { this.textContent = v; });
var __entites = { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: ' ', eacute: 'é', egrave: 'è', ecirc: 'ê', agrave: 'à', ccedil: 'ç', ugrave: 'ù', ocirc: 'ô', icirc: 'î', copy: '©', laquo: '«', raquo: '»', rsquo: '’', hellip: '…', mdash: '—', ndash: '–', euro: '€' };
function __dechiffrer(t) {
  if (t.indexOf('&') < 0) return t;
  return t.replace(/&(#x?[0-9a-fA-F]+|[a-zA-Z]+);/g, function (m, e) {
    if (e[0] === '#') return String.fromCodePoint(e[1] === 'x' || e[1] === 'X' ? parseInt(e.slice(2), 16) : parseInt(e.slice(1), 10));
    return __entites[e] === undefined ? m : __entites[e];
  });
}

// ------------------------------------------------------------ attributs
__Element.getAttribute = function (n) { var v = this.__a[('' + n).toLowerCase()]; return v === undefined ? null : v; };
__Element.setAttribute = function (n, v) { n = ('' + n).toLowerCase(); this.__a[n] = '' + v; if (n === 'class' || n === 'style' || n === 'href' || n === 'src' || n === 'hidden' || n === 'value' || n === 'alt') __marquer(this); };
__Element.removeAttribute = function (n) { n = ('' + n).toLowerCase(); if (this.__a[n] !== undefined) { delete this.__a[n]; __marquer(this); } };
__Element.hasAttribute = function (n) { return this.__a[('' + n).toLowerCase()] !== undefined; };
__Element.toggleAttribute = function (n, f) { var a = this.hasAttribute(n), v = f === undefined ? !a : !!f; if (v) this.setAttribute(n, ''); else this.removeAttribute(n); return v; };
__Element.getAttributeNames = function () { return Object.keys(this.__a); };
__Element.setAttributeNS = function (ns, n, v) { this.setAttribute(n, v); };
__Element.getAttributeNS = function (ns, n) { return this.getAttribute(n); };
__acces(__Element, 'attributes', function () { var a = this.__a; return Object.keys(a).map(function (k) { return { name: k, value: a[k] }; }); });
function __reflet(propriete, attribut) {
  __acces(__Element, propriete, function () { var v = this.__a[attribut]; return v === undefined ? '' : v; }, function (v) { this.setAttribute(attribut, v); });
}
['id', 'alt', 'title', 'name', 'type', 'rel', 'lang', 'dir', 'target', 'placeholder', 'content', 'action', 'method', 'width', 'height'].forEach(function (n) { __reflet(n, n); });
__reflet('className', 'class'); __reflet('htmlFor', 'for'); __reflet('charset', 'charset');
function __adresse(nom) { __acces(__Element, nom, function () { var v = this.__a[nom]; if (v === undefined) return ''; try { return new URL(v, location.href).href; } catch (e) { return v; } }, function (v) { this.setAttribute(nom, v); }); }
__adresse('href'); __adresse('src');
['protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin'].forEach(function (k) {
  __acces(__Element, k, function () { if (this.__a.href === undefined) return ''; try { return new URL(this.__a.href, location.href)[k]; } catch (e) { return ''; } });
});
__acces(__Element, 'value', function () { if (this.__v !== undefined) return this.__v; var v = this.__a.value; return v === undefined ? (this.tagName === 'TEXTAREA' ? this.textContent : '') : v; }, function (v) { this.__v = '' + v; this.setAttribute('value', v); });
function __drapeau(n) { __acces(__Element, n, function () { return this.__a[n] !== undefined; }, function (v) { if (v) this.setAttribute(n, ''); else this.removeAttribute(n); }); }
__drapeau('checked'); __drapeau('disabled'); __drapeau('hidden'); __drapeau('selected'); __drapeau('readonly'); __drapeau('required'); __drapeau('async'); __drapeau('defer');

function __mots(n) { return (n.__a['class'] || '').split(/\s+/).filter(function (x) { return x; }); }
__acces(__Element, 'classList', function () {
  return this.__cl || (this.__cl = __classes(this));
});
function __classes(n) {
  function poser(m) { n.setAttribute('class', m.join(' ')); }
  var l = {
    add: function () { var m = __mots(n), c = false; for (var i = 0; i < arguments.length; i++) if (m.indexOf('' + arguments[i]) < 0) { m.push('' + arguments[i]); c = true; } if (c) poser(m); },
    remove: function () { var m = __mots(n), avant = m.length; for (var i = 0; i < arguments.length; i++) { var k = m.indexOf('' + arguments[i]); if (k >= 0) m.splice(k, 1); } if (m.length !== avant) poser(m); },
    contains: function (x) { return __mots(n).indexOf('' + x) >= 0; },
    toggle: function (x, f) { var a = l.contains(x), v = f === undefined ? !a : !!f; if (v) l.add(x); else l.remove(x); return v; },
    replace: function (a, b) { if (!l.contains(a)) return false; l.remove(a); l.add(b); return true; },
    item: function (i) { return __mots(n)[i] || null; },
    forEach: function (f) { __mots(n).forEach(f); }
  };
  Object.defineProperty(l, 'length', { get: function () { return __mots(n).length; } });
  Object.defineProperty(l, 'value', { get: function () { return n.__a['class'] || ''; } });
  return l;
}

function __tirets(n) { return n.replace(/[A-Z]/g, function (c) { return '-' + c.toLowerCase(); }); }
function __styles(n) {
  var r = [];
  (n.__a.style || '').split(';').forEach(function (d) { var i = d.indexOf(':'); if (i > 0) r.push([d.slice(0, i).trim().toLowerCase(), d.slice(i + 1).trim()]); });
  return r;
}
function __poserStyle(n, nom, v) {
  var s = __styles(n).filter(function (d) { return d[0] !== nom; });
  if (v !== '' && v !== null && v !== undefined) s.push([nom, '' + v]);
  var t = s.map(function (d) { return d[0] + ': ' + d[1]; }).join('; ');
  if (t !== (n.__a.style || '')) n.setAttribute('style', t);
}
function __lireStyle(n, nom) { var s = __styles(n); for (var i = s.length - 1; i >= 0; i--) if (s[i][0] === nom) return s[i][1]; return ''; }
__acces(__Element, 'style', function () {
  var n = this;
  if (!n.__s) n.__s = new Proxy({}, {
    get: function (o, k) {
      if (k === 'cssText') return n.__a.style || '';
      if (k === 'setProperty') return function (a, v) { __poserStyle(n, a, v); };
      if (k === 'getPropertyValue') return function (a) { return __lireStyle(n, a); };
      if (k === 'removeProperty') return function (a) { __poserStyle(n, a, ''); };
      return __lireStyle(n, __tirets(k));
    },
    set: function (o, k, v) { if (k === 'cssText') n.setAttribute('style', v); else __poserStyle(n, __tirets(k), v); return true; }
  });
  return n.__s;
}, function (v) { this.setAttribute('style', v); });
__acces(__Element, 'dataset', function () {
  var n = this;
  return new Proxy({}, {
    get: function (o, k) { var v = n.__a['data-' + __tirets(k)]; return v === undefined ? undefined : v; },
    set: function (o, k, v) { n.setAttribute('data-' + __tirets(k), v); return true; },
    has: function (o, k) { return n.__a['data-' + __tirets(k)] !== undefined; }
  });
});

// ------------------------------------------------------------ HTML
__acces(__Element, 'innerHTML', function () { return __serialiser(this, true); }, function (v) {
  while (this.childNodes.length) __detacher(this.childNodes[0]);
  __analyser('' + v, this);
  if (!__invisible(this)) __marquer(this);
});
__acces(__Element, 'outerHTML', function () { return __serialiser(this, false); }, function (v) {
  var f = document.createDocumentFragment(); __analyser('' + v, f); this.replaceWith(f);
});
__Element.insertAdjacentElement = function (ou, e) {
  ou = ou.toLowerCase();
  if (ou === 'beforebegin') this.before(e); else if (ou === 'afterbegin') this.prepend(e); else if (ou === 'beforeend') this.append(e); else this.after(e);
  return e;
};
__Element.insertAdjacentHTML = function (ou, h) { var f = document.createDocumentFragment(); __analyser('' + h, f); this.insertAdjacentElement(ou, f); };
__Element.insertAdjacentText = function (ou, t) { this.insertAdjacentElement(ou, document.createTextNode(t)); };

// ------------------------------------------------------------ sélecteurs CSS
var __selecteurs = {};
function __couper(s, sep) {
  var r = [], prof = 0, d = 0, q = '';
  for (var i = 0; i < s.length; i++) {
    var c = s[i];
    if (q) { if (c === q) q = ''; continue; }
    if (c === '"' || c === "'") q = c;
    else if (c === '[' || c === '(') prof++;
    else if (c === ']' || c === ')') prof--;
    else if (c === sep && !prof) { r.push(s.slice(d, i)); d = i + 1; }
  }
  r.push(s.slice(d));
  return r;
}
function __compose(t) {
  var r = { tag: '', id: '', classes: [], tests: [] }, m;
  if ((m = /^(\*|[a-zA-Z][a-zA-Z0-9-]*)/.exec(t))) { if (m[1] !== '*') r.tag = m[1].toUpperCase(); t = t.slice(m[0].length); }
  while (t) {
    if ((m = /^#((?:[\w\u00c0-\uffff-]|\\.)+)/.exec(t))) r.id = m[1].replace(/\\/g, '');
    else if ((m = /^\.((?:[\w\u00c0-\uffff-]|\\.)+)/.exec(t))) r.classes.push(m[1].replace(/\\/g, ''));
    else if ((m = /^\[\s*([^\]=~^$*|\s]+)\s*(?:([~^$*|]?)=\s*("[^"]*"|'[^']*'|[^\]\s]*)\s*[is]?\s*)?\]/.exec(t))) {
      var v = m[3]; if (v !== undefined && (v[0] === '"' || v[0] === "'")) v = v.slice(1, -1);
      r.tests.push({ a: m[1].toLowerCase(), op: m[2], v: v });
    } else if ((m = /^::?([a-zA-Z-]+)/.exec(t))) {
      var x = '';
      if (t[m[0].length] === '(') {
        var k = m[0].length, prof = 0;
        for (; k < t.length; k++) { if (t[k] === '(') prof++; else if (t[k] === ')') { prof--; if (!prof) break; } }
        x = t.slice(m[0].length + 1, k); m = [t.slice(0, k + 1), m[1]];
      }
      if (!/^(first-child|last-child|only-child|nth-child|first-of-type|last-of-type|only-of-type|nth-of-type|nth-last-child|nth-last-of-type|not|is|where|has|checked|disabled|root|empty|hover|focus|active|visited|before|after)$/.test(m[1])) throw new SyntaxError('sélecteur non compris : :' + m[1]);
      r.tests.push({ p: m[1], x: x });
    }
    else throw new SyntaxError('sélecteur non compris : ' + t);
    t = t.slice(m[0].length);
  }
  return r;
}
function __analyseSel(s) {
  var deja = __selecteurs[s]; if (deja) return deja;
  var r = __couper(s, ',').map(function (un) {
    var mots = un.trim().replace(/\s*([>+~])\s*(?![^\[(]*[\])])/g, ' $1 '), l = __couper(mots, ' ').filter(function (x) { return x; }), etapes = [], lien = ' ';
    for (var i = 0; i < l.length; i++) {
      if (l[i] === '>' || l[i] === '+' || l[i] === '~') lien = l[i];
      else { etapes.push({ lien: lien, c: __compose(l[i]) }); lien = ' '; }
    }
    if (!etapes.length) throw new SyntaxError('sélecteur vide');
    return etapes;
  });
  __selecteurs[s] = r;
  return r;
}
function __pseudo(n, t) {
  var f = n.parentNode ? n.parentNode.children : [n];
  switch (t.p) {
    case 'first-of-type': case 'last-of-type': case 'only-of-type': case 'nth-of-type': case 'nth-last-child': case 'nth-last-of-type':
      var g = t.p.indexOf('of-type') > 0 ? f.filter(function (c) { return c.tagName === n.tagName; }) : f, r = g.indexOf(n) + 1, v = t.x.trim();
      if (t.p === 'first-of-type') return r === 1;
      if (t.p === 'last-of-type') return r === g.length;
      if (t.p === 'only-of-type') return g.length === 1;
      if (t.p.indexOf('last') >= 0) r = g.length - r + 1;
      if (v === 'odd') return r % 2 === 1;
      if (v === 'even') return r % 2 === 0;
      return r === +v;
    case 'first-child': return f[0] === n;
    case 'last-child': return f[f.length - 1] === n;
    case 'only-child': return f.length === 1;
    case 'nth-child': var k = f.indexOf(n) + 1, x = t.x.trim(); if (x === 'odd') return k % 2 === 1; if (x === 'even') return k % 2 === 0; return k === +x;
    case 'not': return !__correspond(n, __analyseSel(t.x));
    case 'is': case 'where': return __correspond(n, __analyseSel(t.x));
    case 'has': return !!n.querySelector(t.x);
    case 'checked': return n.__a.checked !== undefined;
    case 'disabled': return n.__a.disabled !== undefined;
    case 'root': return n === document.documentElement;
    case 'empty': return !n.childNodes.length;
    default: return false;
  }
}
function __tient(n, c) {
  if (n.nodeType !== 1) return false;
  if (c.tag && n.tagName !== c.tag) return false;
  if (c.id && n.__a.id !== c.id) return false;
  var i;
  if (c.classes.length) { var m = __mots(n); for (i = 0; i < c.classes.length; i++) if (m.indexOf(c.classes[i]) < 0) return false; }
  for (i = 0; i < c.tests.length; i++) {
    var t = c.tests[i];
    if (t.p) { if (!__pseudo(n, t)) return false; continue; }
    var v = n.__a[t.a];
    if (v === undefined) return false;
    if (t.v === undefined) continue;
    if (t.op === '' ? v !== t.v : t.op === '^' ? !v.startsWith(t.v) : t.op === '$' ? !v.endsWith(t.v) : t.op === '*' ? v.indexOf(t.v) < 0 :
        t.op === '~' ? v.split(/\s+/).indexOf(t.v) < 0 : !(v === t.v || v.startsWith(t.v + '-'))) return false;
  }
  return true;
}
function __remonte(n, etapes, k) {
  if (!__tient(n, etapes[k].c)) return false;
  if (!k) return true;
  var lien = etapes[k].lien, p;
  if (lien === '>') return n.parentNode ? __remonte(n.parentNode, etapes, k - 1) : false;
  if (lien === '+') { p = __voisin(n, -1, true); return p ? __remonte(p, etapes, k - 1) : false; }
  if (lien === '~') { for (p = __voisin(n, -1, true); p; p = __voisin(p, -1, true)) if (__remonte(p, etapes, k - 1)) return true; return false; }
  for (p = n.parentNode; p; p = p.parentNode) if (__remonte(p, etapes, k - 1)) return true;
  return false;
}
function __correspond(n, sel) { for (var i = 0; i < sel.length; i++) if (__remonte(n, sel[i], sel[i].length - 1)) return true; return false; }
function __choisir(racine, s, premier) {
  var sel = __analyseSel('' + s);
  // le dernier morceau donne le point de départ le plus étroit : identifiant, classe ou balise
  var r = [], vus = [];
  for (var i = 0; i < sel.length; i++) {
    var c = sel[i][sel[i].length - 1].c, liste;
    if (c.id) liste = __chercher(racine, 0, c.id);
    else if (c.classes.length) liste = __chercher(racine, 2, c.classes[0]);
    else liste = __chercher(racine, 1, c.tag || '*');
    for (var j = 0; j < liste.length; j++) {
      var n = liste[j];
      if (!__remonte(n, sel[i], sel[i].length - 1)) continue;
      if (sel.length === 1) { r.push(n); if (premier) return r; }
      else if (vus.indexOf(n) < 0) vus.push(n);
    }
  }
  if (sel.length === 1) return r;
  r = __chercher(racine, 1, '*').filter(function (n) { return vus.indexOf(n) >= 0; });
  return premier ? r.slice(0, 1) : r;
}
function __recherches(o) {
  o.querySelector = function (s) { return __choisir(this, s, true)[0] || null; };
  o.querySelectorAll = function (s) { return __choisir(this, s, false); };
  o.getElementsByTagName = function (t) { return __chercher(this, 1, t === '*' ? '*' : ('' + t).toUpperCase()); };
  o.getElementsByClassName = function (c) { var m = ('' + c).split(/\s+/).filter(function (x) { return x; }); return __chercher(this, 2, m[0] || '').filter(function (n) { var k = __mots(n); return m.every(function (x) { return k.indexOf(x) >= 0; }); }); };
}
__recherches(__Element);
__Element.matches = function (s) { return __correspond(this, __analyseSel(s)); };
__Element.closest = function (s) { var sel = __analyseSel(s), n = this; while (n && n.nodeType === 1) { if (__correspond(n, sel)) return n; n = n.parentNode; } return null; };

// ------------------------------------------------------------ événements
function __ecouter(type, f) { if (!f) return; var e = this.__ev || (this.__ev = {}); (e[type] || (e[type] = [])).push(f); }
function __oublier(type, f) { var l = this.__ev && this.__ev[type]; if (l) { var i = l.indexOf(f); if (i >= 0) l.splice(i, 1); } }
function __appeler(cible, ev) {
  var l = cible.__ev && cible.__ev[ev.type], h = cible['on' + ev.type];
  ev.currentTarget = cible;
  if (h === undefined && cible.__a && cible.__a['on' + ev.type] !== undefined) {
    try { h = cible['on' + ev.type] = new Function('event', cible.__a['on' + ev.type]); } catch (x) { h = cible['on' + ev.type] = null; }
  }
  if (typeof h === 'function') l = (l || []).concat([h]);
  if (!l) return;
  l = l.slice();
  for (var i = 0; i < l.length; i++) {
    try { if (typeof l[i] === 'function') { if (l[i].call(cible, ev) === false && l[i] === h) ev.preventDefault(); } else if (l[i].handleEvent) l[i].handleEvent(ev); }
    catch (x) { console.log('Uncaught (' + ev.type + ') : ' + x); }
  }
}
function __distribuer(ev) {
  if (!ev.target) ev.target = this;
  var n = this;
  while (n && !ev.__stop) { __appeler(n, ev); if (!ev.bubbles) break; n = n.parentNode; }
  return !ev.defaultPrevented;
}
var Event = function (type, o) {
  this.type = type; this.bubbles = !!(o && o.bubbles); this.cancelable = !!(o && o.cancelable); this.detail = o ? o.detail : undefined;
  this.defaultPrevented = false; this.target = null; this.timeStamp = 0;
};
Event.prototype.preventDefault = function () { this.defaultPrevented = true; };
Event.prototype.stopPropagation = function () { this.__stop = true; };
Event.prototype.stopImmediatePropagation = Event.prototype.stopPropagation;
Event.prototype.initEvent = Event.prototype.initCustomEvent = function (t, b, c, d) { this.type = t; this.bubbles = !!b; this.cancelable = !!c; this.detail = d; };
var CustomEvent = Event, MouseEvent = Event, KeyboardEvent = Event;
__Node.addEventListener = __ecouter; __Node.removeEventListener = __oublier; __Node.dispatchEvent = __distribuer;
__Element.click = function () { __distribuer.call(this, new Event('click', { bubbles: true })); };
__Element.focus = __Element.blur = __Element.scrollIntoView = __Element.scrollTo = __Element.play = __Element.pause = __Element.load = __rien;
__Element.getBoundingClientRect = function () { return { top: 0, left: 0, width: 0, height: 0, bottom: 0, right: 0, x: 0, y: 0 }; };
__Element.getContext = function () { return null; };
__Element.submit = __Element.reset = __rien;
__Element.canPlayType = function () { return ''; };
__acces(__Element, 'offsetWidth', function () { return 0; }); __acces(__Element, 'offsetHeight', function () { return 0; });
__acces(__Element, 'clientWidth', function () { return this.tagName === 'HTML' || this.tagName === 'BODY' ? 1024 : 0; });
__acces(__Element, 'clientHeight', function () { return this.tagName === 'HTML' || this.tagName === 'BODY' ? 700 : 0; });

// ------------------------------------------------------------ document
function __nouvel(proto, type) { var n = Object.create(proto); n.nodeType = type; n.parentNode = null; return n; }
Object.setPrototypeOf(document, __Node);
document.nodeType = 9; document.nodeName = '#document'; document.childNodes = []; document.parentNode = null;
__recherches(document);
document.addEventListener = __ecouter; document.removeEventListener = __oublier; document.dispatchEvent = __distribuer;
document.getElementById = function (i) { return __chercher(this, 0, '' + i)[0] || null; };
document.getElementsByName = function (x) { return __chercher(this, 1, '*').filter(function (n) { return n.__a.name === x; }); };
document.createElement = function (nom) {
  var n = __nouvel(__Element, 1);
  n.localName = ('' + nom).toLowerCase(); n.tagName = n.nodeName = n.localName.toUpperCase(); n.__a = {}; n.childNodes = [];
  return n;
};
document.createElementNS = function (ns, nom) { return document.createElement(nom); };
document.createTextNode = function (t) { var n = __nouvel(__Text, 3); n.nodeName = '#text'; n.__brut = null; n.__data = '' + t; n.childNodes = []; return n; };
document.createComment = function () { var n = __nouvel(__Node, 8); n.childNodes = []; return n; };
document.createDocumentFragment = function () { var n = __nouvel(__Element, 11); n.__a = {}; n.childNodes = []; return n; };
document.createEvent = function () { return new Event(''); };
document.createRange = function () { return { setStart: __rien, setEnd: __rien, selectNodeContents: __rien, createContextualFragment: function (h) { var f = document.createDocumentFragment(); __analyser('' + h, f); return f; } }; };
document.importNode = function (n, p) { return n.cloneNode(p); };
document.implementation = { hasFeature: function () { return true; }, createHTMLDocument: function (t) {
  var d = __nouvel(__Node, 9); d.childNodes = []; __recherches(d);
  d.documentElement = document.createElement("html"); d.head = document.createElement("head"); d.body = document.createElement("body");
  __inserer(d, d.documentElement, null); __inserer(d.documentElement, d.head, null); __inserer(d.documentElement, d.body, null);
  d.createElement = document.createElement; d.createTextNode = document.createTextNode; d.createDocumentFragment = document.createDocumentFragment; d.implementation = document.implementation;
  d.getElementById = document.getElementById; d.addEventListener = __ecouter; d.title = t || ""; return d; } };
document.defaultView = window;
document.hidden = false; document.visibilityState = 'visible'; document.compatMode = 'CSS1Compat'; document.characterSet = 'UTF-8';
document.hasFocus = function () { return true; };
__acces(document, 'title', function () { var t = document.getElementsByTagName('title')[0]; return t ? t.textContent : ''; },
  function (v) { var t = document.getElementsByTagName('title')[0]; if (t) t.textContent = v; });
__acces(document, 'scripts', function () { return document.getElementsByTagName('script'); });
__acces(document, 'links', function () { return document.getElementsByTagName('a'); });
__acces(document, 'images', function () { return document.getElementsByTagName('img'); });
__acces(document, 'forms', function () { return document.getElementsByTagName('form'); });

var addEventListener = function (t, f) { __ecouter.call(window, t, f); };
var removeEventListener = function (t, f) { __oublier.call(window, t, f); };
var dispatchEvent = function (ev) { if (!ev.target) ev.target = window; __appeler(window, ev); return !ev.defaultPrevented; };
var HTMLElement = function () {}, Element = function () {}, Node = function () {};
var Window = function () {}, Document = function () {}, HTMLDocument = Document, DocumentFragment = function () {};
Document.prototype = __Node; DocumentFragment.prototype = __Element;
HTMLElement.prototype = Element.prototype = __Element; Node.prototype = __Node;
var HTMLDivElement = HTMLElement, HTMLAnchorElement = HTMLElement, HTMLInputElement = HTMLElement, HTMLImageElement = HTMLElement,
  HTMLScriptElement = HTMLElement, HTMLIFrameElement = HTMLElement, HTMLFormElement = HTMLElement, HTMLVideoElement = HTMLElement, SVGElement = HTMLElement;
Node.ELEMENT_NODE = 1; Node.TEXT_NODE = 3; Node.DOCUMENT_NODE = 9; Node.DOCUMENT_FRAGMENT_NODE = 11;
var Image = function () { return document.createElement('img'); };

// un clic de l'utilisateur : faux si la page a refusé l'action par défaut (suivre le lien)
function __cliquer(el) {
  var adresse = location.href, ok = true;
  ['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'click'].forEach(function (t) {
    var ev = new Event(t, { bubbles: true, cancelable: true });
    ev.button = 0; ev.buttons = 1; ev.clientX = ev.pageX = ev.clientY = ev.pageY = 0; ev.target = el;
    __distribuer.call(el, ev);
    if (!ev.__stop) __appeler(window, ev);
    if (t === 'click' && ev.defaultPrevented) ok = false;
  });
  if (ok && el.tagName === 'INPUT' && (el.type === 'checkbox' || el.type === 'radio')) { el.checked = el.type === 'radio' || !el.checked; var c = new Event('change', { bubbles: true }); c.target = el; __distribuer.call(el, c); }
  return ok;
}
// lire des données après le chargement : même site que la page, en lecture seule
function __reponse(url, r) {
  return { ok: r[0] >= 200 && r[0] < 300, status: r[0], statusText: r[0] === 200 ? 'OK' : '' + r[0], url: url, redirected: false, type: 'basic',
    headers: { get: function (n) { return ('' + n).toLowerCase() === 'content-type' ? r[2] : null; }, has: function (n) { return ('' + n).toLowerCase() === 'content-type'; }, forEach: function (f) { f(r[2], 'content-type'); } },
    text: function () { return Promise.resolve(r[1]); },
    json: function () { return new Promise(function (ok, ko) { try { ok(JSON.parse(r[1])); } catch (e) { ko(e); } }); },
    clone: function () { return __reponse(url, r); },
    arrayBuffer: function () { return Promise.resolve(new TextEncoder().encode(r[1])); },
    blob: function () { return Promise.resolve({ size: r[1].length, type: r[2], text: function () { return Promise.resolve(r[1]); } }); } };
}
var fetch = function (quoi, options) {
  return new Promise(function (ok, ko) {
    var methode = ((options && options.method) || (quoi && quoi.method) || 'GET').toUpperCase();
    if (methode !== 'GET') { ko(new TypeError('Failed to fetch : BTNav n\'envoie pas de données (' + methode + ')')); return; }
    var url; try { url = new URL(quoi && quoi.url !== undefined ? quoi.url : '' + quoi, location.href).href; } catch (e) { ko(e); return; }
    setTimeout(function () { var r = __requete(url); if (r) ok(__reponse(url, r)); else ko(new TypeError('Failed to fetch')); }, 0);
  });
};
var XMLHttpRequest = function () { this.readyState = 0; this.status = 0; this.responseText = ''; this.response = ''; this.responseType = ''; this.__e = {}; };
XMLHttpRequest.UNSENT = 0; XMLHttpRequest.OPENED = 1; XMLHttpRequest.HEADERS_RECEIVED = 2; XMLHttpRequest.LOADING = 3; XMLHttpRequest.DONE = 4;
(function (P) {
  P.open = function (m, u, a) { this.__m = ('' + m).toUpperCase(); this.__u = u; this.__a = a !== false; this.readyState = 1; };
  P.setRequestHeader = P.overrideMimeType = P.abort = __rien;
  P.addEventListener = function (t, f) { (this.__e[t] || (this.__e[t] = [])).push(f); };
  P.removeEventListener = function (t, f) { var l = this.__e[t]; if (l) { var i = l.indexOf(f); if (i >= 0) l.splice(i, 1); } };
  P.getResponseHeader = function (n) { return ('' + n).toLowerCase() === 'content-type' && this.__type !== undefined ? this.__type : null; };
  P.getAllResponseHeaders = function () { return this.__type ? 'content-type: ' + this.__type + '\r\n' : ''; };
  function annoncer(x, t) {
    var ev = new Event(t); ev.target = ev.currentTarget = x;
    var l = (x.__e[t] || []).slice(); if (typeof x['on' + t] === 'function') l.unshift(x['on' + t]);
    l.forEach(function (f) { try { f.call(x, ev); } catch (e) { console.log('Uncaught : ' + e); } });
  }
  P.send = function () {
    var x = this;
    function faire() {
      var r = null;
      if (x.__m === 'GET') { try { r = __requete(new URL(x.__u, location.href).href); } catch (e) {} }
      x.readyState = 4;
      if (r) {
        x.status = r[0]; x.statusText = r[0] === 200 ? 'OK' : '' + r[0]; x.__type = r[2]; x.responseText = r[1];
        if (x.responseType === 'json') { try { x.response = JSON.parse(r[1]); } catch (e) { x.response = null; } } else x.response = r[1];
      } else x.status = 0;
      annoncer(x, 'readystatechange'); annoncer(x, r ? 'load' : 'error'); annoncer(x, 'loadend');
    }
    if (this.__a) setTimeout(faire, 0); else faire();
  };
})(XMLHttpRequest.prototype);
function __saisir(el, v) {
  if (el.value === v) return;
  el.__v = v; el.__a.value = v;
  if (el.tagName === 'TEXTAREA') { while (el.childNodes.length) __detacher(el.childNodes[0]); __inserer(el, document.createTextNode(v), null); }
  ['input', 'change'].forEach(function (t) { var ev = new Event(t, { bubbles: true }); ev.target = el; __distribuer.call(el, ev); });
}
// installe l'arbre lu dans le document : il faut toujours un <html>, un <head> et un <body>
function __installer(f, adresse) {
  var racine = null, i, l = f.childNodes;
  for (i = 0; i < l.length; i++) if (l[i].tagName === 'HTML') { racine = l[i]; break; }
  if (!racine) { racine = document.createElement('html'); l = l.slice(); for (i = 0; i < l.length; i++) __inserer(racine, l[i], null); }
  else { l = l.slice(); for (i = 0; i < l.length; i++) if (l[i] !== racine) __inserer(racine, l[i], null); }
  document.childNodes = [racine]; racine.parentNode = document;
  var tete = null, corps = null;
  l = racine.childNodes;
  for (i = 0; i < l.length; i++) { if (l[i].tagName === 'HEAD') tete = l[i]; else if (l[i].tagName === 'BODY') corps = l[i]; }
  if (!tete) { tete = document.createElement('head'); __inserer(racine, tete, l[0]); }
  if (!corps) {
    corps = document.createElement('body');
    l = racine.childNodes.slice();
    for (i = 0; i < l.length; i++) if (l[i] !== tete) __inserer(corps, l[i], null);
    __inserer(racine, corps, null);
  }
  document.documentElement = racine; document.head = tete; document.body = corps;
  document.readyState = 'loading'; document.currentScript = null;
  try {
    var u = new URL(adresse);
    ['href', 'protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin'].forEach(function (k) { location[k] = u[k]; });
    location.assign = location.replace = function (x) { location.href = new URL(x, location.href).href; };
    document.URL = document.documentURI = u.href; document.domain = u.hostname;
  } catch (e) {}
  __sale = false;
}
// après tous les scripts : les événements de fin de chargement
function __fin() {
  document.currentScript = null;
  document.readyState = 'interactive';
  __distribuer.call(document, new Event('readystatechange'));
  var e = new Event('DOMContentLoaded', { bubbles: true }); e.target = document;
  __appeler(document, e); __appeler(window, e);
  // « load » vient un peu après, comme dans un navigateur où les images arrivent encore
  setTimeout(function () {
    document.readyState = 'complete';
    __distribuer.call(document, new Event('readystatechange'));
    var f = new Event('load'); f.target = window;
    __appeler(window, f);
  }, 20);
}
