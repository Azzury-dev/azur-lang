// Many small strings, then a long string built line by line.
function label(n) {
  return "article-" + String(n % 1000) + "/" + String(n);
}

let bytes = 0;
let equal = 0;
let previous = "";
for (let i = 1; i <= 2000000; i++) {
  const text = label(i);
  bytes += text.length;
  if (text === label(i - (i % 7))) {
    equal++;
  }
  if (text.length > previous.length) {
    previous = text;
  }
}
console.log(bytes);
console.log(equal);
console.log(previous);

let report = "";
for (let i = 1; i <= 20000; i++) {
  report = report + String(i) + "\n";
}
console.log(report.length);
