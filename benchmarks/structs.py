# Trees created then abandoned, and balls bouncing in a box.
class Tree:
    __slots__ = ("left", "right")

    def __init__(self, left=None, right=None):
        self.left = left
        self.right = right

    def count(self):
        total = 1
        if self.left is not None:
            total += self.left.count()
        if self.right is not None:
            total += self.right.count()
        return total


class Ball:
    __slots__ = ("x", "y", "vx", "vy")

    def __init__(self, x, y, vx, vy):
        self.x = x
        self.y = y
        self.vx = vx
        self.vy = vy

    def advance(self):
        self.x += self.vx
        self.y += self.vy
        if self.x < 0.0 or self.x > 100.0:
            self.vx = -self.vx
        if self.y < 0.0 or self.y > 100.0:
            self.vy = -self.vy


def create(depth):
    if depth == 0:
        return Tree()
    return Tree(create(depth - 1), create(depth - 1))


def main():
    nodes = 0
    for _ in range(100):
        nodes += create(14).count()
    print(nodes)

    balls = []
    for i in range(1, 1001):
        balls.append(Ball(i / 10.0, i / 20.0, i / 1000.0, 1.0 - i / 700.0))
    for _ in range(10000):
        for ball in balls:
            ball.advance()
    sum = 0.0
    for ball in balls:
        sum += ball.x * ball.y
    print(int(sum))


main()
