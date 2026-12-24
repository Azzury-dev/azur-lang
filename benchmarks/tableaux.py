# Crible des nombres premiers, produit de matrices et tri rapide.
def compter_premiers(limite):
    premier = []
    for i in range(limite + 1):
        premier.append(i > 1)
    total = 0
    for i in range(2, limite + 1):
        if premier[i]:
            total += 1
            for multiple in range(i * i, limite + 1, i):
                premier[multiple] = False
    return total


def matrice(n, graine):
    return [[float((i * graine + j) % 10) for j in range(1, n + 1)] for i in range(1, n + 1)]


def multiplier(a, b):
    resultat = []
    for i in range(len(a)):
        ligne = []
        for j in range(len(b[0])):
            somme = 0.0
            for k in range(len(b)):
                somme += a[i][k] * b[k][j]
            ligne.append(somme)
        resultat.append(ligne)
    return resultat


def trier(t, debut, fin):
    if debut >= fin:
        return
    pivot = t[(debut + fin) // 2]
    i = debut
    j = fin
    while i <= j:
        while t[i] < pivot:
            i += 1
        while t[j] > pivot:
            j -= 1
        if i <= j:
            t[i], t[j] = t[j], t[i]
            i += 1
            j -= 1
    trier(t, debut, j)
    trier(t, i, fin)


def main():
    print(compter_premiers(5000000))

    c = multiplier(matrice(300, 3), matrice(300, 7))
    print(int(c[0][0] + c[149][199] + c[299][299]))

    t = []
    x = 42
    for _ in range(1000000):
        x = (x * 16807) % 2147483647
        t.append(x)
    trier(t, 0, len(t) - 1)
    print(t[0])
    print(t[499999])


main()
