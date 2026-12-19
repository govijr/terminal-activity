#!/bin/sh
set -eu

platform=$(uname -s)
case "$platform" in
  Darwin)
    if ! command -v xcrun >/dev/null 2>&1 || ! xcrun --find clang++ >/dev/null 2>&1; then
      printf '%s\n' 'Install the Xcode Command Line Tools first: xcode-select --install' >&2
      exit 1
    fi ;;
  Linux)
    if ! command -v cmake >/dev/null 2>&1 || ! command -v c++ >/dev/null 2>&1; then
      printf '%s\n' 'Install a C++20 compiler, CMake, and the FreeType, fontconfig, libpng and zlib headers first.' >&2
      printf '%s\n' 'On Debian or Ubuntu: sudo apt install build-essential cmake libfreetype-dev libfontconfig-dev libpng-dev zlib1g-dev' >&2
      exit 1
    fi ;;
  *)
    printf '%s\n' 'terminal-activity supports macOS and Linux.' >&2
    exit 1 ;;
esac
if ! command -v curl >/dev/null 2>&1; then
  printf '%s\n' 'curl is required to download terminal-activity.' >&2
  exit 1
fi

source_url=${TERMINAL_ACTIVITY_SOURCE_URL:-https://github.com/govijr/terminal-activity/archive/refs/heads/main.tar.gz}
install_dir=${TERMINAL_ACTIVITY_INSTALL_DIR:-"$HOME/.local/bin"}
tmp_dir=$(mktemp -d "${TMPDIR:-/tmp}/terminal-activity.XXXXXXXX")
trap 'rm -rf "$tmp_dir"' EXIT HUP INT TERM
printf '%s\n' 'Downloading terminal-activity…'
curl -fsSL "$source_url" -o "$tmp_dir/source.tar.gz"
mkdir "$tmp_dir/source"
tar -xzf "$tmp_dir/source.tar.gz" -C "$tmp_dir/source" --strip-components 1
printf '%s\n' 'Building terminal-activity (this may take a minute)…'
if [ "$platform" = Darwin ]; then
  src=$tmp_dir/source
  xcrun clang++ -std=c++20 -O2 -DNDEBUG -I"$src/vendor" -I"$src/src" \
    $(ls "$src"/vendor/axtui/*.cpp | grep -Ev '_(freetype|linux)\.cpp$') $(ls "$src"/src/*.cpp | grep -v '_linux\.cpp$') \
    -framework CoreText -framework ImageIO -framework CoreGraphics -framework CoreFoundation -framework IOKit -lz \
    -o "$tmp_dir/terminal-activity"
else
  cmake -S "$tmp_dir/source" -B "$tmp_dir/build" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF >/dev/null
  cmake --build "$tmp_dir/build" -j >/dev/null
  cp "$tmp_dir/build/terminal-activity" "$tmp_dir/terminal-activity"
fi
mkdir -p "$install_dir"
install -m 755 "$tmp_dir/terminal-activity" "$install_dir/terminal-activity"
printf '\nInstalled %s/terminal-activity\n' "$install_dir"
case ":$PATH:" in
  *":$install_dir:"*) ;;
  *) printf 'Add %s to your PATH, then run terminal-activity.\n' "$install_dir" ;;
esac
