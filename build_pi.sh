#!/usr/bin/env bash
set -euo pipefail
export CC="${CC:-clang}"
export CFLAGS="${CFLAGS:--std=c11 -O3 -Wall -Wextra -pthread}"
if [ -f Makefile ]; then make clean && make; fi
