# Longest Collatz sequence, then area of the Mandelbrot set.
def sequence_length(start):
    n = start
    steps = 1
    while n != 1:
        if n % 2 == 0:
            n = n // 2
        else:
            n = 3 * n + 1
        steps += 1
    return steps


def stays_inside(cx, cy):
    x = 0.0
    y = 0.0
    for _ in range(200):
        x, y = x * x - y * y + cx, 2.0 * x * y + cy
        if x * x + y * y > 4.0:
            return False
    return True


def main():
    record = 0
    best = 0
    for n in range(1, 1000001):
        l = sequence_length(n)
        if l > record:
            record = l
            best = n
    print(best)
    print(record)

    inside = 0
    for i in range(600):
        for j in range(600):
            if stays_inside(i / 200.0 - 2.0, j / 200.0 - 1.5):
                inside += 1
    print(inside)


main()
