#!/usr/bin/env bash
# Runs the built plugin against a fake game under Wine. Usage: tests/run.sh <VISE folder>
set -euo pipefail
vise=$(realpath "${1:?usage: tests/run.sh <VISE folder>}")
cd "$(dirname "$0")/.."
cxx=${CXX:-x86_64-w64-mingw32-g++-posix}
wine=$(command -v wine64 || command -v wine || echo /usr/lib/wine/wine64)
out=build/test
rm -rf "$out"
mkdir -p "$out"
flags=(-std=c++20 -O1 -static -I"$vise/sdk/include" -Itests/shim)
"$cxx" "${flags[@]}" tests/host.cpp -o "$out/host.exe"
"$cxx" "${flags[@]}" -shared -I"$vise/plugins/vise-menu/src" tests/fake_menu.cpp -o "$out/vise-menu.asi"
"$cxx" "${flags[@]}" -shared tests/fake_pad.cpp -o "$out/xinput1_4.dll"
cp build/UnrestrictedCamera.asi "$out/"
prefix=$(mktemp -d)
trap 'rm -rf "$prefix"' EXIT
cd "$out"
# Wine can crash with some inherited variables, so it gets a clean environment.
env -i HOME="$prefix" PATH="$PATH" WINEPREFIX="$prefix/wine" WINEDEBUG=-all WINEDLLOVERRIDES=xinput1_4=n "$wine" host.exe
