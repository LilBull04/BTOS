// générateurs, async et exceptions qui traversent les piles
function v(nom, a, b) { var x = JSON.stringify(a), y = JSON.stringify(b); console.log(x === y ? "ok " + nom : "ECHEC " + nom + " " + x + " au lieu de " + y); }
function* naturels() { var i = 0; while (true) yield i++; }
var t = []; for (const n of naturels()) { if (n > 4) break; t.push(n); } v("sans fin", t, [0, 1, 2, 3, 4]);
function* dedans() { yield 1; yield 2; return 3; }
function* dehors() { var r = yield* dedans(); yield r; }
v("delegation", [...dehors()], [1, 2, 3]);
function* jette() { try { yield 1; throw new Error("boum"); } catch (e) { yield "pris " + e.message; } finally { yield "fin"; } }
v("exception interne", [...jette()], [1, "pris boum", "fin"]);
var g = jette(); g.next(); v("throw", g.throw(new Error("dehors")).value, "pris dehors");
function* sans() { yield 1; null.x; }
try { [...sans()]; v("remonte", 0, 1); } catch (e) { v("remonte", e instanceof TypeError, true); }
var s = 0; for (var k = 0; k < 500; k++) { for (const x of dedans()) s += x; } v("500 generateurs", s, 1500);
function* infini() { while (true) yield 1; } var restes = []; for (var k = 0; k < 40; k++) { var it = infini(); it.next(); restes.push(it); } v("40 suspendus", restes.length, 40);
function* rec(n) { if (n) yield* rec(n - 1); yield n; } v("recursif", [...rec(6)], [0, 1, 2, 3, 4, 5, 6]);
var ordre = [];
async function a(n) { ordre.push("debut" + n); await null; var x = await Promise.resolve(n * 2); await new Promise(r => setTimeout(r, 10 - n)); ordre.push("fin" + n); return x; }
async function b() { var r = await Promise.all([a(1), a(2), a(3)]); v("tous", r, [2, 4, 6]); try { await c(); } catch (e) { v("rejet", e.message, "non"); } var s = 0; for (var i = 0; i < 300; i++) s += await i; v("300 await", s, 44850); v("ordre", ordre.join(), "debut1,debut2,debut3,fin3,fin2,fin1"); console.log("async fini"); }
async function c() { await 1; throw new Error("non"); }
b();
class K { constructor() { this.n = 5; } async lire() { return this.n; } *suite() { yield this.n; } get double() { return this.n * 2; } set double(x) { this.n = x / 2; } }
var k = new K(); k.double = 30; v("methodes", [k.double, ...k.suite()], [30, 15]); k.lire().then(x => v("methode async", x, 15));
function profond() { return profond(); } function* p() { profond(); } try { p().next(); } catch (e) { v("recursion dans un generateur", e.name, "RangeError"); }
