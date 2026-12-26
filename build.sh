#!/bin/sh
# Builds build/Mods/villain_sandbox.dll with w64devkit's 32-bit gcc.
#   sh build.sh          build
#   sh build.sh link     build/link/villain_sandbox.dll, that a program outside the game can play (see test_link.c)
#   sh build.sh test     also run the mod's code against the real game file
# W64DEVKIT is where w64devkit (the x86 version) is, GAME_EXE is the game.
# megaloader.h is a copy of the one in https://github.com/gruzzistaken/megaloader
cd "$(dirname "$0")" || exit 1
PATH="$(cd "${W64DEVKIT:-../buildtools/w64devkit}" && pwd)/bin:$PATH"
GAME_EXE="${GAME_EXE:-C:/games/Megaton Rainfall/MegatonRainfall.exe}"
# These two numbers identify the exact MegatonRainfall.exe the mod was written for.
GAME="-DEXE_TIMESTAMP=0x5d5d3a54u -DEXE_SIZE=0x71b000u"
# The mod reads the game's memory as all kinds of things, and the compiler may not think it never does that.
SAFE="-fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks"
mkdir -p build/Mods
[ "$1" = link ] && { mkdir -p build/link; gcc $SAFE -O2 -Wall -Wextra -DTEST_LINK -static-libgcc -Wl,--kill-at -Wl,--dynamicbase -Wl,--nxcompat -s $GAME -shared -o build/link/villain_sandbox.dll villain_sandbox.c -lgdi32; exit; }
gcc $SAFE -O2 -Wall -Wextra -static-libgcc -Wl,--kill-at -Wl,--dynamicbase -Wl,--nxcompat -s $GAME -shared -o build/Mods/villain_sandbox.dll villain_sandbox.c -lgdi32 &
mod=$!                  # the test is built at the same time
[ "$1" = test ] || { wait $mod; exit; }
rm -f build/mod_test.exe
gcc $SAFE -O1 -Wall $GAME -Wl,--image-base,0x10000000 -Wl,--disable-dynamicbase -o build/mod_test.exe mod_test.c -lgdi32 2>&1 | grep -v 'section attributes\|Assembler messages'
wait $mod || exit 1
timeout 60 build/mod_test.exe "$GAME_EXE"
