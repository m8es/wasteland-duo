#!/bin/sh
# Writes the changes in engines/ back into patches/.
set -e
cd "$(dirname "$0")"
for name in fallout1 fallout2 sdl2; do
    git -C "engines/$name" diff > "patches/$name.patch"
done
