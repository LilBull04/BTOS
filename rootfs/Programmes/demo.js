// Démonstration du moteur JavaScript de BTOS
console.log("Bonjour depuis JavaScript, sur BTOS !");

class Forme {
  constructor(nom) { this.nom = nom; }
  decrire() { return `${this.nom} : aire = ${this.aire().toFixed(2)}`; }
}
class Cercle extends Forme {
  constructor(r) { super("Cercle"); this.r = r; }
  aire() { return Math.PI * this.r ** 2; }
}
class Carre extends Forme {
  constructor(c) { super("Carré"); this.c = c; }
  aire() { return this.c * this.c; }
}

const formes = [new Cercle(1), new Carre(3), new Cercle(2.5)];
formes.sort((a, b) => a.aire() - b.aire()).forEach(f => console.log(" -", f.decrire()));

const fib = n => n < 2 ? n : fib(n - 1) + fib(n - 2);
console.log("Fibonacci :", Array.from({ length: 12 }, (_, i) => fib(i)).join(", "));

const notes = { maths: 15, francais: 13, histoire: 17 };
const moyenne = Object.values(notes).reduce((a, b) => a + b) / Object.keys(notes).length;
console.log("Moyenne :", moyenne.toFixed(1), JSON.stringify(notes));
