#!/bin/sh
# Fetch third-party sources that are built as part of this project.
set -e
cd "$(dirname "$0")/.."
mkdir -p .deps
[ -d .deps/zenoh-pico ] || git clone --depth 1 --branch 1.10.2 https://github.com/eclipse-zenoh/zenoh-pico.git .deps/zenoh-pico
# zenoh-pico's peer-mode stream reader loses the frame boundary when a TCP read
# ends between the two bytes of a message length and the next read completes
# the message; the link then goes silent (powertrain-route RPC timeouts under
# load, see tests/REPRO.md). The patch is applied once; when it no longer
# applies, upstream has changed that code and the patch needs another look.
ZP_PATCH=$PWD/scripts/patches/zenoh-pico-stream-size-split.patch
if git -C .deps/zenoh-pico apply --reverse --check "$ZP_PATCH" 2>/dev/null; then
  :
elif git -C .deps/zenoh-pico apply "$ZP_PATCH"; then
  echo "zenoh-pico: applied $(basename "$ZP_PATCH")"
else
  echo "warning: $(basename "$ZP_PATCH") does not apply to this zenoh-pico; building it unpatched"
fi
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
# Prebuilt Slint package for signal-gui (same version as SLINT_VERSION in
# signal-gui/CMakeLists.txt, which verifies the SHA256 and falls back to its
# own download when the file is absent). Fetched here with curl because some
# egress proxies admit the release-asset host for curl only, and CMake's
# downloader then waits forever. Not fatal: the GUI is an optional target.
SLINT_PKG=Slint-cpp-1.19.1-Linux-x86_64.tar.gz
if [ "$(uname -sm)" = "Linux x86_64" ] && [ ! -f ".deps/$SLINT_PKG" ]; then
  if curl -fsSL --retry 3 --retry-all-errors \
       "https://github.com/slint-ui/slint/releases/download/v1.19.1/$SLINT_PKG" -o ".deps/$SLINT_PKG.part"; then
    mv ".deps/$SLINT_PKG.part" ".deps/$SLINT_PKG"
  else
    rm -f ".deps/$SLINT_PKG.part"
    echo "warning: Slint prebuilt package not downloaded; CMake will fetch Slint itself"
  fi
fi
[ -f .deps/zenoh-pico/CMakeLists.txt ] || { echo "zenoh-pico is missing"; exit 1; }
[ -f .deps/raylib/CMakeLists.txt ] || { echo "raylib is missing"; exit 1; }
echo "deps ready in .deps/"
