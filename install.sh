#!/bin/sh
set -eu

if [ "$(uname -s)" != Darwin ]; then
  printf '%s\n' 'terminal-activity currently supports macOS only.' >&2
  exit 1
fi
if ! command -v xcrun >/dev/null 2>&1 || ! xcrun --find clang++ >/dev/null 2>&1; then
  printf '%s\n' 'Install the Xcode Command Line Tools first: xcode-select --install' >&2
  exit 1
fi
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
xcrun clang++ -std=c++20 -O2 -DNDEBUG -I"$tmp_dir/source/vendor" -I"$tmp_dir/source/src" \
  "$tmp_dir"/source/vendor/axtui/*.cpp "$tmp_dir"/source/src/*.cpp \
  -framework CoreText -framework ImageIO -framework CoreGraphics -framework CoreFoundation -lz \
  -o "$tmp_dir/terminal-activity"
mkdir -p "$install_dir"
install -m 755 "$tmp_dir/terminal-activity" "$install_dir/terminal-activity"
printf '\nInstalled %s/terminal-activity\n' "$install_dir"
case ":$PATH:" in
  *":$install_dir:"*) ;;
  *) printf 'Add %s to your PATH, then run terminal-activity.\n' "$install_dir" ;;
esac
