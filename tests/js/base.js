console.log("Bonjour depuis BTOS", 1+2, 7/2, 2**10, -0.5, 1e21, 0.1*3, 100/3);
var a = [1, 2, 3];
a.push(4);
console.log(a, a.length, a.map(x => x * 2), a.filter(x => x % 2), a.reduce((s, x) => s + x, 0));
let o = { nom: "BTOS", version: 0.4, tags: ["os", "verre"], f() { return this.nom + "!"; } };
console.log(o.f(), Object.keys(o), JSON.stringify(o));
function fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
console.log(fib(20));
const compteur = (() => { let c = 0; return () => ++c; })();
compteur(); compteur();
console.log("compteur", compteur());
class Animal { constructor(nom) { this.nom = nom; } parle() { return this.nom + " fait un bruit"; } }
class Chien extends Animal { parle() { return super.parle() + " : ouaf"; } }
console.log(new Chien("Rex").parle(), new Chien("Rex") instanceof Animal);
try { null.x; } catch (e) { console.log("attrapé :", e instanceof TypeError, typeof e.message); }
try { throw new Error("oups"); } catch (e) { console.log(e.message); } finally { console.log("finally"); }
let s = "Bonjour le monde";
console.log(s.toUpperCase(), s.split(" "), s.indexOf("le"), s.slice(-5), s.replace("monde", "web"), `${s.length} caractères`);
for (let i = 0; i < 3; i++) { if (i == 1) continue; console.log("i =", i); }
let fns = []; for (let i = 0; i < 3; i++) fns.push(() => i); console.log(fns.map(f => f()));
for (const k in { x: 1, y: 2 }) console.log("clé", k);
for (const v of [10, 20]) console.log("val", v);
switch (3) { case 1: console.log("un"); break; case 3: console.log("trois"); default: console.log("défaut"); }
console.log(typeof undefined, typeof null, typeof 1, typeof "", typeof {}, typeof [], typeof fib, null ?? "défaut", undefined?.x);
console.log([3, 1, 10, 2].sort(), [3, 1, 10, 2].sort((a, b) => a - b), Math.max(1, 5, 3), Math.floor(4.7), Math.round(2.5), Math.sqrt(16));
console.log(parseInt("42px"), parseFloat("3.14abc"), Number("12"), String(12) + 1, "5" * "2", "5" + 2, 5 + "2" - 1);
console.log((255).toString(16), (3.14159).toFixed(2), [1, [2, 3]].flat(), Array.from("abc"), [..."hé"], Object.entries({ a: 1 }));
let { length } = "abc".split(""); 
console.log(length);
const { nom, version: v, absent = "déf", ...reste } = o;
console.log(nom, v, absent, Object.keys(reste));
let [p, , q = 9, ...r] = [1, 2, undefined, 4, 5];
console.log(p, q, r);
let x1 = 1, y1 = 2; [x1, y1] = [y1, x1]; console.log(x1, y1);
function f({ a, b = 2 } = {}, [c, d] = [3, 4]) { return a + b + c + d; }
console.log(f({ a: 1 }), f({ a: 1, b: 1 }, [1, 1]));
for (const [k, val] of Object.entries({ un: 1, deux: 2 })) console.log(k, val);
const add = (a, b = 10) => a + b; console.log(add(1), add(1, 1), [1,2,3].map((n, i) => n * i));
console.log([1,2,3].includes(2), "abc".at(-1), "x".padStart(3, "-"), "a-b-c".split("-", 2), "ab".repeat(3));
console.log(JSON.parse('{"a":[1,2,{"b":null}],"c":"é\\n"}'), JSON.stringify({a:[1,"x",true,null]}));
const obj2 = { get double() { return this.n * 2; }, n: 21 }; console.log(obj2.double);
let cnt = 0; while (true) { if (++cnt > 5) break; } console.log("cnt", cnt);
do { cnt--; } while (cnt > 0); console.log("cnt", cnt);
console.log(0 || "a", 1 && "b", !!"", +true, -"3", 7 % 3, -7 % 3, 2 ** -1, 1 / 0, -1 / 0, 0 / 0);
console.log([1, 2, 3].join("-"), [1, [2, [3]]].toString(), String([1, 2]), [] + [], [] + {}, 1 + null, 1 + undefined);
console.log(Math.min(), Math.max(), Math.abs(-5), Math.pow(2, 0.5), Math.trunc(-4.7), Math.sign(-3));
var hoisted = typeof laterFn; function laterFn() {} console.log(hoisted);
console.log(Array.isArray([]), Array(3).fill(0), Array.from({ length: 3 }, (_, i) => i * i));
console.log("fin du test");
