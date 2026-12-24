#!/usr/bin/env bash
# Builds the pinned toolchain under tools/ (cc65 -> tools/bin, Mesen2 -> tools/src/Mesen2, .NET 8 -> tools/dotnet).
# No sudo needed. Run Mesen via the tools/mesen/Mesen wrapper.
set -euo pipefail
cd "$(dirname "$0")"
CC65_COMMIT=77b6484

mkdir -p src bin
if [ ! -x bin/ca65 ]; then
  [ -d src/cc65 ] || git clone https://github.com/cc65/cc65.git src/cc65
  git -C src/cc65 fetch -q --depth 1 origin "$CC65_COMMIT" 2>/dev/null || true
  git -C src/cc65 checkout -q "$CC65_COMMIT"
  make -C src/cc65 -j"$(nproc)" bin >/dev/null
  cp src/cc65/bin/{ca65,ld65,da65,od65} bin/
fi

# Mesen2 from source: the prebuilt 2.1.1 release dies with std::bad_cast on Ubuntu 26.04.
MESEN_COMMIT=b9fa69d
if [ ! -x src/Mesen2/bin/linux-x64/Release/Mesen ]; then
  [ -x dotnet/dotnet ] || { curl -sSL https://dot.net/v1/dotnet-install.sh | bash -s -- --channel 8.0 --install-dir dotnet >/dev/null; }
  [ -d src/Mesen2 ] || git clone https://github.com/SourMesen/Mesen2.git src/Mesen2
  git -C src/Mesen2 fetch -q --depth 1 origin "$MESEN_COMMIT" 2>/dev/null || true
  git -C src/Mesen2 checkout -q "$MESEN_COMMIT"
  ( export DOTNET_ROOT="$PWD/dotnet" PATH="$PWD/dotnet:$PATH" DOTNET_CLI_TELEMETRY_OPTOUT=1
    make -C src/Mesen2 -j"$(nproc)" >/dev/null )
fi

python3 -m venv ../.venv
../.venv/bin/pip -q install --upgrade pip
../.venv/bin/pip -q install -r requirements.txt
echo "toolchain ready: $(bin/ca65 --version 2>&1)"
