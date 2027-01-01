#!/bin/sh
# Builds and runs the tests on this computer, with the address and undefined-behaviour checkers on.
cd "$(dirname "$0")/.." || exit 1
mkdir -p build
${CC:-cc} -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -Icore -Itest \
  core/*.c test/fake.c test/test.c -lm -o build/test && time ./build/test
