<h1 align="center">Universal Encoder</h1>

<p align="center">
  Turn any image into a print for <b>Luna Printer</b> and <b>Qol Printer</b> in MeowNet.
</p>

<p align="center">
  <a href="../../releases/latest"><b>⬇ Download</b></a> · <b>English</b> · <a href="#français">Français</a>
</p>

<p align="center">
  <img src="docs/app.png" alt="Universal Encoder simulating the print of an image" width="820">
</p>

> ⚠️ **Beta.** Not everything works on the first try. Start with a small image.

## Start here

1. **Download** `UniversalEncoder.exe` from the [latest release](../../releases/latest) and run it. Nothing to install. Windows only.
2. **Pick your printer** with the switch at the top.
   - **Luna Printer** prints line by line (horizontal). In MeowNet, get all the Luna Printer inventions first.
   - **Qol Printer** prints column by column (vertical).
3. **Add your image**: open it, paste it (Ctrl+V) or drop it on the window. Then choose a size.
4. **Set the colors**: in **Color Import**, pick your screen size, go in the game and press **F7**. The app sets every marker for you.
5. **Copy the text**: in **Encoder**, click the copy button and paste into the printer's **red data table**. If there are several parts, each part goes in its own data table.
6. **Print!**

## What it does

| | |
| --- | --- |
| 🎨 **Colors** | Up to 100, one per marker. Keep the exact colors of the image, or let the app choose the best ones. |
| 📋 **Big images** | The text is split into parts, one per data table. Each part ends with an empty line so the printer goes to the next one. |
| 🖱️ **Color import** | Clicks ready for 1920 × 1080 and 2560 × 1440. **Auto** adapts to the game window (16:9), and you can record your own. |
| ✅ **Checks** | The app reads its text back before you copy it. **Check paste** finds what got lost when you pasted. |
| 🔑 **Luna license** | Keep your Luna Printer key in the app so you never lose it. It is encrypted and stays on your PC. |
| 👀 **Preview** | Zoom in, look at the image as the printer will read it, or simulate the print. |

**Keys, even inside the game:** `F6` test one color · `F7` set all colors · `F8` record a mouse position · `F9` stop (you can change this one)

## Text format

For people who build printers:

- A piece is `{Symbol}{Number}:`. The number is how many cells come **after** the first one, so `①0:` is 1 cell and `①4:` is 5 cells.
- The 100 symbols are `①`–`⑳`, `⑴`–`⒇`, `⒈`–`⒛`, `⒜`–`⒵` and `Ⓐ`–`Ⓝ`.
- A run can continue on the next line or column: count the cells to know when to turn.
- A line of text has 512 characters at most, and a piece is never cut in two.
- An empty line means the end of the data table.
- There are no empty cells. Transparent areas become white.

## Build it yourself

You need Visual Studio with the C++ tools and the Windows SDK.

```
build.bat horizontal
```

`UniversalEncoder.exe` appears in the folder above the repository. `build.bat` alone builds the old `LunaEncoder.exe`, which uses another text format.

To run the tests, from a Visual Studio x64 command prompt:

```
cd unit-tests
cl /nologo /std:c++20 /O2 /utf-8 /EHsc /I..\src encoder_test.cpp
encoder_test.exe
```

---

## Français

Transforme n'importe quelle image en print pour **Luna Printer** et **Qol Printer** dans MeowNet.

> ⚠️ **Bêta.** Tout ne marche pas forcément du premier coup. Commence par une petite image.

### Pour commencer

1. **Télécharge** `UniversalEncoder.exe` dans la [dernière release](../../releases/latest) et lance-le. Rien à installer. Windows seulement.
2. **Choisis ton printer** avec le bouton tout en haut.
   - **Luna Printer** print ligne par ligne (horizontal). Dans MeowNet, prends d'abord toutes les inventions de Luna Printer.
   - **Qol Printer** print colonne par colonne (vertical).
3. **Ajoute ton image** : ouvre-la, colle-la (Ctrl+V) ou glisse-la sur la fenêtre. Choisis ensuite une taille.
4. **Règle les couleurs** : dans **Import des couleurs**, choisis la taille de ton écran, va dans le jeu et appuie sur **F7**. L'appli règle tous les markers pour toi.
5. **Copie le texte** : dans **Encodeur**, clique sur le bouton pour copier et colle dans la **data table rouge** du printer. S'il y a plusieurs parties, chacune va dans sa propre data table.
6. **Print !**

### Ce qu'elle fait

| | |
| --- | --- |
| 🎨 **Couleurs** | Jusqu'à 100, une par marker. Garde les couleurs exactes de l'image, ou laisse l'appli choisir les meilleures. |
| 📋 **Grandes images** | Le texte est coupé en parties, une par data table. Chaque partie finit par une ligne vide pour que le printer passe à la suivante. |
| 🖱️ **Import des couleurs** | Clics tout prêts pour 1920 × 1080 et 2560 × 1440. **Auto** s'adapte à la fenêtre du jeu (16:9), et tu peux enregistrer les tiens. |
| ✅ **Vérifications** | L'appli relit son texte avant que tu le copies. **Vérifier le collage** trouve ce qui s'est perdu en collant. |
| 🔑 **Licence Luna** | Garde ta clé Luna Printer dans l'appli pour ne jamais la perdre. Elle est chiffrée et reste sur ton PC. |
| 👀 **Aperçu** | Zoome, regarde l'image comme le printer va la lire, ou simule le print. |

**Touches, même dans le jeu :** `F6` tester une couleur · `F7` régler toutes les couleurs · `F8` enregistrer une position de la souris · `F9` arrêter (tu peux changer celle-ci)

### Format du texte

Pour ceux qui fabriquent des printers :

- Un morceau s'écrit `{Symbole}{Nombre}:`. Le nombre dit combien de cases viennent **après** la première : `①0:` = 1 case, `①4:` = 5 cases.
- Les 100 symboles sont `①`–`⑳`, `⑴`–`⒇`, `⒈`–`⒛`, `⒜`–`⒵` et `Ⓐ`–`Ⓝ`.
- Une suite peut continuer sur la ligne ou la colonne suivante : compte les cases pour savoir quand tourner.
- Une ligne de texte fait 512 caractères au maximum, et un morceau n'est jamais coupé en deux.
- Une ligne vide veut dire que la data table est finie.
- Il n'y a pas de case vide. Les zones transparentes deviennent blanches.

### Fabriquer l'appli soi-même

Il faut Visual Studio avec les outils C++ et le Windows SDK. Les commandes sont [les mêmes qu'en anglais](#build-it-yourself).

---

## Credits / Crédits

- The text format comes from `Encoder.py` by **ooflord**, who made Qol Printer. / Le format du texte vient de `Encoder.py`, le script d'**ooflord**, qui a fait Qol Printer.
- Interface: [Dear ImGui](https://github.com/ocornut/imgui) (MIT).

## Disclaimer / Avertissement

You are responsible for what you print. I am not responsible if you get banned from MeowNet for printing explicit images.

Tu es responsable de ce que tu print. Je ne suis pas responsable si tu te fais bannir de MeowNet pour avoir print des images explicites.
