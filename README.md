# Universal Encoder

**English** · [Français](#français)

> **⚠️ Beta**
> Everything is still in beta: it may not all work on the first try. A print can stop early, leave strokes or gaps. Settings and the text format can still change.

A Windows app for the CV2 printers in MeowNet. It turns an image into text you paste in the printer's red data table, then sets the marker colors for you. The app is in English and French (FR / EN button).

It works with two printers. Pick yours with the switch at the top:

| Printer | How the text is read |
| --- | --- |
| **Luna Printer** | horizontally, line by line |
| **Qol Printer** | vertically, column by column |

## Download

Get `UniversalEncoder.exe` from the [Releases](../../releases) page and run it. Nothing to install.

**In MeowNet:** for Luna Printer, don't forget to get all the Luna Printer inventions.

## How to use it

1. Open, paste (Ctrl+V) or drop an image, then choose the size of the drawing.
2. In **Color Import**, choose the clicks for your screen, then press F7 in the game to set all the marker colors.
3. Back in **Encoder**, click **Copy part 1** and paste it in the first data table. Do the same for each part: one part = one data table.
4. Start the print.

## Features

- **Up to 100 colors**, one symbol per marker: `①` to `⑳`, `⑴` to `⒇`, `⒈` to `⒛`, `⒜` to `⒵`, then `Ⓐ` to `Ⓝ`. The palette can keep the exact colors of the image, or use only as many as it needs.
- **Several data tables** — **Lines per part** sets how many lines go in each data table. Every part ends with an empty line, so the printer knows it must go to the next one.
- **Lines of 512 characters at most**, because a data table cell keeps no more than that. A piece is never cut in two.
- **Checked text** — The app reads its own text back before you can copy it. **Check paste** compares what is in the game with what you copied.
- **Color import** — The app repeats the clicks for each marker. Ready-made clicks for 1920 × 1080 and 2560 × 1440, **Auto** for the size of the game window (16:9 screens), or your own clicks. F6 tests one color, F7 runs them all, F8 captures a position, F9 stops.
- **Preview** — Mouse wheel to zoom, left-click drag to move, double-click to see the whole image. **Printer view** shows the text as the printer will read it, **Simulate** plays the print, and **Expand** shows the numbered lines of each data table.

## Text format

A piece is `{Symbol}{Number}:`, where the number counts the cells **after** the first one: `①0:` is 1 cell of color 1, `①4:` is 5 cells. A run can continue on the next line (Luna Printer) or column (Qol Printer), so the printer has to count the cells to know when to turn. There is no empty cell: transparency becomes white.

This format comes from `Encoder.py` by **ooflord**, who made Qol Printer. Thanks!

## Build

You need Visual Studio with the C++ tools (MSVC) and the Windows SDK.

```
build.bat horizontal     → UniversalEncoder.exe
```

Add `nopause` to skip the pause at the end. The `.exe` is created in the folder above the repository.

`build.bat` alone still builds the older `LunaEncoder.exe`: 120 markers, one line of text per line of the drawing, pieces written `:{Marker}.{Number}:` and `./stop` on the last line. The [clicks-1920x1080](clicks-1920x1080) folder is for that version. Universal Encoder already has these clicks.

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
| `src/main.cpp` | the window and the pages (Encoder, Color Import, Help) |
| `src/encoder.h` | the encoder: image → lines of text, checks |
| `src/fidelity.h` | fitting of long compressed lines (LunaEncoder.exe) |
| `src/automation.h` | clicks and keys for the color import |
| `src/platform.h`, `src/common.h`, `src/json.h` | Windows, shared tools, JSON settings |
| `unit-tests/encoder_test.cpp` | encoder tests |
| `third_party/imgui` | [Dear ImGui](https://github.com/ocornut/imgui) (MIT license) |

Settings (`cv2printer_horizontal.json`) and the last image (`last_image_horizontal.png`) are saved next to the `.exe`.

---

## Français

**[English](#universal-encoder)** · Français

> **⚠️ Version bêta**
> Tout est encore en bêta : tout ne marchera pas forcément du premier coup. Un print peut s'arrêter, laisser des traits ou des trous. Les réglages et le format du texte peuvent encore changer.

Appli Windows pour les printers CV2 de MeowNet. Elle transforme une image en texte à coller dans la data table rouge du printer, puis règle les couleurs des markers toute seule. L'appli est en français et en anglais (bouton FR / EN).

Elle marche avec deux printers. Choisis le tien avec le bouton tout en haut :

| Printer | Comment le texte est lu |
| --- | --- |
| **Luna Printer** | à l'horizontale, ligne par ligne |
| **Qol Printer** | à la verticale, colonne par colonne |

### Télécharger

Prends `UniversalEncoder.exe` sur la page [Releases](../../releases) et lance-le. Rien à installer.

**Dans MeowNet :** pour Luna Printer, n'oublie pas de prendre toutes les inventions de Luna Printer.

### Comment s'en servir

1. Ouvre, colle (Ctrl+V) ou glisse une image, puis choisis la taille du dessin.
2. Dans **Import des couleurs**, choisis les clics de ton écran, puis appuie sur F7 dans le jeu pour régler toutes les couleurs des markers.
3. Reviens dans **Encodeur**, clique sur **Copier partie 1** et colle-la dans la première data table. Fais pareil pour chaque partie : une partie = une data table.
4. Lance le print.

### Ce qu'elle fait

- **Jusqu'à 100 couleurs**, un symbole par marker : `①` à `⑳`, `⑴` à `⒇`, `⒈` à `⒛`, `⒜` à `⒵`, puis `Ⓐ` à `Ⓝ`. La palette peut garder les couleurs exactes de l'image, ou n'en prendre que le nombre nécessaire.
- **Plusieurs data tables** — **Lignes par partie** règle combien de lignes vont dans chaque data table. Chaque partie finit par une ligne vide : le printer sait qu'il doit passer à la suivante.
- **Lignes de 512 caractères maximum**, car une case de la data table n'en garde pas plus. Un morceau n'est jamais coupé en deux.
- **Texte vérifié** — L'appli relit son propre texte avant de te laisser le copier. **Vérifier le collage** compare ce qu'il y a dans le jeu avec ce que tu as copié.
- **Import des couleurs** — L'appli refait les clics pour chaque marker. Clics tout prêts pour 1920 × 1080 et 2560 × 1440, **Auto** pour la taille de la fenêtre du jeu (écrans 16:9), ou tes propres clics. F6 teste une couleur, F7 les lance toutes, F8 capture une position, F9 arrête.
- **Aperçu** — Molette pour zoomer, clic gauche glissé pour déplacer, double-clic pour revoir l'image entière. **Vue printer** montre le texte comme le printer le lira, **Simuler** joue le print, et **Agrandir** affiche les lignes numérotées de chaque data table.

### Format du texte

Un morceau s'écrit `{Symbole}{Nombre}:`, où le nombre compte les cases **en plus** de la première : `①0:` = 1 case de la couleur 1, `①4:` = 5 cases. Une suite peut continuer sur la ligne (Luna Printer) ou la colonne (Qol Printer) suivante : le printer doit donc compter les cases pour savoir quand tourner. Il n'y a pas de case vide : la transparence devient blanche.

Ce format vient de `Encoder.py`, le script d'**ooflord**, qui a fait Qol Printer. Merci !

### Fabriquer le .exe

Il faut Visual Studio avec les outils C++ (MSVC) et le Windows SDK.

```
build.bat horizontal     → UniversalEncoder.exe
```

Ajoute `nopause` pour ne pas attendre à la fin. Le `.exe` est créé dans le dossier au-dessus du dépôt.

`build.bat` tout seul fabrique toujours l'ancien `LunaEncoder.exe` : 120 markers, une ligne de texte par ligne du dessin, des morceaux écrits `:{Marker}.{Nombre}:` et `./stop` sur la dernière ligne. Le dossier [clicks-1920x1080](clicks-1920x1080) est pour cette version. Universal Encoder a déjà ces clics.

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
| `src/encoder.h` | l'encodeur : image → lignes de texte, vérif |
| `src/fidelity.h` | ajustement des longues lignes compressées (LunaEncoder.exe) |
| `src/automation.h` | les clics et touches pour l'import des couleurs |
| `src/platform.h`, `src/common.h`, `src/json.h` | Windows, outils communs, réglages JSON |
| `unit-tests/encoder_test.cpp` | les tests de l'encodeur |
| `third_party/imgui` | [Dear ImGui](https://github.com/ocornut/imgui) (licence MIT) |

Les réglages (`cv2printer_horizontal.json`) et la dernière image (`last_image_horizontal.png`) sont enregistrés à côté du `.exe`.

---

## Disclaimer / Avertissement

You are responsible for what you print. I am not responsible if you get banned from MeowNet for printing explicit images.

Tu es responsable de ce que tu print. Je ne suis pas responsable si tu te fais bannir de MeowNet pour avoir print des images explicites.
