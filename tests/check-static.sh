#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
#
# cppcheck on the driver and the helper. cppcheck does not read the kernel
# headers: tests/cppcheck-kernel.h stands in for the kernel macros it trips
# over. Arithmetic on void pointers is a GNU C extension the kernel relies
# on, so that check is off for kernel/. (sparse runs in tests/check-build.sh.)
set -euo pipefail

SRC=$(cd "$(dirname "$0")/.." && pwd)
command -v cppcheck >/dev/null || { echo "cppcheck is not installed (Debian/Ubuntu: cppcheck, Gentoo: dev-util/cppcheck)"; exit 1; }
cd "$SRC"
cppcheck -q --std=c11 --enable=warning,portability,performance --inline-suppr \
	--error-exitcode=1 -j"$(nproc)" -D__KERNEL__ -DMODULE \
	--include=tests/cppcheck-kernel.h \
	--suppress='arithOperationsOnVoidPointer:kernel/*' \
	kernel/trigger6_drv.c kernel/trigger6_connector.c kernel/trigger6_codec.c \
	kernel/trigger6_audio.c kernel/trigger6_model.c userspace/trigger6-fast.c
echo "ok   cppcheck $(cppcheck --version | cut -d' ' -f2): driver and helper"
