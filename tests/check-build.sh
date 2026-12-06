#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
#
# Build the module with W=1 and sparse (C=1) against the kernel headers in
# $KSRC (default: the running kernel), also with the KUnit tests when that
# kernel has CONFIG_KUNIT, and the helper with -Wall -Wextra -Werror. Fails on
# any warning in this project's files. Warnings from the kernel's own headers
# (older sparse versions print many) are ignored.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(dirname "$HERE")
KSRC=${KSRC:-/lib/modules/$(uname -r)/build}
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0

command -v sparse >/dev/null || { echo "sparse is not installed (Debian/Ubuntu: sparse, Gentoo: dev-util/sparse)"; exit 1; }
[ -e "$KSRC/Makefile" ] || { echo "no kernel headers in $KSRC (set KSRC)"; exit 1; }

build() { # name, extra make arguments
	rm -rf "$WORK/kernel"
	cp -r "$SRC/kernel" "$WORK/kernel"
	if ! make -C "$KSRC" M="$WORK/kernel" W=1 C=1 -j"$(nproc)" "${@:2}" modules > "$WORK/$1.log" 2>&1; then
		echo "FAIL $1: build failed"; grep -E "error|Error" "$WORK/$1.log" | head -20; fail=1; return
	fi
	if grep -E "^$WORK/kernel/.*(warning|error):" "$WORK/$1.log" | sed "s|$WORK/||"; then
		echo "FAIL $1: warnings"; fail=1
	else
		echo "ok   $1 (W=1, sparse, $(basename "$(readlink -f "$KSRC")"))"
	fi
}

build module
if grep -qs '^CONFIG_KUNIT=y' "$KSRC/.config" "$KSRC/include/config/auto.conf"; then
	build module+kunit T6_KUNIT=1
else
	echo "skip module+kunit: $KSRC has no CONFIG_KUNIT"
fi

if ${CC:-cc} -O2 -Wall -Wextra -Werror -pthread -o "$WORK/trigger6-fast" \
	"$SRC/userspace/trigger6-fast.c" -ldl; then
	echo "ok   helper (-Wall -Wextra -Werror)"
else
	echo "FAIL helper"; fail=1
fi
exit $fail
