#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
#
# Tests for userspace/trigger6-fast that need no adapter. The helper is built
# with -Wall -Wextra -Werror and loads a stand-in libyuv (tests/stub-libyuv.c),
# so libyuv need not be installed. Device access is simulated with a regular
# file: without read permission open() fails with EACCES, as for a device
# whose uaccess ACL has not been granted yet.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(dirname "$HERE")
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
CC=${CC:-cc}
fail=0

$CC -O2 -Wall -Wextra -Werror -pthread -o "$WORK/trigger6-fast" "$SRC/userspace/trigger6-fast.c" -ldl
$CC -O2 -Wall -Wextra -Werror -shared -fPIC -o "$WORK/libyuv.so.0" "$HERE/stub-libyuv.c"
cmp -s "$SRC/userspace/trigger6-fast.c" "$SRC/packaging/debian13/trigger6-fast.c" ||
	{ echo "FAIL packaging/debian13/trigger6-fast.c differs from userspace/trigger6-fast.c"; fail=1; }
export LD_LIBRARY_PATH=$WORK

# check NAME EXPECTED-EXIT ACTUAL-EXIT LOG PATTERN
check() {
	if [ "$3" = "$2" ] && grep -q -- "$5" "$4"; then
		echo "ok   $1"
	else
		echo "FAIL $1 (exit $3, expected $2)"; sed 's/^/     | /' "$4"; fail=1
	fi
}

# 1. No adapter at all: normal end, exit code 3
set +e; "$WORK/trigger6-fast" "$WORK/missing" > "$WORK/1.log" 2>&1; rc=$?; set -e
check "missing device ends with exit code 3" 3 $rc "$WORK/1.log" "No such file"

if [ "$(id -u)" = 0 ]; then
	echo "skip access tests: root bypasses file permissions"
else
	# 2. No access yet, then the device disappears: waits, then exit code 3
	: > "$WORK/dev2"; chmod 000 "$WORK/dev2"
	"$WORK/trigger6-fast" "$WORK/dev2" > "$WORK/2.log" 2>&1 & pid=$!
	sleep 1.5; rm -f "$WORK/dev2"
	set +e; wait $pid; rc=$?; set -e
	check "waits for access, ends when the device goes" 3 $rc "$WORK/2.log" "waiting for the seat session"

	# 3. Access arrives while waiting: it carries on (and stops at the
	#    character device check, since this is a regular file)
	: > "$WORK/dev3"; chmod 000 "$WORK/dev3"
	"$WORK/trigger6-fast" "$WORK/dev3" > "$WORK/3.log" 2>&1 & pid=$!
	sleep 1.5; chmod 600 "$WORK/dev3"
	set +e; wait $pid; rc=$?; set -e
	check "carries on when access arrives" 1 $rc "$WORK/3.log" "Not a character device"

	# 4. Stopped while waiting: SIGTERM ends it at once
	: > "$WORK/dev4"; chmod 000 "$WORK/dev4"
	"$WORK/trigger6-fast" "$WORK/dev4" > "$WORK/4.log" 2>&1 & pid=$!
	sleep 1.2; kill -TERM $pid
	set +e; wait $pid; rc=$?; set -e
	check "SIGTERM while waiting" 143 $rc "$WORK/4.log" "waiting for the seat session"
fi

# 5. A regular file with access is refused
: > "$WORK/dev5"
set +e; "$WORK/trigger6-fast" "$WORK/dev5" > "$WORK/5.log" 2>&1; rc=$?; set -e
check "refuses a file that is not a character device" 1 $rc "$WORK/5.log" "Not a character device"

exit $fail
