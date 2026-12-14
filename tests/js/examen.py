#!/usr/bin/env python3
"""Examen du moteur JavaScript de BTOS : chaque ligne « expression ⇒ résultat attendu » est jouée seule.
Usage : python3 examen.py /chemin/vers/btos-js   (ce que donnerait un navigateur, en texte)."""
import subprocess
import sys
import tempfile

CAS = r'''
[1,2,3].map(x=>x*2).join() ⇒ 2,4,6
[1,2,3,4].filter(x=>x%2).join() ⇒ 1,3
[1,2,3].reduce((a,b)=>a+b) ⇒ 6
[1,2,3].reduceRight((a,b)=>a+b,"") ⇒ 321
[3,1,2].sort().join() ⇒ 1,2,3
[1,2,3].reverse().join() ⇒ 3,2,1
[1,2,3].indexOf(2) ⇒ 1
[1,2,3].lastIndexOf(3) ⇒ 2
[1,2,3].includes(4) ⇒ false
[1,2,3].find(x=>x>1) ⇒ 2
[1,2,3].findIndex(x=>x>1) ⇒ 1
[1,2,3].findLast(x=>x>1) ⇒ 3
[1,2,3].findLastIndex(x=>x<3) ⇒ 1
[1,2,3].some(x=>x>2) ⇒ true
[1,2,3].every(x=>x>0) ⇒ true
[[1,2],[3,[4]]].flat().length ⇒ 4
[[1,[2]]].flat(Infinity).join() ⇒ 1,2
[1,2].flatMap(x=>[x,x]).join() ⇒ 1,1,2,2
[1,2,3,4].slice(1,3).join() ⇒ 2,3
var a=[1,2,3,4]; a.splice(1,2,9); a.join() ⇒ 1,9,4
[1,2].concat([3],4).join() ⇒ 1,2,3,4
var a=[1]; a.push(2,3); a.pop(); a.unshift(0); a.shift(); a.join() ⇒ 1,2
Array.isArray([]) ⇒ true
Array.from("ab").join() ⇒ a,b
Array.from({length:3},(v,i)=>i).join() ⇒ 0,1,2
Array.from(new Set([1,1,2])).join() ⇒ 1,2
Array.of(1,2).join() ⇒ 1,2
new Array(3).join("-") ⇒ --
[1,2,3].fill(0).join() ⇒ 0,0,0
[1,2,3].at(-1) ⇒ 3
[...[1,2].entries()].join() ⇒ 0,1,1,2
[...[7,8].keys()].join() ⇒ 0,1
var s=0; [1,2].forEach(function(x){s+=x}); s ⇒ 3
[1,2,3].toString() ⇒ 1,2,3
[1,[2,3]]+"" ⇒ 1,2,3
"abc".toUpperCase() ⇒ ABC
" a ".trim()+"|" ⇒ a|
"a,b".split(",").length ⇒ 2
"abc".charCodeAt(1) ⇒ 98
String.fromCharCode(72,105) ⇒ Hi
String.fromCodePoint(128) .length ⇒ 1
"abc".codePointAt(0) ⇒ 97
"abc".localeCompare("abd") ⇒ -1
"ab".repeat(3) ⇒ ababab
"5".padStart(3,"0") ⇒ 005
"abc".startsWith("ab") && "abc".endsWith("bc") ⇒ true
"abcdef".substring(4,1) ⇒ bcd
"abcdef".substr(-2) ⇒ ef
"abcdef".slice(-3,-1) ⇒ de
"a-b-c".replaceAll("-",".") ⇒ a.b.c
"ABC".toLowerCase() ⇒ abc
"é".toUpperCase() ⇒ É
"abc"[1] ⇒ b
"abc".at(-1) ⇒ c
"abc".concat("d") ⇒ abcd
"a b".split(/(\s)/).length ⇒ 3
"abc".normalize() ⇒ abc
"Ab".toLocaleUpperCase() ⇒ AB
"abc".search("b") ⇒ 1
"%s".length ⇒ 2
(1234.5678).toFixed(2) ⇒ 1234.57
(0.1+0.2).toFixed(1) ⇒ 0.3
(255).toString(16) ⇒ ff
(5).toString(2) ⇒ 101
(1234567).toLocaleString().length>6 ⇒ true
parseInt("12px") ⇒ 12
parseInt("ff",16) ⇒ 255
parseFloat("1.5e2x") ⇒ 150
Number("  42 ") ⇒ 42
Number.isInteger(2.0) ⇒ true
Number.isNaN("a") ⇒ false
isNaN("a") ⇒ true
Number.MAX_SAFE_INTEGER ⇒ 9007199254740991
(1.005).toPrecision(3) ⇒ 1.00
1/3*3 ⇒ 1
0.1*3 ⇒ 0.30000000000000004
1e21+"" ⇒ 1e+21
100/0 ⇒ Infinity
-7%3 ⇒ -1
2**10 ⇒ 1024
7>>>1 ⇒ 3
-1>>>0 ⇒ 4294967295
~5 ⇒ -6
5&3|4^1 ⇒ 5
Math.max(1,5,3) ⇒ 5
Math.min.apply(null,[4,2,8]) ⇒ 2
Math.round(-1.5) ⇒ -1
Math.floor(-1.5) ⇒ -2
Math.ceil(1.2) ⇒ 2
Math.abs(-3) ⇒ 3
Math.sign(-9) ⇒ -1
Math.trunc(-4.7) ⇒ -4
Math.sqrt(16) ⇒ 4
Math.pow(2,8) ⇒ 256
Math.random()<1 ⇒ true
Math.PI>3.14 ⇒ true
Math.hypot(3,4) ⇒ 5
Math.log2(8) ⇒ 3
Math.log10(1000) ⇒ 3
Math.cbrt(27) ⇒ 3
typeof [] ⇒ object
typeof null ⇒ object
typeof undefined ⇒ undefined
typeof function(){} ⇒ function
typeof 1n ⇒ bigint
typeof Symbol() ⇒ symbol
[] instanceof Array ⇒ true
[] instanceof Object ⇒ true
(function(){}) instanceof Function ⇒ true
new Error("x") instanceof Error ⇒ true
new TypeError("x") instanceof Error ⇒ true
try{null.a}catch(e){e instanceof TypeError} ⇒ true
try{throw 5}catch(e){e} ⇒ 5
try{undefinedthing}catch(e){e.name} ⇒ ReferenceError
var e=new Error("m"); e.message+"/"+e.name+"/"+(typeof e.stack) ⇒ m/Error/string
String(new Error("m")) ⇒ Error: m
class E extends Error{constructor(m){super(m);this.name="E"}}; try{throw new E("z")}catch(x){x instanceof E && x instanceof Error && x.message} ⇒ z
var o={a:1,b:2}; Object.keys(o).join() ⇒ a,b
Object.values({a:1,b:2}).join() ⇒ 1,2
Object.entries({a:1}).join() ⇒ a,1
Object.assign({a:1},{b:2}).b ⇒ 2
var p={x:1}; Object.create(p).x ⇒ 1
Object.getPrototypeOf([])===Array.prototype ⇒ true
Object.fromEntries([["k",2]]).k ⇒ 2
Object.freeze({a:1}).a ⇒ 1
Object.isFrozen(Object.freeze({})) ⇒ true
({a:1}).hasOwnProperty("a") ⇒ true
Object.hasOwn({a:1},"a") ⇒ true
"a" in {a:1} ⇒ true
var o={a:1}; delete o.a; "a" in o ⇒ false
var o={}; Object.defineProperty(o,"x",{value:3}); o.x ⇒ 3
var o={}; Object.defineProperty(o,"x",{get:function(){return 4}}); o.x ⇒ 4
var o={}; Object.defineProperties(o,{y:{value:5}}); o.y ⇒ 5
var o={get x(){return 6}}; o.x ⇒ 6
var v=0; var o={set x(n){v=n}}; o.x=7; v ⇒ 7
var v; class A{set x(n){v=n} get x(){return v+1}}; var a=new A; a.x=1; a.x ⇒ 2
class A{static s(){return 1} static t=2}; A.s()+A.t ⇒ 3
class A{#p=4; get p(){return this.#p}}; new A().p ⇒ 4
class A{f(){return 1}}; class B extends A{f(){return super.f()+1}}; new B().f() ⇒ 2
class A{x=1; y=this.x+1}; new A().y ⇒ 2
class A{toString(){return "AA"}}; ""+new A ⇒ AA
({toString(){return "s"}})+"" ⇒ s
({valueOf(){return 3}})*2 ⇒ 6
var o={a:{b:[{c:1}]}}; o?.a?.b?.[0]?.c ⇒ 1
var o={}; o.f?.() ⇒ undefined
null??"d" ⇒ d
0||"e" ⇒ e
var x=null; x??=8; x ⇒ 8
var {a,b:{c},...r}={a:1,b:{c:2},d:3,e:4}; a+c+r.d+r.e ⇒ 10
var [x,,y=9,...z]=[1,2,undefined,4,5]; x+y+z.length ⇒ 12
function f(a,b=2,...c){return a+b+c.length}; f(1) ⇒ 3
function f(){return arguments.length}; f(1,2,3) ⇒ 3
function f(){return Array.prototype.slice.call(arguments,1).join()}; f(1,2,3) ⇒ 2,3
function f(a){return this.k+a}; f.call({k:1},2)+f.apply({k:2},[3])+f.bind({k:3})(4) ⇒ 15
function f(a,b){}; f.length ⇒ 2
function foo(){}; foo.name ⇒ foo
var f=function g(n){return n?g(n-1)+1:0}; f(3) ⇒ 3
var t=(s,...v)=>s.join("_")+v.join(); t`a${1}b${2}c` ⇒ a_b_c1,2
var n=2; `v=${n*2} ${`in ${n}`}` ⇒ v=4 in 2
a:for(var i=0;i<3;i++){for(var j=0;j<3;j++){if(j==1)continue a; if(i==2)break a}}; i+","+j ⇒ 2,0
var s=""; for(const c of "abc")s+=c; s ⇒ abc
var s=""; for(var k in {a:1,b:2})s+=k; s ⇒ ab
var s=""; for(const [k,v] of Object.entries({a:1}))s+=k+v; s ⇒ a1
var s=""; for(const [k,v] of new Map([["m",2]]))s+=k+v; s ⇒ m2
var s=0; for(const v of new Set([1,2]))s+=v; s ⇒ 3
var i=0; do i++; while(i<5); i ⇒ 5
var r; switch(3){case 1:r="a";break;case 3:r="c";case 4:r+="d";break;default:r="z"}; r ⇒ cd
function* g(){yield 1; yield 2}; [...g()].join() ⇒ 1,2
function* g(){var x=yield 1; yield x+1}; var i=g(); i.next(); i.next(5).value ⇒ 6
var it={[Symbol.iterator](){var n=0;return{next(){return{done:n>1,value:n++}}}}}; [...it].join() ⇒ 0,1
var k="dyn"; ({[k+"1"]:2}).dyn1 ⇒ 2
var a=1,b=2; [a,b]=[b,a]; a*10+b ⇒ 21
var o={a:1}; var p={...o,b:2}; p.a+p.b ⇒ 3
Math.max(...[1,9,3]) ⇒ 9
JSON.stringify({a:[1,"x",true,null],b:undefined}) ⇒ {"a":[1,"x",true,null]}
JSON.parse('{"a":{"b":[2]}}').a.b[0] ⇒ 2
JSON.stringify({a:1},null,2).split("\n").length ⇒ 3
JSON.stringify("é\"\n") ⇒ "é\"\n"
JSON.stringify(new Date(0)) ⇒ "1970-01-01T00:00:00.000Z"
try{JSON.parse("{x}")}catch(e){e.name} ⇒ SyntaxError
JSON.parse('[1]',function(k,v){return typeof v=="number"?v+1:v})[0] ⇒ 2
JSON.stringify({a:1,b:2},["b"]) ⇒ {"b":2}
encodeURIComponent("a b&é") ⇒ a%20b%26%C3%A9
decodeURIComponent("%C3%A9+") ⇒ é+
encodeURI("http://a/b c?d=1&e") ⇒ http://a/b%20c?d=1&e
btoa("abc") ⇒ YWJj
atob("YWJj") ⇒ abc
new Date(2020,0,31).getMonth() ⇒ 0
new Date("2021-03-04T05:06:07Z").getTime() ⇒ 1614834367000
new Date(0).toISOString() ⇒ 1970-01-01T00:00:00.000Z
Date.now()>0 ⇒ true
var w=new WeakMap, k={}; w.set(k,1); w.get(k) ⇒ 1
var m=new Map; m.set("a",1).set("b",2); [...m.keys()].join() ⇒ a,b
var m=new Map([[1,2]]); [...m].join() ⇒ 1,2
var m=new Map; var k={}; m.set(k,3); m.get(k)+m.size ⇒ 4
var s=Symbol("d"); var o={[s]:1}; o[s]+Object.keys(o).length ⇒ 1
Symbol("z").toString() ⇒ Symbol(z)
var p=new Proxy({},{get:(t,k)=>k+"!"}); p.abc ⇒ abc!
Reflect.ownKeys({a:1}).join() ⇒ a
var u=new Uint8Array([300,-1]); u[0]+","+u[1] ⇒ 44,255
new Intl.NumberFormat("fr-FR").format(5) ⇒ 5
var r; Promise.resolve(1).then(v=>r=v); setTimeout(()=>console.log(r),1); "" ⇒ 1
async function f(){return await 5}; f().then(v=>console.log(v)); "" ⇒ 5
async function f(){try{await Promise.reject(new Error("no"))}catch(e){return e.message}}; f().then(v=>console.log(v)); "" ⇒ no
var o=[]; setTimeout(()=>console.log(o.join()),5); Promise.resolve().then(()=>o.push("m")); setTimeout(()=>o.push("t"),0); o.push("s"); "" ⇒ s,m,t
var o=[]; queueMicrotask(()=>o.push(1)); setTimeout(()=>console.log(o.length),0); "" ⇒ 1
var id=setInterval(()=>{console.log("i");clearInterval(id)},1); "" ⇒ i
eval("1+2") ⇒ 3
new Function("a","b","return a*b")(3,4) ⇒ 12
this===window && globalThis===window ⇒ true
var zz=1; window.zz+self.zz ⇒ 2
window.yy=3; yy+1 ⇒ 4
[,"a"].length ⇒ 2
var o={if:1,class:2,new:3}; o.if+o.class+o.new ⇒ 6
var x=5
++x
x ⇒ 6
var a = 1
;[a].forEach(v=>v)
a ⇒ 1
var \u0061bc=2; abc ⇒ 2
var $_é=3; $_é ⇒ 3
if(true)function h(){return 1}; h() ⇒ 1
var r=/a(?<nom>b+)/.exec("abbb"); r.groups.nom ⇒ bbb
"aBc".replace(/b/i,"$&$&") ⇒ aBBc
"x1y22".match(/\d+/g).join() ⇒ 1,22
/(\d+)\.(\d+)/.exec("v 3.14")[2] ⇒ 14
"abc".replace(/(?<l>b)/,"[$<l>]") ⇒ a[b]c
/\p{L}+/u.test("é") ⇒ true
/(?<=\$)\d+/.exec("$45")[0] ⇒ 45
var o={n:0,inc(){this.n++;return this}}; o.inc().inc().n ⇒ 2
var c=(function(){var n=0;return ()=>++n})(); c(); c() ⇒ 2
var a=[5,1,10]; a.sort((x,y)=>x-y).join() ⇒ 1,5,10
[..."héllo"].length ⇒ 5
Object.prototype.toString.call([]) ⇒ [object Array]
Object.prototype.toString.call(null) ⇒ [object Null]
Array.prototype.map.call("ab",c=>c+c).join() ⇒ aa,bb
var d={k:1}; with(d){k=2}; d.k ⇒ 2
var x = 10; x -= 3; x *= 2; x /= 7; x %= 2; x ⇒ 0
var t = true ? false ? 1 : 2 : 3; t ⇒ 2
void 0 === undefined && !("" || 0) ⇒ true
1 < 2 < 3 ⇒ true
"10" < "9" ⇒ true
null == undefined && null !== undefined ⇒ true
NaN === NaN ⇒ false
"1" == 1 && [] + 1 === "1" ⇒ true
Object.is(NaN,NaN) ⇒ true
var w = new Intl.DateTimeFormat("fr").format(new Date(0)); typeof w ⇒ string
new URL("http://a.com/p?q=1#h").searchParams.get("q") ⇒ 1
new URLSearchParams("a=1&b=2").get("b") ⇒ 2
var s = structuredClone({a:[1]}); s.a[0] ⇒ 1
[3,1].toSorted().join() ⇒ 1,3
Object.groupBy([1,2,3],x=>x%2?"i":"p").i.join() ⇒ 1,3
new TextEncoder().encode("é").length ⇒ 2
var ab = new AbortController(); ab.abort(); ab.signal.aborted ⇒ true
'''


