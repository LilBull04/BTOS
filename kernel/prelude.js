var top = window, parent = window, frames = window;
var location = { href: '', protocol: 'https:', host: '', hostname: '', port: '', pathname: '/', search: '', hash: '', origin: '',
  replace: function () {}, assign: function () {}, reload: function () {}, toString: function () { return this.href; } };
function __rien() {}
function __element(nom) {
  return { tagName: nom, nodeName: nom, nodeType: 1, style: {}, dataset: {}, children: [], childNodes: [], className: '', id: '', innerHTML: '', textContent: '',
    classList: { add: __rien, remove: __rien, toggle: __rien, contains: function () { return false; } },
    setAttribute: __rien, removeAttribute: __rien, getAttribute: function () { return null; }, hasAttribute: function () { return false; },
    appendChild: function (c) { return c; }, insertBefore: function (c) { return c; }, removeChild: function (c) { return c; },
    addEventListener: __rien, removeEventListener: __rien, focus: __rien, remove: __rien,
    querySelector: function () { return null; }, querySelectorAll: function () { return []; }, getElementsByTagName: function () { return []; },
    getBoundingClientRect: function () { return { top: 0, left: 0, width: 0, height: 0, bottom: 0, right: 0 }; } };
}
document.body = __element('BODY'); document.head = __element('HEAD'); document.documentElement = __element('HTML');
document.cookie = ''; document.referrer = ''; document.readyState = 'complete'; document.location = location;
document.createElement = function (n) { return __element(('' + n).toUpperCase()); };
document.createTextNode = function (t) { return { nodeType: 3, textContent: t }; };
document.removeEventListener = __rien;
var innerWidth = 1024, innerHeight = 700, devicePixelRatio = 1;
var removeEventListener = __rien;
var localStorage = (function () { var d = {}; return { getItem: function (k) { return d[k] === undefined ? null : d[k]; },
  setItem: function (k, v) { d[k] = '' + v; }, removeItem: function (k) { delete d[k]; }, clear: function () { d = {}; } }; })();
