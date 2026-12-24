"""Mesure les programmes de ce dossier en Azur, Python et JavaScript.

Utilisation, depuis la racine du projet : python3 benchmarks/mesurer.py
Affiche un tableau Markdown : meilleur temps de 5 lancements, mémoire maximale et
nombre de lignes, sans les lignes vides ni les commentaires.
"""

import os
import subprocess
import sys
import tempfile
import time

DOSSIER = os.path.dirname(os.path.abspath(__file__))
AZUR = os.path.join(DOSSIER, "..", "build", "azur")
PROGRAMMES = ["calcul", "strings", "structs", "tableaux", "melange"]
LANCEMENTS = 5


def lancer(lanceur, commande):
    """Renvoie le temps en secondes, la mémoire en Mo et le texte affiché."""
    resultat = lanceur + ".txt"
    debut = time.perf_counter()
    sortie = subprocess.run([lanceur, resultat, *commande], stdout=subprocess.PIPE)
    temps = time.perf_counter() - debut
    if sortie.returncode != 0:
        sys.exit(f"échec de {commande}")
    with open(resultat) as fichier:
        return temps, int(fichier.read()) / 1024, sortie.stdout


def compter_lignes(chemin, commentaire):
    with open(chemin) as fichier:
        lignes = [ligne.strip() for ligne in fichier]
    return sum(1 for ligne in lignes if ligne and not ligne.startswith(commentaire))


def main():
    print("| Programme | Langage | Temps | Mémoire | Lignes |")
    print("| --- | --- | --- | --- | --- |")
    with tempfile.TemporaryDirectory() as temporaire:
        lanceur = os.path.join(temporaire, "memoire")
        source = os.path.join(DOSSIER, "memoire.c")
        subprocess.run(["cc", "-O1", source, "-o", lanceur], check=True)
        for nom in PROGRAMMES:
            source = os.path.join(DOSSIER, nom)
            copie = os.path.join(temporaire, nom + ".azr")
            with open(source + ".azr") as entree, open(copie, "w") as sortie:
                sortie.write(entree.read())
            subprocess.run([AZUR, "build", copie], check=True)
            langages = [
                ("Azur", [os.path.join(temporaire, nom)], ".azr", "--"),
                ("Python", ["python3", source + ".py"], ".py", "#"),
                ("JavaScript", ["node", source + ".js"], ".js", "//"),
            ]
            attendu = None
            for langage, commande, extension, commentaire in langages:
                mesures = [lancer(lanceur, commande) for _ in range(LANCEMENTS)]
                texte = mesures[0][2]
                attendu = attendu or texte
                if texte != attendu:
                    sys.exit(f"{nom} : {langage} n'affiche pas la même chose qu'Azur")
                temps = min(mesure[0] for mesure in mesures)
                memoire = max(mesure[1] for mesure in mesures)
                lignes = compter_lignes(source + extension, commentaire)
                print(f"| {nom} | {langage} | {temps:.2f} s | {memoire:.1f} Mo | {lignes} |",
                      flush=True)


main()
