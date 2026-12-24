// Longest Collatz sequence, then area of the Mandelbrot set.
function sequence_length(start) {
  let n = start;
  let steps = 1;
  while (n !== 1) {
    if (n % 2 === 0) {
      n = n / 2;
    } else {
      n = 3 * n + 1;
    }
    steps++;
  }
  return steps;
}

function staysInside(cx, cy) {
  let x = 0;
  let y = 0;
  for (let i = 0; i < 200; i++) {
    const next = x * x - y * y + cx;
    y = 2 * x * y + cy;
    x = next;
    if (x * x + y * y > 4) {
      return false;
    }
  }
  return true;
}

let record = 0;
let best = 0;
for (let n = 1; n <= 1000000; n++) {
  const l = sequence_length(n);
  if (l > record) {
    record = l;
    best = n;
  }
}
console.log(best);
console.log(record);

let inside = 0;
for (let i = 0; i < 600; i++) {
  for (let j = 0; j < 600; j++) {
    if (staysInside(i / 200 - 2, j / 200 - 1.5)) {
      inside++;
    }
  }
}
console.log(inside);