var sessionStorage = localStorage;
var performance = { now: function () { return __btos_maintenant(); }, mark: __rien, measure: __rien };
// dates : calcul du calendrier (heure de Paris, sans heure d'été)
var Date = function (a, b, c, d, e, f, g) {
  var t;
  if (a === undefined) t = __btos_maintenant();
  else if (b === undefined) t = typeof a === 'number' ? a : (a && a._t !== undefined ? a._t : Date.parse(a));
  else t = Date.UTC(a, b, c === undefined ? 1 : c, (d || 0) - 1, e || 0, f || 0, g || 0);
  if (!(this instanceof Date)) return new Date().toString();
  this._t = t;
};
Date.now = function () { return __btos_maintenant(); };
Date.UTC = function (y, m, d, h, mi, s, ms) {
  y += Math.floor(m / 12); m = ((m % 12) + 12) % 12;
  var a = m < 2 ? y - 1 : y, ere = Math.floor(a / 400), ae = a - ere * 400;
  var mp = (m + 10) % 12, ja = Math.floor((153 * mp + 2) / 5) + (d === undefined ? 1 : d) - 1;
  var je = ae * 365 + Math.floor(ae / 4) - Math.floor(ae / 100) + ja;
  return (ere * 146097 + je - 719468) * 86400000 + (h || 0) * 3600000 + (mi || 0) * 60000 + (s || 0) * 1000 + (ms || 0);
};
Date.parse = function (s) {
  var p = ('' + s).split('T'), d = p[0].split('-'), h = (p[1] || '').split(':');
  if (d.length < 3) return NaN;
  return Date.UTC(+d[0], d[1] - 1, +d[2], +(h[0] || 0), +(h[1] || 0), parseInt(h[2] || '0'));
};
function __civil(t) {
  var j = Math.floor(t / 86400000), r = t - j * 86400000, z = j + 719468;
  var ere = Math.floor(z / 146097), je = z - ere * 146097;
  var ae = Math.floor((je - Math.floor(je / 1460) + Math.floor(je / 36524) - Math.floor(je / 146096)) / 365);
  var ja = je - (365 * ae + Math.floor(ae / 4) - Math.floor(ae / 100)), mp = Math.floor((5 * ja + 2) / 153);
  var m = mp < 10 ? mp + 3 : mp - 9;
  return { a: ae + ere * 400 + (m <= 2 ? 1 : 0), m: m - 1, j: ja - Math.floor((153 * mp + 2) / 5) + 1, sem: (((j + 4) % 7) + 7) % 7,
    h: Math.floor(r / 3600000), mi: Math.floor(r / 60000) % 60, s: Math.floor(r / 1000) % 60, ms: r % 1000 };
}
(function () {
  var P = Date.prototype, noms = ['FullYear', 'Month', 'Date', 'Day', 'Hours', 'Minutes', 'Seconds', 'Milliseconds'];
  var cles = ['a', 'm', 'j', 'sem', 'h', 'mi', 's', 'ms'];
  noms.forEach(function (n, i) {
    P['get' + n] = function () { return __civil(this._t + 3600000)[cles[i]]; };
    P['getUTC' + n] = function () { return __civil(this._t)[cles[i]]; };
  });
  P.getTime = P.valueOf = function () { return this._t; };
  P.setTime = function (t) { this._t = t; return t; };
  P.getTimezoneOffset = function () { return -60; };
  P.getYear = function () { return this.getFullYear() - 1900; };
  function deux(n) { return n < 10 ? '0' + n : '' + n; }
  P.toISOString = P.toJSON = function () { var c = __civil(this._t);
    return c.a + '-' + deux(c.m + 1) + '-' + deux(c.j) + 'T' + deux(c.h) + ':' + deux(c.mi) + ':' + deux(c.s) + '.000Z'; };
  P.toLocaleDateString = function () { return deux(this.getDate()) + '/' + deux(this.getMonth() + 1) + '/' + this.getFullYear(); };
  P.toLocaleTimeString = function () { return deux(this.getHours()) + ':' + deux(this.getMinutes()) + ':' + deux(this.getSeconds()); };
  P.toLocaleString = P.toString = function () { return this.toLocaleDateString() + ' ' + this.toLocaleTimeString(); };
})();
// promesses : les suites s'exécutent après le script, avant les minuteries
var Promise = function (faire) {
  var p = this; p._e = 0; p._v = undefined; p._s = [];
  function lancer() { var s = p._s; p._s = []; for (var i = 0; i < s.length; i++) __micro(s[i]); }
  function regler(e, v) {
    if (p._e) return;
    if (e === 1 && v && typeof v.then === 'function') { __micro(function () { v.then(function (x) { regler(1, x); }, function (x) { regler(2, x); }); }); return; }
    p._e = e; p._v = v; lancer();
  }
  try { faire(function (v) { regler(1, v); }, function (v) { regler(2, v); }); } catch (x) { regler(2, x); }
};
Promise.prototype.then = function (oui, non) {
  var p = this;
  return new Promise(function (ok, ko) {
    function suite() {
      var f = p._e === 1 ? oui : non;
      if (typeof f !== 'function') { if (p._e === 1) ok(p._v); else ko(p._v); return; }
      try { ok(f(p._v)); } catch (x) { ko(x); }
    }
    if (p._e) __micro(suite); else p._s.push(suite);
  });
};
Promise.prototype['catch'] = function (non) { return this.then(undefined, non); };
Promise.prototype['finally'] = function (f) { return this.then(function (v) { f(); return v; }, function (v) { f(); throw v; }); };
Promise.resolve = function (v) { if (v instanceof Promise) return v; return new Promise(function (ok) { ok(v); }); };
Promise.reject = function (v) { return new Promise(function (ok, ko) { ko(v); }); };
Promise.all = function (t) { t = Array.from(t); return new Promise(function (ok, ko) {
  var r = [], reste = t.length; if (!reste) ok(r);
  t.forEach(function (x, i) { Promise.resolve(x).then(function (v) { r[i] = v; if (--reste === 0) ok(r); }, ko); });
}); };
Promise.race = function (t) { t = Array.from(t); return new Promise(function (ok, ko) { t.forEach(function (x) { Promise.resolve(x).then(ok, ko); }); }); };
Promise.allSettled = function (t) { return Promise.all(Array.from(t).map(function (x) {
  return Promise.resolve(x).then(function (v) { return { status: 'fulfilled', value: v }; }, function (r) { return { status: 'rejected', reason: r }; }); })); };
