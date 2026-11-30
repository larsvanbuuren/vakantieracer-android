# Software van anderen

| Onderdeel | Waar | Licentie |
|---|---|---|
| [SDL2](https://www.libsdl.org/) 2.32.10 | `android/fetch_sdl.sh` haalt de broncode op; de Java-bestanden in `android/app/src/main/java/org/libsdl/app/` komen ongewijzigd uit SDL | zlib |
| [PL_MPEG](https://github.com/phoboslab/pl_mpeg) (Dominic Szablewski) | `engine/third_party/pl_mpeg.h`, voor het introfilmpje | MIT |
| Gradle Wrapper | `android/gradlew`, `android/gradle/wrapper/` | Apache 2.0 |

De Cinepak-decoder (personagefilmpjes), de TrueType-lezer (menulettertype uit de spelbestanden), de WinHelp-lezer en de ISO 9660-lezer in het startscherm zijn zelf geschreven.
