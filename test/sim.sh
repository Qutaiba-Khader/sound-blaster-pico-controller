#!/bin/sh
# Starts the simulator: test/sim.sh [port]
cd "$(dirname "$0")/.." || exit 1
mkdir -p build
${CC:-cc} -std=gnu11 -g -O1 -Wall -Wextra -Wno-format-truncation -fsanitize=address,undefined -Icore -Itest core/*.c test/fake.c test/sim.c -lm -o build/sim && exec ./build/sim "${1:-8080}"
