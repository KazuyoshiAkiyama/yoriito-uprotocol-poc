#!/bin/sh
# Fetch third-party sources that are built as part of this project.
set -e
cd "$(dirname "$0")/.."
mkdir -p .deps
[ -d .deps/zenoh-pico ] || git clone --depth 1 https://github.com/eclipse-zenoh/zenoh-pico.git .deps/zenoh-pico
[ -d .deps/raylib ] || git clone --depth 1 --branch 5.5 https://github.com/raysan5/raylib.git .deps/raylib
echo "deps ready in .deps/"