Promise.any = function (t) { t = Array.from(t); return new Promise(function (ok, ko) {
  var reste = t.length; if (!reste) ko(new Error('aucune promesse tenue'));
  t.forEach(function (x) { Promise.resolve(x).then(ok, function () { if (--reste === 0) ko(new Error('aucune promesse tenue')); }); });
}); };
function __differee() { var ok, ko, p = new Promise(function (a, b) { ok = a; ko = b; }); return [p, ok, ko]; }
var queueMicrotask = __micro;
// collections
var Map = function (t) { this._c = []; this._v = []; this.size = 0; if (t) for (var i = 0; i < t.length; i++) this.set(t[i][0], t[i][1]); };
Map.prototype.set = function (k, v) { var i = this._c.indexOf(k); if (i < 0) { this._c.push(k); this._v.push(v); this.size++; } else this._v[i] = v; return this; };
Map.prototype.get = function (k) { var i = this._c.indexOf(k); return i < 0 ? undefined : this._v[i]; };
Map.prototype.has = function (k) { return this._c.indexOf(k) >= 0; };
Map.prototype['delete'] = function (k) { var i = this._c.indexOf(k); if (i < 0) return false; this._c.splice(i, 1); this._v.splice(i, 1); this.size--; return true; };
Map.prototype.clear = function () { this._c = []; this._v = []; this.size = 0; };
Map.prototype.forEach = function (f) { for (var i = 0; i < this._c.length; i++) f(this._v[i], this._c[i], this); };
function __parcours(longueur, element) {
  var i = 0, it = { next: function () { return i < longueur() ? { value: element(i++), done: false } : { value: undefined, done: true }; } };
  it[Symbol.iterator] = function () { return this; };
  return it;
}
Array.prototype[Symbol.iterator] = function () { var a = this; return __parcours(function () { return a.length; }, function (i) { return a[i]; }); };
String.prototype[Symbol.iterator] = function () { var a = Array.from('' + this); return a[Symbol.iterator](); };
__generateur[Symbol.iterator] = function () { return this; };
Map.prototype.keys = function () { return this._c.slice(); };
Map.prototype.values = function () { return this._v.slice(); };
Map.prototype.entries = function () { var r = []; for (var i = 0; i < this._c.length; i++) r.push([this._c[i], this._v[i]]); return r; };
Map.prototype[Symbol.iterator] = function () { var m = this; return __parcours(function () { return m._c.length; }, function (i) { return [m._c[i], m._v[i]]; }); };
var Set = function (t) { this._c = []; this.size = 0; if (t) for (var i = 0; i < t.length; i++) this.add(t[i]); };
Set.prototype.add = function (v) { if (this._c.indexOf(v) < 0) { this._c.push(v); this.size++; } return this; };
Set.prototype.has = function (v) { return this._c.indexOf(v) >= 0; };
Set.prototype['delete'] = function (v) { var i = this._c.indexOf(v); if (i < 0) return false; this._c.splice(i, 1); this.size--; return true; };
Set.prototype.clear = function () { this._c = []; this.size = 0; };
Set.prototype.forEach = function (f) { for (var i = 0; i < this._c.length; i++) f(this._c[i], this._c[i], this); };
Set.prototype.values = function () { return this._c.slice(); };
Set.prototype[Symbol.iterator] = function () { var s = this; return __parcours(function () { return s._c.length; }, function (i) { return s._c[i]; }); };
Set.prototype.keys = Set.prototype.values;
Set.prototype.entries = function () { return this._c.map(function (x) { return [x, x]; }); };
var WeakMap = Map, WeakSet = Set;
// divers attendus par les pages : sans effet, mais présents
var Image = function () { var e = __element('IMG'); e.src = ''; return e; };
var XMLHttpRequest = function () { this.readyState = 0; this.status = 0; this.open = __rien; this.send = __rien; this.setRequestHeader = __rien; this.abort = __rien; this.addEventListener = __rien; };
var MutationObserver = function () { this.observe = __rien; this.disconnect = __rien; this.takeRecords = function () { return []; }; };
var IntersectionObserver = MutationObserver, ResizeObserver = MutationObserver, PerformanceObserver = MutationObserver;
var fetch = function () { return new Promise(function (ok, ko) { ko(new Error('fetch : pas encore disponible')); }); };
var requestIdleCallback = function (f) { return setTimeout(function () { f({ didTimeout: false, timeRemaining: function () { return 10; } }); }, 0); };
var matchMedia = function (q) { return { matches: false, media: q, addListener: __rien, addEventListener: __rien }; };
var getComputedStyle = function () { return { getPropertyValue: function () { return ''; } }; };
var customElements = { define: __rien, get: function () {}, whenDefined: function () { return Promise.resolve(); } };
var HTMLElement = function () {}, Element = function () {}, Node = function () {}, Event = function (t) { this.type = t; };
var CustomEvent = Event, history = { pushState: __rien, replaceState: __rien, back: __rien, length: 1 };
var screen = { width: 1024, height: 768, availWidth: 1024, availHeight: 700, colorDepth: 24 };
navigator.sendBeacon = function () { return true; }; navigator.cookieEnabled = true; navigator.onLine = true; navigator.languages = ['fr-FR', 'fr'];
performance.timing = { navigationStart: __btos_maintenant(), responseStart: __btos_maintenant() };
performance.getEntriesByType = performance.getEntriesByName = function () { return []; };
performance.navigation = { type: 0, redirectCount: 0 };
performance.timeOrigin = __btos_maintenant();
function __typee(coupe) {
  return function (n) { var t = [], i; if (typeof n === 'number') { for (i = 0; i < n && i < 100000; i++) t.push(0); } else if (n) { var s = n.length === undefined ? [] : n; for (i = 0; i < s.length; i++) t.push(coupe(s[i])); }
    t.byteLength = t.length; t.subarray = t.slice; t.set = function (src, d) { for (var k = 0; k < src.length; k++) this[k + (d || 0)] = coupe(src[k]); }; return t; };
}
var Uint8Array = __typee(function (v) { return v & 255; }), Uint8ClampedArray = __typee(function (v) { return v < 0 ? 0 : v > 255 ? 255 : Math.round(v); });
var Uint16Array = __typee(function (v) { return v & 65535; }), Uint32Array = __typee(function (v) { return v >>> 0; }), Int32Array = __typee(function (v) { return v | 0; });
var Int8Array = __typee(function (v) { return (v & 255) << 24 >> 24; }), Int16Array = __typee(function (v) { return (v & 65535) << 16 >> 16; });
var Float32Array = __typee(function (v) { return +v; }), Float64Array = Float32Array;
var Reflect = { get: function (o, k) { return o[k]; }, set: function (o, k, v) { o[k] = v; return true; }, has: function (o, k) { return k in o; },
  apply: function (f, t, a) { return f.apply(t, a); }, ownKeys: function (o) { return Object.keys(o); } };
