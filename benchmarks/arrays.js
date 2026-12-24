// Sieve of prime numbers, matrix product and quicksort.
function countPrimes(limit) {
  const prime = [];
  for (let i = 0; i <= limit; i++) {
    prime.push(i > 1);
  }
  let total = 0;
  for (let i = 2; i <= limit; i++) {
    if (prime[i]) {
      total++;
      for (let multiple = i * i; multiple <= limit; multiple += i) {
        prime[multiple] = false;
      }
    }
  }
  return total;
}

function matrix(n, seed) {
  const lines = [];
  for (let i = 1; i <= n; i++) {
    const line = [];
    for (let j = 1; j <= n; j++) {
      line.push((i * seed + j) % 10);
    }
    lines.push(line);
  }
  return lines;
}

function multiply(a, b) {
  const result = [];
  for (let i = 0; i < a.length; i++) {
    const line = [];
    for (let j = 0; j < b[0].length; j++) {
      let sum = 0;
      for (let k = 0; k < b.length; k++) {
        sum += a[i][k] * b[k][j];
      }
      line.push(sum);
    }
    result.push(line);
  }
  return result;
}

function sort(t, start, finish) {
  if (start >= finish) {
    return;
  }
  const pivot = t[Math.floor((start + finish) / 2)];
  let i = start;
  let j = finish;
  while (i <= j) {
    while (t[i] < pivot) {
      i++;
    }
    while (t[j] > pivot) {
      j--;
    }
    if (i <= j) {
      const saved = t[i];
      t[i] = t[j];
      t[j] = saved;
      i++;
      j--;
    }
  }
  sort(t, start, j);
  sort(t, i, finish);
}

console.log(countPrimes(5000000));

const c = multiply(matrix(300, 3), matrix(300, 7));
console.log(Math.trunc(c[0][0] + c[149][199] + c[299][299]));

const t = [];
let x = 42;
for (let i = 0; i < 1000000; i++) {
  x = (x * 16807) % 2147483647;
  t.push(x);
}
sort(t, 0, t.length - 1);
console.log(t[0]);
console.log(t[499999]);
