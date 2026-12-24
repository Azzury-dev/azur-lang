// Beaucoup de petits textes, puis un long texte construit ligne par ligne.
function etiquette(n) {
  return "article-" + String(n % 1000) + "/" + String(n);
}

let octets = 0;
let egaux = 0;
let precedent = "";
for (let i = 1; i <= 2000000; i++) {
  const texte = etiquette(i);
  octets += texte.length;
  if (texte === etiquette(i - (i % 7))) {
    egaux++;
  }
  if (texte.length > precedent.length) {
    precedent = texte;
  }
}
console.log(octets);
console.log(egaux);
console.log(precedent);

let rapport = "";
for (let i = 1; i <= 20000; i++) {
  rapport = rapport + String(i) + "\n";
}
console.log(rapport.length);
