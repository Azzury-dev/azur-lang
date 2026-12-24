// Trees created then abandoned, and balls bouncing in a box.
class Tree {
  constructor(left, right) {
    this.left = left;
    this.right = right;
  }

  count() {
    let total = 1;
    if (this.left !== null) {
      total += this.left.count();
    }
    if (this.right !== null) {
      total += this.right.count();
    }
    return total;
  }
}

class Ball {
  constructor(x, y, vx, vy) {
    this.x = x;
    this.y = y;
    this.vx = vx;
    this.vy = vy;
  }

  advance() {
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

function create(depth) {
  if (depth === 0) {
    return new Tree(null, null);
  }
  return new Tree(create(depth - 1), create(depth - 1));
}

let nodes = 0;
for (let i = 0; i < 100; i++) {
  nodes += create(14).count();
}
console.log(nodes);

const balls = [];
for (let i = 1; i <= 1000; i++) {
  balls.push(new Ball(i / 10, i / 20, i / 1000, 1 - i / 700));
}
for (let turn = 0; turn < 10000; turn++) {
  for (const ball of balls) {
    ball.advance();
  }
}
let sum = 0;
for (const ball of balls) {
  sum += ball.x * ball.y;
}
console.log(Math.trunc(sum));
