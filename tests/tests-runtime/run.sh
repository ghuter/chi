#!/bin/sh
# Build and run the lib/c0.h runtime helper tests.

set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cc=${CC:-cc}
bin=$(mktemp "${TMPDIR:-/tmp}/test-c0.XXXXXX")
trap 'rm -f "$bin"' EXIT INT TERM

"$cc" -std=gnu11 -Wall -Wextra -Werror "$here/test-c0.c" -o "$bin"
"$bin"