def cas():
    bloc = []
    for ligne in CAS.strip("\n").split("\n"):
        if " ⇒ " in ligne:
            code, attendu = ligne.rsplit(" ⇒ ", 1)
            yield "\n".join(bloc + [code]), attendu
            bloc = []
        else:
            bloc.append(ligne)


def programme(code):
    """La valeur de la dernière instruction est affichée (comme dans la console d'un navigateur)."""
    return "var __v = eval(" + repr_js(code) + "); if (__v !== \"\") console.log(__v);\n"


def repr_js(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'


rates, n = [], 0
for code, attendu in cas():
    n += 1
    with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False, encoding="utf-8") as f:
        f.write(programme(code))
    try:
        r = subprocess.run([sys.argv[1], f.name], capture_output=True, timeout=10)
        sortie = r.stdout.decode("utf-8", "replace").strip()
        if r.returncode < 0:
            sortie = f"PLANTAGE {r.returncode}"
    except subprocess.TimeoutExpired:
        sortie = "BLOQUÉ"
    if sortie != attendu:
        rates.append((code.replace("\n", " ⏎ "), attendu, sortie.replace("\n", " ⏎ ")[:80]))
for c, a, s in rates:
    print(f"- {c[:90]}  attendu {a}  obtenu {s}")
print(f"{n - len(rates)} réussis sur {n}")
