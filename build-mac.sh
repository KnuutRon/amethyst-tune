#!/bin/bash
# Builds Amethyst Tune (AU + VST3 + Standalone) as a universal binary, installs
# the plugins into ~/Library/Audio/Plug-Ins, runs the unit tests (Debug build)
# and validates the AU with auval.
#
# Requirements: Xcode Command Line Tools (xcode-select --install) and CMake (brew install cmake)
# Usage: ./build-mac.sh            build + test + auval
#        ./build-mac.sh --no-tests just build the plugins
set -e
cd "$(dirname "$0")"

if ! command -v cmake >/dev/null 2>&1; then
    echo "CMake not found. Install it with:  brew install cmake"
    exit 1
fi
JOBS="$(sysctl -n hw.ncpu)"

if [ "$1" != "--no-tests" ]; then
    echo "== Unit tests (Debug) =="
    cmake -B build-debug -DCMAKE_BUILD_TYPE=Debug
    cmake --build build-debug --target AmethystTuneTests -j"$JOBS"
    ./build-debug/AmethystTuneTests_artefacts/Debug/AmethystTuneTests
fi

echo "== Plugins (Release, universal) =="
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DAMETHYST_BUILD_TESTS=OFF
cmake --build build --config Release -j"$JOBS"

if [ "$1" != "--no-tests" ]; then
    echo "== auval =="
    killall -9 AudioComponentRegistrar 2>/dev/null || true
    auval -strict -v aufx Amtn Amth
fi

echo ""
echo "Done! Installed to:"
echo "  ~/Library/Audio/Plug-Ins/VST3/Amethyst Tune.vst3"
echo "  ~/Library/Audio/Plug-Ins/Components/Amethyst Tune.component"
echo ""
echo "Now open FL Studio -> Options -> Manage plugins -> Find more plugins."