Object.getOwnPropertyNames = function (o) { return Object.keys(o); };
var escape = function (s) { return encodeURIComponent(s); }, unescape = function (s) { return decodeURIComponent(s); };
// ce que la bibliothèque standard offre en plus
Object.prototype.propertyIsEnumerable = function (k) { return Object.prototype.hasOwnProperty.call(this, k); };
Object.prototype.isPrototypeOf = function (o) { while (o) { o = Object.getPrototypeOf(o); if (o === this) return true; } return false; };
Object.prototype.toLocaleString = function () { return this.toString(); };
Object.defineProperty(Object.prototype, '__proto__', { get: function () { return Object.getPrototypeOf(this); }, set: function (p) { Object.setPrototypeOf(this, p); } });
Object.prototype.__defineGetter__ = function (k, f) { Object.defineProperty(this, k, { get: f }); };
Object.prototype.__defineSetter__ = function (k, f) { Object.defineProperty(this, k, { set: f }); };
Function.prototype.toString = function () { return 'function ' + (this.name || '') + '() { [native code] }'; };
var WeakRef = function (o) { this.deref = function () { return o; }; };
var FinalizationRegistry = function () { this.register = __rien; this.unregister = __rien; };
var SharedArrayBuffer, ArrayBuffer = function (n) { var t = []; for (var i = 0; i < n && i < 100000; i++) t.push(0); t.byteLength = t.length; return t; };
ArrayBuffer.isView = function () { return false; };
var DataView = function (b) { this.buffer = b; this.getUint8 = function (i) { return b[i] || 0; }; this.setUint8 = function (i, v) { b[i] = v & 255; }; };
var BigInt = function (v) { return Math.trunc(Number(v)); };
var crypto = { getRandomValues: function (t) { for (var i = 0; i < t.length; i++) t[i] = Math.floor(Math.random() * 4294967296); return t; },
  randomUUID: function () { return 'xxxxxxxx-xxxx-4xxx-8xxx-xxxxxxxxxxxx'.replace(/x/g, function () { return Math.floor(Math.random() * 16).toString(16); }); } };
