# Cv2 Printer (C++)

> **⚠️ Version bêta**
> Tout est encore en bêta : tout ne marchera pas forcément du premier coup. Un print peut s'arrêter, laisser des traits ou des trous. Les réglages et le format du texte peuvent encore changer.

Appli Windows pour le printer CV2 de Rec Room. Elle transforme une image en texte à coller dans le jeu, puis règle les couleurs des markers toute seule.

## Ce qu'elle fait

- **Encodeur** : une image devient du texte. Une ligne du texte = une ligne du dessin, `0` = vide, et la dernière ligne est `./stop`.
- **120 markers** : `1`-`9`, `A`-`Z`, `a`-`z`, puis `10` à `68` après le `z`.
- **Compression** : chaque suite s'écrit `:{Marker}.{Nombre}:`. Par exemple `0000AAAAcc` devient `:0.4:A.4:c.2:`. Avec plus de 61 couleurs, le texte est toujours compressé, car `10` en texte normal se lirait `1` puis `0`.
- **280 caractères max par ligne** : le printer du jeu ne lit qu'environ 300 caractères par ligne. Une ligne trop longue est raccourcie toute seule : ses plus petits détails prennent la couleur voisine la plus proche, et la ligne garde toujours la largeur du print.
- **Canvas complet** : l'image est mise au centre d'un canvas carré (128, 256...) et le reste est rempli de `0`.
- **Retour à la ligne** : évite d'avoir le même marker à la fin d'une ligne et au début de la suivante, sinon le marker laisse un trait.
- **Vérif et calcul** : chaque ligne est vérifiée (largeur et nombre de caractères). « Voir le calcul » montre l'addition des `{Nombre}` de chaque ligne.
- **Import des couleurs** : les couleurs de l'image vont dans l'onglet Import. Le programme refait les clics enregistrés pour chaque marker (F6 tester, F7 lancer, F8 capturer, F9 arrêter).

## Fabriquer le .exe

Il faut Visual Studio avec les outils C++ (MSVC) et le Windows SDK.

```
build.bat           → Cv2 Printer CPP.exe       (la version normale)
build.bat test      → Cv2 Printer CPP Test.exe  (la version test)
```

Ajoute `nopause` pour ne pas attendre à la fin. Le `.exe` est créé dans le dossier au-dessus de `cpp`.

La version test a les mêmes fonctions, avec ses propres réglages (`cv2printer_test.json`). Elle sert à essayer avant de mettre dans la version normale.

## Tests de l'encodeur

```
cd test
cl /nologo /std:c++20 /O2 /utf-8 /EHsc /I..\src encoder_test.cpp
encoder_test.exe
```

À lancer depuis une invite de commandes Visual Studio (x64).

## Fichiers

| Fichier | Rôle |
| --- | --- |
| `src/main.cpp` | la fenêtre et les pages (Encodeur, Import des couleurs, Aide) |
| `src/encoder.h` | l'encodeur : image → lignes de texte, compression, vérif |
| `src/automation.h` | les clics et touches pour l'import des couleurs |
| `src/platform.h`, `src/common.h`, `src/json.h` | Windows, outils communs, réglages JSON |
| `test/encoder_test.cpp` | les tests de l'encodeur |
| `third_party/imgui` | [Dear ImGui](https://github.com/ocornut/imgui) (licence MIT) |

Les réglages (`cv2printer.json`) et la dernière image sont enregistrés à côté du `.exe`.
