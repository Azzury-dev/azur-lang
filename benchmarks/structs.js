// Arbres créés puis abandonnés, et billes qui rebondissent dans une boîte.
class Arbre {
  constructor(gauche, droite) {
    this.gauche = gauche;
    this.droite = droite;
  }

  compter() {
    let total = 1;
    if (this.gauche !== null) {
      total += this.gauche.compter();
    }
    if (this.droite !== null) {
      total += this.droite.compter();
    }
    return total;
  }
}

class Bille {
  constructor(x, y, vx, vy) {
    this.x = x;
    this.y = y;
    this.vx = vx;
    this.vy = vy;
  }

  avancer() {
    this.x += this.vx;
    this.y += this.vy;
    if (this.x < 0 || this.x > 100) {
      this.vx = -this.vx;
    }
    if (this.y < 0 || this.y > 100) {
      this.vy = -this.vy;
    }
  }
}

function creer(profondeur) {
  if (profondeur === 0) {
    return new Arbre(null, null);
  }
  return new Arbre(creer(profondeur - 1), creer(profondeur - 1));
}

let noeuds = 0;
for (let i = 0; i < 100; i++) {
  noeuds += creer(14).compter();
}
console.log(noeuds);

const billes = [];
for (let i = 1; i <= 1000; i++) {
  billes.push(new Bille(i / 10, i / 20, i / 1000, 1 - i / 700));
}
for (let tour = 0; tour < 10000; tour++) {
  for (const bille of billes) {
    bille.avancer();
  }
}
let somme = 0;
for (const bille of billes) {
  somme += bille.x * bille.y;
}
console.log(Math.trunc(somme));
