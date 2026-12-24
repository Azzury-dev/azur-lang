# A small game: players buy, trade and sell items.
class Item:
    __slots__ = ("name", "price", "wear")

    def __init__(self, name, price):
        self.name = name
        self.price = price
        self.wear = 0.0


class Random:
    __slots__ = ("state",)

    def __init__(self, state):
        self.state = state

    def draw(self, maximum):
        self.state = (self.state * 16807) % 2147483647
        return self.state % maximum + 1


class Player:
    __slots__ = ("name", "money", "bag", "ally")

    def __init__(self, name):
        self.name = name
        self.money = 1000
        self.bag = []
        self.ally = None

    def buy(self, number):
        price = number % 90 + 10
        if self.money >= price:
            self.money -= price
            self.bag.append(Item("item " + str(number), price))

    def sell(self):
        if self.bag:
            item = self.bag.pop()
            self.money += int(float(item.price) * (1.0 - item.wear)) + 40

    def wear_out(self):
        for item in self.bag:
            item.wear = (item.wear + 0.5) / 2.0

    def give(self):
        if self.ally is not None and self.bag:
            self.ally.bag.append(self.bag.pop())

    def search(self, name):
        for item in self.bag:
            if item.name == name:
                return item
        return None


def main():
    random = Random(42)
    players = []
    for i in range(1, 101):
        players.append(Player("player " + str(i)))
        if i > 1:
            players[i - 1].ally = players[i - 2]

    found = 0
    for _ in range(2000000):
        player = players[random.draw(len(players)) - 1]
        action = random.draw(5)
        if action == 1:
            player.buy(random.draw(500))
        elif action == 2:
            player.sell()
        elif action == 3:
            player.wear_out()
        elif action == 4:
            player.give()
        elif player.search("item " + str(random.draw(500))) is not None:
            found += 1

    money = 0
    items = 0
    for player in players:
        money += player.money
        items += len(player.bag)
    print(found)
    print(money)
    print(items)


main()
