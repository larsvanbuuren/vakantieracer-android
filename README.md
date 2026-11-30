# Vakantieracer Android

Een nieuwe, zelfgeschreven engine voor **Vakantie Racer** (Davilex, 2000), waarmee je het spel op Android speelt, bijvoorbeeld op een Retroid Pocket of een telefoon. Het spel draait ook op de Mac.

> 🤖 **Dit project is volledig gevibecode met [Claude](https://claude.ai).** Alle code, het onderzoek naar het origineel en deze uitleg zijn door Claude (Anthropic) geschreven, in gesprek met de maker, die richting gaf, keuzes maakte en alles op een echte Retroid testte.

Dit is een **reimplementatie**: er zit geen code uit het originele spel in. De engine is opnieuw geschreven in C++, aan de hand van onderzoek naar hoe het origineel werkt. Hij leest de originele spelbestanden van je eigen cd.

> **Je hebt je eigen cd van Vakantie Racer nodig.**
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
2. Zet het ISO-bestand van je cd op je toestel, of kopieer de inhoud van de cd naar een map.
3. Open **Vakantieracer Android** en kies **Kies ISO-bestand van de cd** of **Kies map met de inhoud van de cd**.
4. Wacht tot het kopiëren klaar is en kies **Spelen**.

Een ISO maken van je cd kan met bijvoorbeeld Schijfhulpprogramma (Mac), ImgBurn (Windows) of `dd` (Linux).

Vereisten: Android 7.0 of nieuwer, OpenGL ES 3.0, 64-bit ARM (arm64-v8a).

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

Er zijn twee varianten:
- **port**: de app uit Releases, met het startscherm waarin je je eigen cd kiest. `./gradlew assemblePortRelease` ondertekent met de sleutel uit `signing/keystore.properties` (niet in deze repository; zonder dat bestand blijft de release-APK onondertekend).
- **prive**: start meteen het spel en verwacht de spelbestanden al op het toestel. Handig om te ontwikkelen, samen met `deploy.sh`.

### Mac (en andere desktops)

Nodig: CMake en SDL2 (bijvoorbeeld `brew install sdl2 cmake`).

```bash
cd engine
cmake -B build && cmake --build build -j8
./build/vracer /pad/naar/cd/data
```

Geef als map de `data`-map van de cd (of van een gekoppeld ISO). De engine is ontwikkeld op macOS. Linux en Windows zijn niet getest, maar er is weinig Mac-specifieke code.

## Hoe het gemaakt is

De engine is stap voor stap opnieuw opgebouwd:
1. Eerst zijn de bestandsformaten uitgezocht: het archief `rcs.IMG`, de wegen (`.rmp`/`.pmp`), objecten, paden, modellen en de Delphi-formulieren van het menu.
2. Daarna is het gedrag van het origineel bestudeerd: fysica, tegenstanders, politie, camera en schermvolgorde.
3. Waar het origineel niet te achterhalen was, is een eigen invulling gekozen die zo dicht mogelijk bij het origineel blijft.

De map `tools/` bevat de Python-hulpmiddelen die daarbij zijn gebruikt. Die lezen alleen bestanden van je eigen cd.

## Bekende beperkingen

- Alleen getest op een Retroid Pocket 6 en op macOS.
- De zesde, vergrendelde auto ziet er nog niet goed uit.
- Een paar onderdelen zijn een benadering in plaats van een exacte kopie. Een voorbeeld is wat een politieauto doet na een achtervolging.

## Licentie

De code in deze repository valt onder de **GNU General Public License v3.0** (zie [LICENSE](LICENSE)).

Gebruikte software van anderen staat in [THIRD_PARTY.md](THIRD_PARTY.md).

*Vakantie Racer* is een spel van Davilex Games. Dit project is niet verbonden aan Davilex of de rechthebbenden. Alle rechten op het originele spel, de naam, de plaatjes, geluiden, muziek en filmpjes liggen bij hen. Gebruik dit project alleen met een cd die je zelf bezit.
