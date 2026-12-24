# Plus longue suite de Collatz, puis surface de l'ensemble de Mandelbrot.
def longueur(depart):
    n = depart
    etapes = 1
    while n != 1:
        if n % 2 == 0:
            n = n // 2
        else:
            n = 3 * n + 1
        etapes += 1
    return etapes


def reste_dedans(cx, cy):
    x = 0.0
    y = 0.0
    for _ in range(200):
        x, y = x * x - y * y + cx, 2.0 * x * y + cy
        if x * x + y * y > 4.0:
            return False
    return True


def main():
    record = 0
    meilleur = 0
    for n in range(1, 1000001):
        l = longueur(n)
        if l > record:
            record = l
            meilleur = n
    print(meilleur)
    print(record)

    dedans = 0
    for i in range(600):
        for j in range(600):
            if reste_dedans(i / 200.0 - 2.0, j / 200.0 - 1.5):
                dedans += 1
    print(dedans)


main()
