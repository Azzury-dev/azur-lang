# Beaucoup de petits textes, puis un long texte construit ligne par ligne.
def etiquette(n):
    return "article-" + str(n % 1000) + "/" + str(n)


def main():
    octets = 0
    egaux = 0
    precedent = ""
    for i in range(1, 2000001):
        texte = etiquette(i)
        octets += len(texte)
        if texte == etiquette(i - i % 7):
            egaux += 1
        if len(texte) > len(precedent):
            precedent = texte
    print(octets)
    print(egaux)
    print(precedent)

    rapport = ""
    for i in range(1, 20001):
        rapport = rapport + str(i) + "\n"
    print(len(rapport))


main()
