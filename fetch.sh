#!/bin/sh
# Brings the two open engines and SDL, each at a fixed version, and lays this
# app's changes over them. No game files are involved.
set -e
cd "$(dirname "$0")"
get() { # folder address commit
    if [ ! -d "engines/$1" ]; then
        mkdir -p "engines/$1"
        git -C "engines/$1" init -q
        git -C "engines/$1" fetch -q --depth 1 "$2" "$3"
        git -C "engines/$1" checkout -q FETCH_HEAD
        [ ! -f "patches/$1.patch" ] || git -C "engines/$1" apply --whitespace=nowarn "../../patches/$1.patch"
    fi
}
get fallout1 https://github.com/alexbatalov/fallout1-ce 0609bcfd0ec40ff0571d0f57fab2821eb461dc8b
get fallout2 https://github.com/fallout2-ce/fallout2-ce 703ae70a573bcf98906198073be3fd46d38ae340
get sdl2 https://github.com/libsdl-org/SDL refs/tags/release-2.32.10
