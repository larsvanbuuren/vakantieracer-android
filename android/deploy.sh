#!/bin/bash
# Bouwt de APK, installeert hem op de aangesloten Retroid (USB-foutopsporing aan) en start het spel.
#   ./deploy.sh                 bouwen + installeren + starten
#   ./deploy.sh --data          ook de speldata (opnieuw) kopiëren vanaf de gekoppelde ISO
#   ./deploy.sh --args "--etappe 3 --car 0"   opties voor het spel instellen (met --etappe: zonder menu)
#   ./deploy.sh --args ""       opties leegmaken (start weer met het menu)
#   ./deploy.sh --port          de deelbare variant (nl.prive.vakantieracer.port, zonder spelbestanden;
#                               de gebruiker kiest zijn eigen cd/ISO in het startscherm). Los van de eigen app.
# Release-APK voor GitHub (ondertekend met ../signing/, niet in git):  ./gradlew assemblePortRelease
#   → app/build/outputs/apk/port/release/app-port-release.apk
# Log meelezen: ~/Library/Android/sdk/platform-tools/adb logcat -s SDL/APP
set -e
cd "$(dirname "$0")"
export JAVA_HOME=/opt/homebrew/opt/openjdk@17
ADB="$HOME/Library/Android/sdk/platform-tools/adb"
if [ "$1" = "--port" ]; then
  ./gradlew --no-daemon -q assemblePortDebug
  "$ADB" install -r app/build/outputs/apk/port/debug/app-port-debug.apk
  "$ADB" shell am start -n nl.prive.vakantieracer.port/nl.prive.vrport.LauncherActivity > /dev/null
  echo "port gestart"
  exit 0
fi
PKG=nl.prive.vakantieracer
DIR=/sdcard/Android/data/$PKG/files

./gradlew --no-daemon -q assemblePriveDebug
"$ADB" install -r app/build/outputs/apk/prive/debug/app-prive-debug.apk
"$ADB" shell mkdir -p "$DIR/data"

while [ $# -gt 0 ]; do
  case "$1" in
    --data)
      SRC=/Volumes/VRACER/data
      [ -d "$SRC" ] || { echo "ISO niet gekoppeld: hdiutil attach -readonly -nobrowse \"../Vakantie Racer.iso\""; exit 1; }
      # alleen wat de engine nodig heeft (geen filmpjes)
      for f in "$SRC"/*; do
        case "$f" in *MenuData|*.mpg|*.avi|*.AVI|*.MPG) continue ;; esac
        "$ADB" push "$f" "$DIR/data/" > /dev/null
      done
      # introfilmpje (MPEG-1, pl_mpeg); de overige .mpg/.avi blijven achterwege
      "$ADB" push /Volumes/VRACER/data/intro1.mpg "$DIR/data/" > /dev/null
      # helpteksten (hoofdmap van de cd; het menu leest data/VRACER.HLP)
      "$ADB" push /Volumes/VRACER/VRACER.HLP "$DIR/data/" > /dev/null
      # menu: Menu.exe (lay-out, knoppen, lettertypes), bitmaps, ini's, geluiden en de personagefilmpjes (.avi, Cinepak)
      "$ADB" shell mkdir -p "$DIR/data/MenuData"
      for f in "$SRC"/MenuData/*; do
        "$ADB" push "$f" "$DIR/data/MenuData/" > /dev/null
      done
      echo "data gekopieerd (incl. menu)"
      ;;
    --args)
      shift
      echo "$1" > /tmp/vracer_args.txt
      "$ADB" push /tmp/vracer_args.txt "$DIR/" > /dev/null
      echo "opties: $1"
      ;;
  esac
  shift
done

"$ADB" shell am force-stop $PKG
"$ADB" shell am start -n $PKG/org.libsdl.app.SDLActivity > /dev/null
echo "gestart"