var reportError = function (e) { console.log('Uncaught : ' + e); };
Object.prototype.constructor = Object; Array.prototype.constructor = Array; String.prototype.constructor = String;
Number.prototype.constructor = Number; Function.prototype.constructor = Function; Date.prototype.constructor = Date;
Promise.prototype.constructor = Promise; Map.prototype.constructor = Map; Set.prototype.constructor = Set; RegExp.prototype.constructor = RegExp;
(function (P) {
  function refaire(d, a, m, j, h, mi, s, ms) { d._t = Date.UTC(a, m, j, h - 1, mi, s, ms); return d._t; }
  P.setFullYear = P.setUTCFullYear = function (a, m, j) { return refaire(this, a, m === undefined ? this.getMonth() : m, j === undefined ? this.getDate() : j, this.getHours(), this.getMinutes(), this.getSeconds(), this.getMilliseconds()); };
  P.setMonth = P.setUTCMonth = function (m, j) { return refaire(this, this.getFullYear(), m, j === undefined ? this.getDate() : j, this.getHours(), this.getMinutes(), this.getSeconds(), this.getMilliseconds()); };
  P.setDate = P.setUTCDate = function (j) { return refaire(this, this.getFullYear(), this.getMonth(), j, this.getHours(), this.getMinutes(), this.getSeconds(), this.getMilliseconds()); };
  P.setHours = P.setUTCHours = function (h, mi, s, ms) { return refaire(this, this.getFullYear(), this.getMonth(), this.getDate(), h, mi === undefined ? this.getMinutes() : mi, s === undefined ? this.getSeconds() : s, ms === undefined ? this.getMilliseconds() : ms); };
  P.setMinutes = P.setUTCMinutes = function (mi, s, ms) { return this.setHours(this.getHours(), mi, s, ms); };
  P.setSeconds = P.setUTCSeconds = function (s, ms) { return this.setHours(this.getHours(), this.getMinutes(), s, ms); };
  P.setMilliseconds = function (ms) { return this.setHours(this.getHours(), this.getMinutes(), this.getSeconds(), ms); };
  var jours = ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'], mois = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
  P.toUTCString = P.toGMTString = function () { var z = function (n) { return n < 10 ? '0' + n : '' + n; }; return jours[this.getUTCDay()] + ', ' + z(this.getUTCDate()) + ' ' + mois[this.getUTCMonth()] + ' ' + this.getUTCFullYear() + ' ' + z(this.getUTCHours()) + ':' + z(this.getUTCMinutes()) + ':' + z(this.getUTCSeconds()) + ' GMT'; };
  P.toDateString = function () { return jours[this.getDay()] + ' ' + mois[this.getMonth()] + ' ' + this.getDate() + ' ' + this.getFullYear(); };
  P.toTimeString = function () { return this.toLocaleTimeString() + ' GMT+0100'; };
})(Date.prototype);
Array.prototype.toString = function () { return this.join(); };
Error.prototype.toString = function () { var n = this.name === undefined ? 'Error' : '' + this.name, m = this.message === undefined ? '' : '' + this.message; return !m ? n : !n ? m : n + ': ' + m; };
Object.prototype.toString = (function (classe) { return function () { return classe(this); }; })(Object.prototype.__classe);
Object.fromEntries = function (t) { var o = {}; for (const [k, v] of t) o[k] = v; return o; };
Object.hasOwn = function (o, k) { return Object.prototype.hasOwnProperty.call(o, k); };
Object.is = function (a, b) { if (a === b) return a !== 0 || 1 / a === 1 / b; return a !== a && b !== b; };
Object.defineProperties = function (o, d) { Object.keys(d).forEach(function (k) { Object.defineProperty(o, k, d[k]); }); return o; };
Object.getOwnPropertySymbols = function () { return []; };
Object.getOwnPropertyDescriptors = function (o) { var r = {}; Object.keys(o).forEach(function (k) { r[k] = Object.getOwnPropertyDescriptor(o, k); }); return r; };
Object.preventExtensions = function (o) { return o; }; Object.isExtensible = function () { return true; };
var __geles = [];
(function (geler) { Object.freeze = function (o) { if (__geles.length < 2000) __geles.push(o); return geler(o); }; })(Object.freeze);
Object.isFrozen = Object.isSealed = function (o) { return o === null || typeof o !== 'object' || __geles.indexOf(o) >= 0; };
Object.groupBy = function (t, f) { var r = {}, i = 0; for (const x of t) { var k = f(x, i++); (r[k] || (r[k] = [])).push(x); } return r; };
Number.isInteger = function (v) { return typeof v === 'number' && isFinite(v) && Math.floor(v) === v; };
Number.isSafeInteger = function (v) { return Number.isInteger(v) && Math.abs(v) <= 9007199254740991; };
Number.isNaN = function (v) { return v !== v; };
Number.isFinite = function (v) { return typeof v === 'number' && isFinite(v); };
Number.MAX_VALUE = 1.7976931348623157e308; Number.MIN_VALUE = 5e-324; Number.MIN_SAFE_INTEGER = -9007199254740991;
Number.POSITIVE_INFINITY = Infinity; Number.NEGATIVE_INFINITY = -Infinity; Number.NaN = NaN;
(function (l10, l2, cb) {
  Math.log10 = function (x) { var r = l10(x), n = Math.round(r); return Math.pow(10, n) === x ? n : r; };
  Math.log2 = function (x) { var r = l2(x), n = Math.round(r); return Math.pow(2, n) === x ? n : r; };
  Math.cbrt = function (x) { var r = cb(x), n = Math.round(r); return n * n * n === x ? n : r; };
})(Math.log10, Math.log2, Math.cbrt);
Math.imul = function (a, b) { var ah = (a >>> 16) & 65535, al = a & 65535, bh = (b >>> 16) & 65535, bl = b & 65535; return (al * bl + (((ah * bl + al * bh) << 16) >>> 0)) | 0; };
Math.clz32 = function (x) { var v = x >>> 0; if (!v) return 32; var n = 0; while (!(v & 2147483648)) { v <<= 1; n++; } return n; };
Math.fround = function (x) { return x; };
function __groupes(s) { var p = s.split('.'), e = p[0], signe = ''; if (e[0] === '-') { signe = '-'; e = e.slice(1); }
  var r = ''; while (e.length > 3) { r = ' ' + e.slice(-3) + r; e = e.slice(0, -3); } return signe + e + r + (p[1] ? ',' + p[1] : ''); }
