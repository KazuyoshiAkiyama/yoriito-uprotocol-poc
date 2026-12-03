#!/bin/sh
# Fetch third-party sources that are built as part of this project.
set -e
cd "$(dirname "$0")/.."
mkdir -p .deps
[ -d .deps/zenoh-pico ] || git clone --depth 1 https://github.com/eclipse-zenoh/zenoh-pico.git .deps/zenoh-pico
if [ ! -d .deps/raylib ]; then
  curl -sL https://github.com/raysan5/raylib/archive/refs/tags/5.5.tar.gz -o /tmp/raylib.tar.gz
  tar xzf /tmp/raylib.tar.gz -C .deps && mv .deps/raylib-5.5 .deps/raylib
fi
echo "deps ready in .deps/"
