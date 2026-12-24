# Un petit jeu : des joueurs achètent, échangent et vendent des objets.
class Objet:
    __slots__ = ("nom", "prix", "usure")

    def __init__(self, nom, prix):
        self.nom = nom
        self.prix = prix
        self.usure = 0.0


class Hasard:
    __slots__ = ("etat",)

    def __init__(self, etat):
        self.etat = etat

    def tirer(self, maximum):
        self.etat = (self.etat * 16807) % 2147483647
        return self.etat % maximum + 1


class Joueur:
    __slots__ = ("nom", "argent", "sac", "allie")

    def __init__(self, nom):
        self.nom = nom
        self.argent = 1000
        self.sac = []
        self.allie = None

    def acheter(self, numero):
        prix = numero % 90 + 10
        if self.argent >= prix:
            self.argent -= prix
            self.sac.append(Objet("objet " + str(numero), prix))

    def vendre(self):
        if self.sac:
            objet = self.sac.pop()
            self.argent += int(float(objet.prix) * (1.0 - objet.usure)) + 40

    def user(self):
        for objet in self.sac:
            objet.usure = (objet.usure + 0.5) / 2.0

    def donner(self):
        if self.allie is not None and self.sac:
            self.allie.sac.append(self.sac.pop())

    def chercher(self, nom):
        for objet in self.sac:
            if objet.nom == nom:
                return objet
        return None


def main():
    hasard = Hasard(42)
    joueurs = []
    for i in range(1, 101):
        joueurs.append(Joueur("joueur " + str(i)))
        if i > 1:
            joueurs[i - 1].allie = joueurs[i - 2]

    trouves = 0
    for _ in range(2000000):
        joueur = joueurs[hasard.tirer(len(joueurs)) - 1]
        action = hasard.tirer(5)
        if action == 1:
            joueur.acheter(hasard.tirer(500))
        elif action == 2:
            joueur.vendre()
        elif action == 3:
            joueur.user()
        elif action == 4:
            joueur.donner()
        elif joueur.chercher("objet " + str(hasard.tirer(500))) is not None:
            trouves += 1

    argent = 0
    objets = 0
    for joueur in joueurs:
        argent += joueur.argent
        objets += len(joueur.sac)
    print(trouves)
    print(argent)
    print(objets)


main()
