#!/bin/sh
# Builds build/dinput8.dll (the loader) and build/Mods/*.dll with w64devkit's 32-bit gcc.
#   sh build.sh          build
#   sh build.sh test     also run the mod's code against the real game file, and the loader in a stand-in game
# W64DEVKIT is where w64devkit (the x86 version) is, GAME_EXE is the game.
cd "$(dirname "$0")" || exit 1
PATH="$(cd "${W64DEVKIT:-../buildtools/w64devkit}" && pwd)/bin:$PATH"
GAME_EXE="${GAME_EXE:-C:/games/Megaton Rainfall/MegatonRainfall.exe}"
C="gcc -O2 -Wall -Wextra -static-libgcc -Wl,--kill-at -Wl,--dynamicbase -Wl,--nxcompat -s"
# These two numbers identify the exact MegatonRainfall.exe the mod was written for.
GAME="-DEXE_TIMESTAMP=0x5d5d3a54u -DEXE_SIZE=0x71b000u"
mkdir -p build/Mods
$C -shared -o build/dinput8.dll loader.c -lgdi32 -ldxguid -luuid & a=$!
$C $GAME -shared -o build/Mods/villain_sandbox.dll villain_sandbox.c & b=$!
$C -shared -o build/first_mod.dll first_mod.c & c=$!
wait $a && wait $b && wait $c || exit 1
[ "$1" = test ] || exit 0

mod_test() {
    rm -f build/mod_test.exe
    gcc -O1 -Wall $GAME -Wl,--image-base,0x10000000 -Wl,--disable-dynamicbase -o build/mod_test.exe mod_test.c 2>&1 | grep -v 'section attributes\|Assembler messages'
    timeout 60 build/mod_test.exe "$GAME_EXE"
}
loader_test() {
    rm -rf testrun; mkdir -p testrun/Mods
    $C -DLOADER_TEST -shared -o testrun/dinput8.dll loader.c -lgdi32 -ldxguid -luuid && cp build/first_mod.dll testrun/Mods/ &&
    $C -o testrun/MegatonRainfall.exe host_test.c -ld3d11 -ldinput8 -ldxguid -luuid || return 1
    (cd testrun && ./MegatonRainfall.exe; r=$?; cat Mods/loader_log.txt; ls Mods; exit $r)
}
mod_test & a=$!
loader_test & b=$!
wait $a; ra=$?; wait $b; rb=$?
[ $ra = 0 ] && [ $rb = 0 ]
