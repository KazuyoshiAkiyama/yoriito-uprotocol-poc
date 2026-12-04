#!/bin/sh
# Fetch third-party sources that are built as part of this project.
set -e
cd "$(dirname "$0")/.."
mkdir -p .deps
[ -d .deps/zenoh-pico ] || git clone --depth 1 https://github.com/eclipse-zenoh/zenoh-pico.git .deps/zenoh-pico
if [ ! -f .deps/raylib/CMakeLists.txt ]; then
  rm -rf .deps/raylib .deps/raylib-5.5
  # Release tarball first (fast); some networks/proxies only allow git, so
  # fall back to a shallow clone of the same tag. A failed download must not
  # pass silently: without raylib the plant cannot be built.
  if curl -fsSL https://github.com/raysan5/raylib/archive/refs/tags/5.5.tar.gz -o /tmp/raylib.tar.gz \
     && tar xzf /tmp/raylib.tar.gz -C .deps 2>/dev/null \
     && mv .deps/raylib-5.5 .deps/raylib; then
    :
  else
    echo "raylib tarball unavailable, cloning tag 5.5 instead"
    rm -rf .deps/raylib .deps/raylib-5.5
    git clone --depth 1 --branch 5.5 https://github.com/raysan5/raylib.git .deps/raylib
  fi
fi
[ -f .deps/zenoh-pico/CMakeLists.txt ] || { echo "zenoh-pico is missing"; exit 1; }
[ -f .deps/raylib/CMakeLists.txt ] || { echo "raylib is missing"; exit 1; }
echo "deps ready in .deps/"
