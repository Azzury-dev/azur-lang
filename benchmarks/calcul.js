// Plus longue suite de Collatz, puis surface de l'ensemble de Mandelbrot.
function longueur(depart) {
  let n = depart;
  let etapes = 1;
  while (n !== 1) {
    if (n % 2 === 0) {
      n = n / 2;
    } else {
      n = 3 * n + 1;
    }
    etapes++;
  }
  return etapes;
}

function resteDedans(cx, cy) {
  let x = 0;
  let y = 0;
  for (let i = 0; i < 200; i++) {
    const suivant = x * x - y * y + cx;
    y = 2 * x * y + cy;
    x = suivant;
    if (x * x + y * y > 4) {
      return false;
    }
  }
  return true;
}

let record = 0;
let meilleur = 0;
for (let n = 1; n <= 1000000; n++) {
  const l = longueur(n);
  if (l > record) {
    record = l;
    meilleur = n;
  }
}
console.log(meilleur);
console.log(record);

let dedans = 0;
for (let i = 0; i < 600; i++) {
  for (let j = 0; j < 600; j++) {
    if (resteDedans(i / 200 - 2, j / 200 - 1.5)) {
      dedans++;
    }
  }
}
console.log(dedans);
