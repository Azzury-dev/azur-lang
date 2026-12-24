// A small game: players buy, trade and sell items.
class Item {
  constructor(name, price) {
    this.name = name;
    this.price = price;
    this.wear = 0;
  }
}

class Random {
  constructor(state) {
    this.state = state;
  }

  draw(maximum) {
    this.state = (this.state * 16807) % 2147483647;
    return (this.state % maximum) + 1;
  }
}

class Player {
  constructor(name) {
    this.name = name;
    this.money = 1000;
    this.bag = [];
    this.ally = null;
  }

  buy(number) {
    const price = (number % 90) + 10;
    if (this.money >= price) {
      this.money -= price;
      this.bag.push(new Item("item " + String(number), price));
    }
  }

  sell() {
    if (this.bag.length > 0) {
      const item = this.bag.pop();
      this.money += Math.trunc(item.price * (1 - item.wear)) + 40;
    }
  }

  wear_out() {
    for (const item of this.bag) {
      item.wear = (item.wear + 0.5) / 2;
    }
  }

  give() {
    if (this.ally !== null && this.bag.length > 0) {
      this.ally.bag.push(this.bag.pop());
    }
  }

  search(name) {
    for (const item of this.bag) {
      if (item.name === name) {
        return item;
      }
    }
    return null;
  }
}

const random = new Random(42);
const players = [];
for (let i = 1; i <= 100; i++) {
  players.push(new Player("player " + String(i)));
  if (i > 1) {
    players[i - 1].ally = players[i - 2];
  }
}

let found = 0;
for (let turn = 0; turn < 2000000; turn++) {
  const player = players[random.draw(players.length) - 1];
  const action = random.draw(5);
  if (action === 1) {
    player.buy(random.draw(500));
  } else if (action === 2) {
    player.sell();
  } else if (action === 3) {
    player.wear_out();
  } else if (action === 4) {
    player.give();
  } else if (player.search("item " + String(random.draw(500))) !== null) {
    found++;
  }
}

let money = 0;
let items = 0;
for (const player of players) {
  money += player.money;
  items += player.bag.length;
}
console.log(found);
console.log(money);
console.log(items);
