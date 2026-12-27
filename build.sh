#!/bin/bash
# Builds the .eap for 64-bit devices (aarch64).
set -euo pipefail
cd "$(dirname "$0")"
ARCH=${1:-aarch64}
RUNTIME=${RUNTIME:-$(command -v podman || command -v docker)}
"$RUNTIME" build --build-arg ARCH="$ARCH" --tag "dragon_game_$ARCH" .
ID=$("$RUNTIME" create "dragon_game_$ARCH")
trap '"$RUNTIME" rm "$ID" >/dev/null' EXIT
rm -rf build && mkdir build
"$RUNTIME" cp "$ID":/opt/app/. build/
rm -f ./*_"$ARCH".eap
mv build/*.eap . && rm -rf build
ls -lh ./*.eap
