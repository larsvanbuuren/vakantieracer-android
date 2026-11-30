#!/bin/bash
# Haalt SDL2 2.32.10 (zlib-licentie) op naar android/third_party/, nodig voor de Android-build.
set -e
cd "$(dirname "$0")"
V=2.32.10
[ -d "third_party/SDL2-$V" ] && { echo "SDL2 $V staat er al"; exit 0; }
mkdir -p third_party
curl -L -o /tmp/SDL2-$V.tar.gz "https://github.com/libsdl-org/SDL/releases/download/release-$V/SDL2-$V.tar.gz"
tar -xzf /tmp/SDL2-$V.tar.gz -C third_party
rm /tmp/SDL2-$V.tar.gz
echo "SDL2 $V staat in third_party/SDL2-$V"
