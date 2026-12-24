// Un petit jeu : des joueurs achètent, échangent et vendent des objets.
class Objet {
  constructor(nom, prix) {
    this.nom = nom;
    this.prix = prix;
    this.usure = 0;
  }
}

class Hasard {
  constructor(etat) {
    this.etat = etat;
  }

  tirer(maximum) {
    this.etat = (this.etat * 16807) % 2147483647;
    return (this.etat % maximum) + 1;
  }
}

class Joueur {
  constructor(nom) {
    this.nom = nom;
    this.argent = 1000;
    this.sac = [];
    this.allie = null;
  }

  acheter(numero) {
    const prix = (numero % 90) + 10;
    if (this.argent >= prix) {
      this.argent -= prix;
      this.sac.push(new Objet("objet " + String(numero), prix));
    }
  }

  vendre() {
    if (this.sac.length > 0) {
      const objet = this.sac.pop();
      this.argent += Math.trunc(objet.prix * (1 - objet.usure)) + 40;
    }
  }

  user() {
    for (const objet of this.sac) {
      objet.usure = (objet.usure + 0.5) / 2;
    }
  }

  donner() {
    if (this.allie !== null && this.sac.length > 0) {
      this.allie.sac.push(this.sac.pop());
    }
  }

  chercher(nom) {
    for (const objet of this.sac) {
      if (objet.nom === nom) {
        return objet;
      }
    }
    return null;
  }
}

const hasard = new Hasard(42);
const joueurs = [];
for (let i = 1; i <= 100; i++) {
  joueurs.push(new Joueur("joueur " + String(i)));
  if (i > 1) {
    joueurs[i - 1].allie = joueurs[i - 2];
  }
}

let trouves = 0;
for (let tour = 0; tour < 2000000; tour++) {
  const joueur = joueurs[hasard.tirer(joueurs.length) - 1];
  const action = hasard.tirer(5);
  if (action === 1) {
    joueur.acheter(hasard.tirer(500));
  } else if (action === 2) {
    joueur.vendre();
  } else if (action === 3) {
    joueur.user();
  } else if (action === 4) {
    joueur.donner();
  } else if (joueur.chercher("objet " + String(hasard.tirer(500))) !== null) {
    trouves++;
  }
}

let argent = 0;
let objets = 0;
for (const joueur of joueurs) {
  argent += joueur.argent;
  objets += joueur.sac.length;
}
console.log(trouves);
console.log(argent);
console.log(objets);
