# Vakantie Racer Android

Een nieuwe, zelfgeschreven (met Claude) engine voor **Vakantie Racer** (Davilex, 2000), waarmee je het spel op Android speelt, getest op een retroid pocket en een telefoon (Google Pixel 10). Ook speelbaar op een macbook.

> 🤖 **Dit project is volledig gevibecode met [Claude](https://claude.ai).** Alle code, het onderzoek naar het origineel en deze uitleg zijn door Claude (Anthropic) geschreven, in gesprek met de maker, die richting gaf, keuzes maakte en alles op een echte Retroid testte.

Dit is een **reimplementatie**: er zit geen code uit het originele spel in. De engine is opnieuw geschreven in C++, aan de hand van onderzoek naar hoe het origineel werkt. Hij leest de originele spelbestanden van je eigen cd.

> **Werkt alleen met de Nederlandse versie (*Vakantie Racer*).** De Duitse (*Urlaubs Raser*) en Engelse (*Holiday Racer*) uitgave zijn niet getest en werken waarschijnlijk niet goed: de engine gebruikt de Nederlandse teksten en is alleen met de Nederlandse cd gemaakt.

> **Je hebt je eigen gamefiles van Vakantie Racer nodig.**
> Deze repository en de app bevatten geen spelbestanden, plaatjes, geluiden of filmpjes uit het origineel. Bij de eerste start kies je het ISO-bestand van je cd, of een map met de inhoud van de cd. De app kopieert daaruit wat hij nodig heeft (ongeveer 240 MB).

## Wat zit erin

- Alle zes etappes, van Maastricht via Parijs, Lyon en Marseille naar de Côte d'Azur.
- **Quick Race en Vakantie Race**:
  - spelers;
  - personages;
  - moeilijkheid;
  - garage van Jacques;
  - presentator;
  - prijzenwiel;
  - eindfilmpjes.
- **Rijgedrag zoals in het origineel**:
  - fysica;
  - tegenstanders;
  - verkeer (ook kruisend en invoegend);
  - politie met achtervolgingen en aanhoudingen;
  - aanhangers;
  - bonussen;
  - schade en turbo.
- **Beeld en geluid**:
  - lucht;
  - effecten (vonken, rook, remsporen, spatten);
  - motorgeluid;
  - muziek;
  - stemmen;
  - helpteksten;
  - het introfilmpje.
- **Besturing**:
  - gamepad, met zelf in te stellen knoppen;
  - toetsenbord;
  - aanraakknoppen voor apparaten zonder knoppen.
- **Kleine toevoegingen voor gemak**:
  - auto terugzetten op de weg;
  - een camera die niet meer door muren kijkt;
  - kleinere schermresolutie voor zwakkere toestellen.

## Installeren (Android)

1. Download de APK onder **Releases** en installeer hem. Je moet installeren uit onbekende bronnen toestaan.
2. Zet het ISO-bestand van de game op je toestel, of kopieer de inhoud van de cd naar een map.
3. Open **Vakantieracer Android** en kies **Kies ISO-bestand van de cd** of **Kies map met de inhoud van de cd**.
4. Wacht tot het kopiëren klaar is en kies **Spelen**.

Een ISO maken van je cd kan met bijvoorbeeld Schijfhulpprogramma (Mac), ImgBurn (Windows) of `dd` (Linux).

Vereisten: Android 7.0 of nieuwer, OpenGL ES 3.0, 64-bit ARM (arm64-v8a).

## Compatibiliteit

Deze chipsets zijn zelf getest:

| Chipset | GPU | Getest op | Status |
|---|---|---|---|
| Qualcomm Snapdragon 8 Gen 2 | Adreno 740 | Retroid Pocket 6 | ✅ Werkt. Hier is het spel op ontwikkeld. |
| Google Tensor G5 | PowerVR D-Series DXT-48-1536 | Google Pixel 10 | ✅ Werkt (getest met v0.1.5). |
| Apple M5 Pro | Apple GPU | MacBook (desktopversie) | ✅ Werkt. |

**Mali-GPU's** (onder andere MediaTek Dimensity en Samsung Exynos): vóór v0.1.5 was hierop de weg onzichtbaar. Sinds v0.1.5 rekent de engine de posities nauwkeurig genoeg voor Mali. Dit is nog niet op een eigen Mali-toestel bevestigd. Werkt het bij jou (of juist niet)? Laat het weten via een issue, met de naam van je toestel.

## Spelen op de Mac

Voor de Mac is er geen app en geen startscherm zoals op Android. Je bouwt het spel één keer zelf en start het daarna vanuit de Terminal. De speldata lees je rechtstreeks van je eigen cd of ISO.

**1. Eenmalig: benodigdheden installeren**

Open de Terminal en installeer de ontwikkelhulpmiddelen van Apple en [Homebrew](https://brew.sh). Installeer daarna CMake en SDL2:

```bash
xcode-select --install
```

```bash
brew install cmake sdl2
```

**2. Eenmalig: het spel bouwen**

```bash
git clone https://github.com/larsvanbuuren/vakantieracer-android.git
```

```bash
cd vakantieracer-android/engine && cmake -B build && cmake --build build -j8
```

Het spel staat daarna in `engine/build/vracer`.

**3. De cd klaarzetten**

Kies een van deze twee manieren:
- **ISO of cd:** dubbelklik op het ISO-bestand, of stop de cd in de speler. Hij verschijnt als schijf **VRACER**. Het spel zoekt standaard in `/Volumes/VRACER/data`, dus je hoeft verder niets in te stellen.
- **Map:** kopieer de inhoud van de cd naar een map, bijvoorbeeld `~/VakantieRacer`. Geef bij het starten dan de `data`-map op met `--data`, zie hieronder.

**4. Starten**

Ga in de Terminal naar de map `engine` en start het spel:

```bash
./build/vracer
```

Of, als je de cd naar een map hebt gekopieerd:

```bash
./build/vracer --data ~/VakantieRacer/data
```

Het spel opent in een venster met het gewone menu. Je kunt het venster groter maken of schermvullend zetten met de groene knop. Stoppen doe je via het menu, of met ⌘Q.

Handige extra opties:
- `--etappe N --car N`: start meteen een race, zonder menu. Etappes lopen van 0 tot en met 5.
- `--mute`: zonder geluid.

Je instellingen en records worden bewaard in `~/Library/Application Support/Davilex/VakantieRacer/`. Een gamepad (bijvoorbeeld een Xbox- of PlayStation-controller) werkt ook op de Mac.

## Besturing

| Functie | Gamepad (standaard) | Toetsenbord |
|---|---|---|
| Gas | A | Pijl omhoog |
| Remmen / achteruit | X | Pijl omlaag |
| Sturen | D-pad links/rechts of linkerstick | Pijl links/rechts |
| Turbo | B | Ctrl |
| Handrem | R1 | Alt |
| Toeter | D-pad omhoog | H |
| Camera wisselen | Y | C |
| Auto terugzetten | Select | R |
| Achteruitkijken | L1 | B |
| Pauze | Start | Esc |

De knoppen kun je aanpassen via **Opties → Instellen**. Op een toestel zonder knoppen verschijnen vanzelf aanraakknoppen. Je kunt ze ook altijd aanzetten in de opties.

## Zelf bouwen

### Android

Nodig: Android SDK (API 34), NDK 27.2, CMake 3.22 en JDK 17.

```bash
cd android
./fetch_sdl.sh                    # haalt SDL2 2.32.10 op
./gradlew assemblePortDebug       # APK: app/build/outputs/apk/port/debug/app-port-debug.apk
```

Zet in `android/local.properties` het pad naar je SDK (`sdk.dir=...`).


### Mac (en andere desktops)

Zie [Spelen op de Mac](#spelen-op-de-mac) voor de stappen. Op andere desktops gaat het net zo: CMake en SDL2 installeren, bouwen in `engine` en starten met `--data /pad/naar/cd/data`. De engine is ontwikkeld op macOS. Linux en Windows zijn niet getest, maar er is weinig Mac-specifieke code.

## Hoe het gemaakt is

De engine is stap voor stap opnieuw opgebouwd:
1. Eerst zijn de bestandsformaten uitgezocht: het archief `rcs.IMG`, de wegen (`.rmp`/`.pmp`), objecten, paden, modellen en de Delphi-formulieren van het menu.
2. Daarna is het gedrag van het origineel bestudeerd: fysica, tegenstanders, politie, camera en schermvolgorde.
3. Waar het origineel niet te achterhalen was, is een eigen invulling gekozen die zo dicht mogelijk bij het origineel blijft.

De map `tools/` bevat de Python-hulpmiddelen die daarbij zijn gebruikt. Die lezen alleen bestanden van je eigen cd.

## Bekende beperkingen

- Alleen getest met de Nederlandse cd, op een Retroid Pocket 6, een Google Pixel 10 en macOS (zie Compatibiliteit).
- Een paar onderdelen zijn een benadering in plaats van een exacte kopie. Een voorbeeld is wat een politieauto doet na een achtervolging.

## Licentie

De code in deze repository valt onder de **GNU General Public License v3.0** (zie [LICENSE](LICENSE)).

Gebruikte software van anderen staat in [THIRD_PARTY.md](THIRD_PARTY.md).

*Vakantie Racer* is een spel van Davilex Games. Dit project is niet verbonden aan Davilex of de rechthebbenden. Alle rechten op het originele spel, de naam, de plaatjes, geluiden, muziek en filmpjes liggen bij hen. Gebruik dit project alleen met een cd die je zelf bezit.
