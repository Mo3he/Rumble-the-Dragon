#!/bin/bash
# Runs the whole app on this computer with a pretend device (fake_sensor.c).
# Needs the image that build.sh makes. Write a noise level to change the room:
#   echo 75 > <folder it prints>/leq
set -euo pipefail
cd "$(dirname "$0")/.."
RUNTIME=${RUNTIME:-$(command -v podman || command -v docker)}
ROOM=${ROOM:-$(mktemp -d)}
[ -f "$ROOM/leq" ] || echo 55 > "$ROOM/leq"
echo "Noise level: $ROOM/leq"
echo "Page: http://localhost:8099/index.html"
exec "$RUNTIME" run --rm -i -e REAL_LENGTH -p 127.0.0.1:8099:8099 -v "$PWD":/src:ro -v "$ROOM":/t:ro \
    dragon_game_aarch64 bash /src/tests/app_in_container.sh
