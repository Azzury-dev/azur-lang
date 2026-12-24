// Crible des nombres premiers, produit de matrices et tri rapide.
function compterPremiers(limite) {
  const premier = [];
  for (let i = 0; i <= limite; i++) {
    premier.push(i > 1);
  }
  let total = 0;
  for (let i = 2; i <= limite; i++) {
    if (premier[i]) {
      total++;
      for (let multiple = i * i; multiple <= limite; multiple += i) {
        premier[multiple] = false;
      }
    }
  }
  return total;
}

function matrice(n, graine) {
  const lignes = [];
  for (let i = 1; i <= n; i++) {
    const ligne = [];
    for (let j = 1; j <= n; j++) {
      ligne.push((i * graine + j) % 10);
    }
    lignes.push(ligne);
  }
  return lignes;
}

function multiplier(a, b) {
  const resultat = [];
  for (let i = 0; i < a.length; i++) {
    const ligne = [];
    for (let j = 0; j < b[0].length; j++) {
      let somme = 0;
      for (let k = 0; k < b.length; k++) {
        somme += a[i][k] * b[k][j];
      }
      ligne.push(somme);
    }
    resultat.push(ligne);
  }
  return resultat;
}

function trier(t, debut, fin) {
  if (debut >= fin) {
    return;
  }
  const pivot = t[Math.floor((debut + fin) / 2)];
  let i = debut;
  let j = fin;
  while (i <= j) {
    while (t[i] < pivot) {
      i++;
    }
    while (t[j] > pivot) {
      j--;
    }
    if (i <= j) {
      const garde = t[i];
      t[i] = t[j];
      t[j] = garde;
      i++;
      j--;
    }
  }
  trier(t, debut, j);
  trier(t, i, fin);
}

console.log(compterPremiers(5000000));

const c = multiplier(matrice(300, 3), matrice(300, 7));
console.log(Math.trunc(c[0][0] + c[149][199] + c[299][299]));

const t = [];
let x = 42;
for (let i = 0; i < 1000000; i++) {
  x = (x * 16807) % 2147483647;
  t.push(x);
}
trier(t, 0, t.length - 1);
console.log(t[0]);
console.log(t[499999]);
