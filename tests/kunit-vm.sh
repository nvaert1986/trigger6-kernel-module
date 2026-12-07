#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
#
# Run the driver's KUnit tests in a QEMU VM with a KASAN kernel.
#
# Downloads a pinned Linux LTS release (checked against its SHA-256), builds
# it once with tests/kunit-vm.config into the cache directory, builds
# trigger6.ko with T6_KUNIT=1 against it, boots it with a tiny initramfs that
# loads the module, and checks the KTAP results and the kernel log.
#
# Environment:
#   T6_KUNIT_CACHE  cache directory (default: ~/.cache/trigger6-kunit); the
#                   kernel tree needs a few GB while it builds
#   T6_VM_LOCK      optional lock file, held shared while QEMU runs
#   JOBS            parallel build jobs (default: nproc)
#
# Needs: gcc, make, flex, bison, bc, perl, libelf and openssl headers, curl,
# sha256sum, a static libc (for the VM's /init) and qemu-system-x86_64. Uses
# KVM when /dev/kvm is usable, otherwise QEMU's slower emulation.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
# The kernel version and its SHA-256 are pinned in kunit-vm.config.
read -r KV KSHA < <(sed -n 's/^# kernel: \([^ ]*\) sha256 \([0-9a-f]*\)$/\1 \2/p' "$HERE/kunit-vm.config") || true
[ -n "$KV" ] && [ -n "$KSHA" ] || { echo "no '# kernel:' line in kunit-vm.config"; exit 1; }
KURL=https://cdn.kernel.org/pub/linux/kernel/v${KV%%.*}.x/linux-$KV.tar.xz
SRC=$(dirname "$HERE")
CACHE=${T6_KUNIT_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/trigger6-kunit}
JOBS=${JOBS:-$(nproc)}
TREE=$CACHE/linux-$KV
BUILD=$CACHE/build-$KV
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$CACHE"

# --- kernel, rebuilt when kunit-vm.config (version, options) changes ----------
STAMP=$(sha256sum < "$HERE/kunit-vm.config" | cut -c1-16)
if [ "$(cat "$BUILD/.t6-stamp" 2>/dev/null)" != "$STAMP" ]; then
	if [ ! -d "$TREE" ]; then
		echo ">> downloading linux-$KV"
		curl -sSfL -o "$CACHE/linux-$KV.tar.xz" "$KURL"
		echo "$KSHA  $CACHE/linux-$KV.tar.xz" | sha256sum -c --quiet
		# unpack next to it and move it in place: an interrupted unpack
		# leaves no half tree that a later run would take for complete
		rm -rf "$CACHE/.unpack"
		mkdir "$CACHE/.unpack"
		tar -xJf "$CACHE/linux-$KV.tar.xz" -C "$CACHE/.unpack"
		mv "$CACHE/.unpack/linux-$KV" "$TREE"
		rm -rf "$CACHE/.unpack" "$CACHE/linux-$KV.tar.xz"
	fi
	echo ">> building linux-$KV with KUnit and KASAN (once; takes a while)"
	rm -rf "$BUILD"
	make -s -C "$TREE" O="$BUILD" x86_64_defconfig
	"$TREE/scripts/kconfig/merge_config.sh" -m -O "$BUILD" "$BUILD/.config" \
		"$HERE/kunit-vm.config" >/dev/null
	make -s -C "$TREE" O="$BUILD" olddefconfig
	# every option of the fragment must have survived olddefconfig
	while IFS= read -r line; do
		case $line in CONFIG_*=n) opt=${line%=n}
			grep -q "^$opt=" "$BUILD/.config" && { echo "!! $opt is set"; exit 1; } ;;
		CONFIG_*) grep -qx "$line" "$BUILD/.config" || { echo "!! $line missing"; exit 1; } ;;
		esac
	done < "$HERE/kunit-vm.config"
	make -s -C "$TREE" O="$BUILD" -j"$JOBS"
	# keep what an external module build needs, drop the object files
	find "$BUILD" -name '*.o' -not -path "$BUILD/scripts/*" \
		-not -path "$BUILD/tools/*" -delete
	echo "$STAMP" > "$BUILD/.t6-stamp"
fi

# --- module with the tests, initramfs ---------------------------------------
echo ">> building trigger6.ko with T6_KUNIT=1"
cp -r "$SRC/kernel" "$WORK/kernel"
make -s -C "$BUILD" M="$WORK/kernel" T6_KUNIT=1 W=1 -j"$JOBS" modules
gcc -static -O2 -Wall -Wextra -o "$WORK/init" "$HERE/kunit-init.c"
cat > "$WORK/initramfs.list" <<EOF
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
file /init $WORK/init 0755 0 0
file /trigger6.ko $WORK/kernel/trigger6.ko 0644 0 0
EOF
"$BUILD/usr/gen_init_cpio" "$WORK/initramfs.list" > "$WORK/initramfs.cpio"

# --- boot ------------------------------------------------------------------
ACCEL=(-cpu max)
if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then
	ACCEL=(-enable-kvm -cpu host)
else
	echo ">> /dev/kvm not usable: emulating, this is slow"
fi
LOG=$CACHE/last-run.log
QEMU=(qemu-system-x86_64 "${ACCEL[@]}" -m 1024 -smp 2 -nographic -no-reboot
	-kernel "$BUILD/arch/x86/boot/bzImage" -initrd "$WORK/initramfs.cpio"
	-append "console=ttyS0 panic=-1 oops=panic")
echo ">> booting the VM (log: $LOG)"
if [ -n "${T6_VM_LOCK:-}" ]; then
	flock -s "$T6_VM_LOCK" timeout 900 "${QEMU[@]}" > "$LOG" 2>&1 || true
else
	timeout 900 "${QEMU[@]}" > "$LOG" 2>&1 || true
fi

# --- results ----------------------------------------------------------------
sed -i 's/\r$//' "$LOG"	# the serial console ends lines with CR LF
fail=0
grep -q "T6-KUNIT: loaded" "$LOG" || { echo "!! module did not load"; fail=1; }
for suite in trigger6_drv trigger6_connector; do
	grep -qE "(^|[] ])ok [0-9]+ $suite$" "$LOG" ||
		{ echo "!! suite $suite did not pass"; fail=1; }
done
# kernel warnings look like "WARNING: CPU: 0 PID: 1 at ..."; CPU vulnerability
# notices at boot also contain "WARNING:" and are not failures
if grep -E "not ok |BUG: KASAN|Kernel panic|Oops|WARNING: CPU:|Call Trace" "$LOG"; then
	fail=1
fi
passed=$(grep -cE "ok [0-9]+ t6_test_" "$LOG" || true)
failed=$(grep -cE "not ok [0-9]+ t6_test_" "$LOG" || true)
echo ">> KUnit on linux-$KV with KASAN: $((passed - failed)) tests passed, $failed failed"
exit $fail
