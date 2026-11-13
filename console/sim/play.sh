#!/bin/sh
# Build and launch the desktop play-test window (needs SDL2: brew install sdl2).
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/sim
cc -std=c11 -O2 -Wall -Wextra -Iconsole -I. $(sdl2-config --cflags) \
   console/game*.c console/sim/play.c \
   $(sdl2-config --libs) -o build/sim/play
exec build/sim/play
