# Arbres créés puis abandonnés, et billes qui rebondissent dans une boîte.
class Arbre:
    __slots__ = ("gauche", "droite")

    def __init__(self, gauche=None, droite=None):
        self.gauche = gauche
        self.droite = droite

    def compter(self):
        total = 1
        if self.gauche is not None:
            total += self.gauche.compter()
        if self.droite is not None:
            total += self.droite.compter()
        return total


class Bille:
    __slots__ = ("x", "y", "vx", "vy")

    def __init__(self, x, y, vx, vy):
        self.x = x
        self.y = y
        self.vx = vx
        self.vy = vy

    def avancer(self):
        self.x += self.vx
        self.y += self.vy
        if self.x < 0.0 or self.x > 100.0:
            self.vx = -self.vx
        if self.y < 0.0 or self.y > 100.0:
            self.vy = -self.vy


def creer(profondeur):
    if profondeur == 0:
        return Arbre()
    return Arbre(creer(profondeur - 1), creer(profondeur - 1))


def main():
    noeuds = 0
    for _ in range(100):
        noeuds += creer(14).compter()
    print(noeuds)

    billes = []
    for i in range(1, 1001):
        billes.append(Bille(i / 10.0, i / 20.0, i / 1000.0, 1.0 - i / 700.0))
    for _ in range(10000):
        for bille in billes:
            bille.avancer()
    somme = 0.0
    for bille in billes:
        somme += bille.x * bille.y
    print(int(somme))


main()