Number.prototype.toLocaleString = function () { var x = +this; if (!isFinite(x)) return '' + x; return __groupes('' + Math.round(x * 1000) / 1000); };
Number.prototype.toPrecision = function (p) {
  var x = +this; if (p === undefined || !isFinite(x)) return '' + x;
  if (x === 0) return x.toFixed(p - 1);
  var e = Math.floor(Math.log10(Math.abs(x)));
  if (e < -6 || e >= p) { var m = (x / Math.pow(10, e)).toFixed(p - 1); return m + 'e' + (e < 0 ? '' : '+') + e; }
  return x.toFixed(Math.max(0, p - 1 - e));
};
Number.prototype.valueOf = function () { return +this; };
(function (A) {
  A.reduceRight = function (f, init) { var i = this.length - 1, acc = init; if (arguments.length < 2) acc = this[i--]; for (; i >= 0; i--) acc = f(acc, this[i], i, this); return acc; };
  A.lastIndexOf = function (x, d) { for (var i = d === undefined ? this.length - 1 : d; i >= 0; i--) if (this[i] === x) return i; return -1; };
  A.findLastIndex = function (f) { for (var i = this.length - 1; i >= 0; i--) if (f(this[i], i, this)) return i; return -1; };
  A.findLast = function (f) { var i = this.findLastIndex(f); return i < 0 ? undefined : this[i]; };
  A.flatMap = function (f, t) { return this.map(f, t).flat(); };
  A.at = function (i) { i = Math.trunc(i) || 0; if (i < 0) i += this.length; return this[i]; };
  A.toSorted = function (f) { return this.slice().sort(f); };
  A.toReversed = function () { return this.slice().reverse(); };
  A.toSpliced = function () { var r = this.slice(); r.splice.apply(r, arguments); return r; };
  A['with'] = function (i, v) { var r = this.slice(); r[i < 0 ? i + r.length : i] = v; return r; };
})(Array.prototype);
Array.from = function (src, f, moi) {
  if (src === null || src === undefined) throw new TypeError('Array.from de rien');
  var r = [], i;
  if (typeof src !== 'string' && src[Symbol.iterator]) { for (const x of src) r.push(x); }
  else for (i = 0; i < src.length && i < 100000; i++) r.push(src[i]);
  if (f) for (i = 0; i < r.length; i++) r[i] = f.call(moi, r[i], i);
  return r;
};
String.prototype.localeCompare = function (o) {
  function plat(s) { return s.toLowerCase().replace(/[àâä]/g, 'a').replace(/[éèêë]/g, 'e').replace(/[îï]/g, 'i').replace(/[ôö]/g, 'o').replace(/[ùûü]/g, 'u').replace(/ç/g, 'c'); }
  var a = '' + this, b = '' + o, x = plat(a), y = plat(b);
  if (x !== y) return x < y ? -1 : 1;
  return a === b ? 0 : a < b ? 1 : -1;
};
String.prototype.normalize = function () { return '' + this; };
var encodeURI = function (s) { return encodeURIComponent(s).replace(/%(23|24|26|2B|2C|2F|3A|3B|3D|3F|40)/g, function (m) { return decodeURIComponent(m); }); };
var decodeURI = decodeURIComponent;
var __b64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
var btoa = function (s) {
  s = '' + s; var r = '', i = 0;
  while (i < s.length) {
    var a = s.charCodeAt(i++), b = i < s.length ? s.charCodeAt(i++) : -1, c = i < s.length ? s.charCodeAt(i++) : -1;
    if (a > 255 || b > 255 || c > 255) throw new Error('btoa : caractère hors de Latin-1');
    r += __b64[a >> 2] + __b64[((a & 3) << 4) | (b < 0 ? 0 : b >> 4)] + (b < 0 ? '=' : __b64[((b & 15) << 2) | (c < 0 ? 0 : c >> 6)]) + (c < 0 ? '=' : __b64[c & 63]);
  }
  return r;
};
var atob = function (s) {
  s = ('' + s).replace(/[\s=]/g, ''); var r = '', acc = 0, n = 0;
  for (var i = 0; i < s.length; i++) {
    var v = __b64.indexOf(s[i]); if (v < 0) throw new Error('atob : texte invalide');
    acc = ((acc << 6) | v) & 16777215; n += 6;
    if (n >= 8) { n -= 8; r += String.fromCharCode((acc >> n) & 255); }
  }
  return r;
};
var TextEncoder = function () { this.encoding = 'utf-8'; };
TextEncoder.prototype.encode = function (s) {
  var e = encodeURIComponent(s === undefined ? '' : '' + s), r = [];
  for (var i = 0; i < e.length; i++) { if (e[i] === '%') { r.push(parseInt(e.slice(i + 1, i + 3), 16)); i += 2; } else r.push(e.charCodeAt(i)); }
  return Uint8Array(r);
};
var TextDecoder = function () { this.encoding = 'utf-8'; };
TextDecoder.prototype.decode = function (t) {
  var r = ''; for (var i = 0; t && i < t.length; i++) r += '%' + (t[i] < 16 ? '0' : '') + (t[i] & 255).toString(16);
  try { return decodeURIComponent(r); } catch (x) { return ''; }
};
var URLSearchParams = function (s) {
  var moi = this; this._p = [];
  if (typeof s === 'string') s.replace(/^\?/, '').split('&').forEach(function (m) { if (!m) return; var i = m.indexOf('='); moi._p.push([__clair(i < 0 ? m : m.slice(0, i)), i < 0 ? '' : __clair(m.slice(i + 1))]); });
  else if (s) Object.keys(s).forEach(function (k) { moi._p.push([k, '' + s[k]]); });
};
function __clair(t) { try { return decodeURIComponent(t.replace(/\+/g, ' ')); } catch (x) { return t; } }
(function (P) {
  P.get = function (k) { for (var i = 0; i < this._p.length; i++) if (this._p[i][0] === k) return this._p[i][1]; return null; };
  P.getAll = function (k) { return this._p.filter(function (x) { return x[0] === k; }).map(function (x) { return x[1]; }); };
  P.has = function (k) { return this.get(k) !== null; };
  P.append = function (k, v) { this._p.push([k, '' + v]); };
  P['delete'] = function (k) { this._p = this._p.filter(function (x) { return x[0] !== k; }); };
  P.set = function (k, v) { this['delete'](k); this.append(k, v); };
  P.forEach = function (f) { this._p.forEach(function (x) { f(x[1], x[0]); }); };
  P.entries = function () { return this._p.slice(); };
  P.toString = function () { return this._p.map(function (x) { return encodeURIComponent(x[0]) + '=' + encodeURIComponent(x[1]); }).join('&'); };
  P[Symbol.iterator] = function () { return this._p[Symbol.iterator](); };
})(URLSearchParams.prototype);
var URL = function (u, base) {
  u = '' + u;
  if (!/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(u)) {
    if (base === undefined) throw new TypeError('adresse invalide');
    var b = new URL(base);
    if (u.indexOf('//') === 0) u = b.protocol + u;
    else if (u[0] === '/') u = b.origin + u;
    else if (u[0] === '?') u = b.origin + b.pathname + u;
    else if (u[0] === '#') u = b.origin + b.pathname + b.search + u;
    else u = b.origin + b.pathname.replace(/[^\/]*$/, '') + u;
  }
  var m = /^([a-zA-Z][a-zA-Z0-9+.-]*:)(\/\/([^\/?#]*))?([^?#]*)(\?[^#]*)?(#.*)?$/.exec(u) || ['', '', '', '', u];
  var hote = m[3] || '', h = hote.split('@').pop(), p = h.indexOf(':');
  this.protocol = m[1]; this.host = h; this.hostname = p < 0 ? h : h.slice(0, p); this.port = p < 0 ? '' : h.slice(p + 1);
  this.pathname = m[4] || (hote ? '/' : ''); this.search = m[5] === '?' ? '' : m[5] || ''; this.hash = m[6] === '#' ? '' : m[6] || '';
  this.origin = hote ? this.protocol + '//' + h : 'null'; this.username = ''; this.password = '';
  this.href = this.protocol + (m[2] !== undefined ? '//' + hote : '') + this.pathname + this.search + this.hash;
  this.searchParams = new URLSearchParams(this.search);
};
URL.prototype.toString = URL.prototype.toJSON = function () { return this.href; };
URL.createObjectURL = function () { return 'blob:btos'; }; URL.revokeObjectURL = __rien;
var structuredClone = function (v) {
  var vus = [], copies = [];
  function copie(x) {
    if (x === null || typeof x !== 'object') { if (typeof x === 'function') throw new TypeError('une fonction ne se copie pas'); return x; }
    var i = vus.indexOf(x); if (i >= 0) return copies[i];
    var r;
    if (x instanceof Date) return new Date(x.getTime());
    if (x instanceof Map) { r = new Map(); vus.push(x); copies.push(r); x.forEach(function (v, k) { r.set(copie(k), copie(v)); }); return r; }
    if (x instanceof Set) { r = new Set(); vus.push(x); copies.push(r); x.forEach(function (v) { r.add(copie(v)); }); return r; }
    r = Array.isArray(x) ? [] : {}; vus.push(x); copies.push(r);
    Object.keys(x).forEach(function (k) { r[k] = copie(x[k]); });
    return r;
  }
  return copie(v);
};
var AbortController = function () {
  var ecoutes = [];
  this.signal = { aborted: false, reason: undefined, addEventListener: function (t, f) { ecoutes.push(f); }, removeEventListener: __rien, throwIfAborted: function () { if (this.aborted) throw this.reason; } };
  this.abort = function (r) { var s = this.signal; if (s.aborted) return; s.aborted = true; s.reason = r || new Error('abandon'); if (s.onabort) s.onabort({ type: 'abort' }); ecoutes.forEach(function (f) { f({ type: 'abort' }); }); };
};
var Intl = {
  NumberFormat: function (l, o) { return { format: function (n) { var r = Number(n).toLocaleString(); if (o && o.style === 'percent') r = Math.round(n * 100) + ' %'; if (o && o.currency) r += ' ' + (o.currency === 'EUR' ? '€' : o.currency); return r; }, resolvedOptions: function () { return { locale: 'fr-FR' }; } }; },
  DateTimeFormat: function () { return { format: function (d) { return new Date(d === undefined ? Date.now() : d).toLocaleDateString(); }, resolvedOptions: function () { return { locale: 'fr-FR', timeZone: 'Europe/Paris' }; } }; },
  Collator: function () { return { compare: function (a, b) { return ('' + a).localeCompare(b); } }; },
  PluralRules: function () { return { select: function (n) { return Math.abs(n) < 2 ? 'one' : 'other'; } }; },
  RelativeTimeFormat: function () { return { format: function (n, u) { return (n < 0 ? 'il y a ' + -n : 'dans ' + n) + ' ' + u; } }; }
};
