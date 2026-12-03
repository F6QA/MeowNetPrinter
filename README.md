# CV2 Printer

**English** · [Français](#français)

> **⚠️ Beta**
> Everything is still in beta: it may not all work on the first try. A print can stop early, leave strokes or gaps. Settings and the text format can still change.

A Windows app for the CV2 printer in MeowNet. It turns an image into text you paste in the game, then sets the marker colors for you. The app itself is in English and French (FR / EN button).

## Download

Get `CV2Printer.exe` from the [Releases](../../releases) page and run it. Nothing to install.

- `CV2Printer.exe`: the official version.
- `CV2Printer-Test.exe`: the test version, for experiments (its own settings).

## Features

- **Encoder**: an image becomes text. One line of text = one line of the drawing, `0` = empty, and the last line is `./stop`.
- **120 markers**: `1`-`9`, `A`-`Z`, `a`-`z`, then `10` to `68` after `z`.
- **Compression**: each run is written `:{Marker}.{Number}:`. For example `0000AAAAcc` becomes `:0.4:A.4:c.2:`. Above 61 colors the text is always compressed, because `10` in plain text would read as `1` then `0`.
- **280 characters max per line**: the in-game printer only reads about 300 characters per line. A line that is too long is shortened automatically: its smallest details take the nearest neighbour color, and the line always keeps the print width.
- **Full canvas**: the image is centered in a square canvas (128, 256...) and the rest is filled with `0`.
- **Line return**: avoids having the same marker at the end of a line and at the start of the next one, otherwise the marker leaves a stroke.
- **Check and sums**: every line is checked (width and character count). "Show the sums" adds up the `{Number}`s of each line.
- **Like the printer**: redraws the copied text the way the in-game printer reads it (at most 300 characters per line), with the Import colors. A mistake in the text or in the color list shows up (cells in magenta = no color).
- **Color import**: the image colors go to the Import tab. The app repeats your recorded clicks for each marker (F6 test, F7 run, F8 capture, F9 stop).

## Build

You need Visual Studio with the C++ tools (MSVC) and the Windows SDK.

```
build.bat           → CV2Printer.exe       (official version)
build.bat test      → CV2Printer-Test.exe  (test version)
```

Add `nopause` to skip the pause at the end. The `.exe` is created in the folder above the repository.

## Encoder tests

From a Visual Studio x64 command prompt:

```
cd unit-tests
cl /nologo /std:c++20 /O2 /utf-8 /EHsc /I..\src encoder_test.cpp
encoder_test.exe
```

## Files

| File | Role |
| --- | --- |
| `src/main.cpp` | the window and the pages (Encoder, Color import, Help) |
| `src/encoder.h` | the encoder: image → lines of text, compression, checks |
| `src/automation.h` | clicks and keys for the color import |
| `src/platform.h`, `src/common.h`, `src/json.h` | Windows, shared tools, JSON settings |
| `unit-tests/encoder_test.cpp` | encoder tests |
| `third_party/imgui` | [Dear ImGui](https://github.com/ocornut/imgui) (MIT license) |

Settings (`cv2printer.json`) and the last image (`last_image.png`) are saved next to the `.exe`.

---

## Français

**[English](#cv2-printer)** · Français

> **⚠️ Version bêta**
> Tout est encore en bêta : tout ne marchera pas forcément du premier coup. Un print peut s'arrêter, laisser des traits ou des trous. Les réglages et le format du texte peuvent encore changer.

Appli Windows pour le printer CV2 de MeowNet. Elle transforme une image en texte à coller dans le jeu, puis règle les couleurs des markers toute seule. L'appli est en français et en anglais (bouton FR / EN).

### Télécharger

Prends `CV2Printer.exe` sur la page [Releases](../../releases) et lance-le. Rien à installer.

- `CV2Printer.exe` : la version officielle.
- `CV2Printer-Test.exe` : la version test, pour les essais (avec ses propres réglages).

### Ce qu'elle fait

- **Encodeur** : une image devient du texte. Une ligne du texte = une ligne du dessin, `0` = vide, et la dernière ligne est `./stop`.
- **120 markers** : `1`-`9`, `A`-`Z`, `a`-`z`, puis `10` à `68` après le `z`.
- **Compression** : chaque suite s'écrit `:{Marker}.{Nombre}:`. Par exemple `0000AAAAcc` devient `:0.4:A.4:c.2:`. Avec plus de 61 couleurs, le texte est toujours compressé, car `10` en texte normal se lirait `1` puis `0`.
- **280 caractères max par ligne** : le printer du jeu ne lit qu'environ 300 caractères par ligne. Une ligne trop longue est raccourcie toute seule : ses plus petits détails prennent la couleur voisine la plus proche, et la ligne garde toujours la largeur du print.
- **Canvas complet** : l'image est mise au centre d'un canvas carré (128, 256...) et le reste est rempli de `0`.
- **Retour à la ligne** : évite d'avoir le même marker à la fin d'une ligne et au début de la suivante, sinon le marker laisse un trait.
- **Vérif et calcul** : chaque ligne est vérifiée (largeur et nombre de caractères). « Voir le calcul » montre l'addition des `{Nombre}` de chaque ligne.
- **Comme le printer** : redessine le texte copié comme le printer du jeu le lit (300 caractères max par ligne), avec les couleurs de l'Import. Une erreur dans le texte ou dans la liste de couleurs se voit (cases en magenta = sans couleur).
- **Import des couleurs** : les couleurs de l'image vont dans l'onglet Import. Le programme refait les clics enregistrés pour chaque marker (F6 tester, F7 lancer, F8 capturer, F9 arrêter).

### Fabriquer le .exe

Il faut Visual Studio avec les outils C++ (MSVC) et le Windows SDK.

```
build.bat           → CV2Printer.exe       (la version officielle)
build.bat test      → CV2Printer-Test.exe  (la version test)
```

Ajoute `nopause` pour ne pas attendre à la fin. Le `.exe` est créé dans le dossier au-dessus du dépôt.

### Tests de l'encodeur

Depuis une invite de commandes Visual Studio (x64) :

```
cd unit-tests
cl /nologo /std:c++20 /O2 /utf-8 /EHsc /I..\src encoder_test.cpp
encoder_test.exe
```

### Fichiers

| Fichier | Rôle |
| --- | --- |
| `src/main.cpp` | la fenêtre et les pages (Encodeur, Import des couleurs, Aide) |
| `src/encoder.h` | l'encodeur : image → lignes de texte, compression, vérif |
| `src/automation.h` | les clics et touches pour l'import des couleurs |
| `src/platform.h`, `src/common.h`, `src/json.h` | Windows, outils communs, réglages JSON |
| `unit-tests/encoder_test.cpp` | les tests de l'encodeur |
| `third_party/imgui` | [Dear ImGui](https://github.com/ocornut/imgui) (licence MIT) |

Les réglages (`cv2printer.json`) et la dernière image (`last_image.png`) sont enregistrés à côté du `.exe`.
