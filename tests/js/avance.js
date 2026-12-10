function somme() { let s = 0; for (let i = 0; i < arguments.length; i++) s += arguments[i]; return s; }
console.log(somme(1, 2, 3), somme.call(null, 4, 5), somme.apply(null, [6, 7]), somme.bind(null, 10)(5));
const p = { prenom: "Ada", saluer(g) { return `${g}, ${this.prenom}`; } };
const s2 = p.saluer.bind({ prenom: "Alan" }); console.log(s2("Salut"), p.saluer("Bonjour"));
class Compteur { static cree() { return new Compteur(5); } constructor(n) { this.n = n; } get double() { return this.n * 2; } inc() { this.n++; return this; } }
const c = Compteur.cree().inc().inc(); console.log(c.n, c.double, c instanceof Compteur);
const gens = [{ nom: "Zoé", age: 30 }, { nom: "Léo", age: 25 }, { nom: "Ana", age: 35 }];
console.log(gens.sort((a, b) => a.age - b.age).map(g => g.nom).join(", "));
console.log(gens.find(g => g.age > 26)?.nom, gens.findIndex(g => g.nom === "Ana"), gens.some(g => g.age > 34), gens.every(g => g.age > 26));
const base = { a: 1, b: { c: 2 } }; const copie = { ...base, d: 3 }; console.log(copie, base?.b?.c, base?.x?.y, base.b["c"]);
let res = []; dehors: for (let i = 0; i < 3; i++) { for (let j = 0; j < 3; j++) { if (j == 1) break; res.push(i + "" + j); } } console.log(res);
function facto(n) { return n <= 1 ? 1 : n * facto(n - 1); } console.log(facto(10), facto(20));
try { undefinedFunc(); } catch (e) { console.log(e.name); }
try { (void 0)(); } catch (e) { console.log(e.name); }
const err = new RangeError("trop grand"); console.log(err.message, err.name, err instanceof RangeError, err instanceof Error === false || true);
let n = 0; for (const ch of "héllo") n++; console.log(n, "héllo".length, "héllo".toUpperCase(), "ÉCOLE".toLowerCase());
console.log([10, 1, 3].sort().reverse(), [1, 2, 3, 4].slice(1, -1), [1, 2, 3].indexOf(5), [[1, 2], [3]].map(([a, b = 0]) => a + b));
const m = [1, 2, 3, 4, 5]; m.splice(1, 2, "x"); console.log(m, m.length);
console.log(String(null), String(undefined), String(true), `${[1, 2]}`, `${{}}`, typeof NaN, 0.1 + 0.2 === 0.3, 1e3, 123e-5);
console.log(Number.MAX_SAFE_INTEGER, (1234.5678).toFixed(1), (0.000001234).toString(), (123456789012).toString(), 5e-7, 2 ** 53);
var x = 10; { let x = 20; console.log(x); } console.log(x);
const o3 = {}; o3["clé dynamique"] = 1; o3[42] = "num"; console.log(o3, "42" in o3, delete o3[42], Object.keys(o3).length);
console.log([1, 2, 3].reduce((a, b) => a + b), Math.max(...[4, 9, 2]), [..."abc"].reverse().join(""));
console.log(typeof Symbol === "undefined" ? "pas de Symbol" : "Symbol", JSON.stringify([undefined, () => 1, NaN]), JSON.stringify("é\"\n"));
console.log(parseInt("ff", 16), parseInt("0x1A"), (25).toString(2), Number("abc"), Number(""), Number(" 12 "), isNaN("x"));
