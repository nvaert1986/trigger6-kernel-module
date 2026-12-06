# Tests

Run everything from the repository root with `make check`, or one part at a time. None of the tests needs the
adapter; what only runs against the hardware is tested by hand (see the test policy in
[CONTRIBUTING.md](../CONTRIBUTING.md)). The same checks run in GitHub Actions
([.github/workflows/ci.yml](../.github/workflows/ci.yml)) on every push and pull request.

| Target | Script | What it checks | Needs |
|---|---|---|---|
| `make check-build` | `check-build.sh` | The module builds with `W=1` and sparse (`C=1`) without warnings in this project's files, also with the KUnit tests when the kernel has `CONFIG_KUNIT`; the helper builds with `-Wall -Wextra -Werror` | gcc, make, kernel headers (`KSRC=`, default: the running kernel), sparse |
| `make check-static` | `check-static.sh` | cppcheck (warning, portability and performance checks) on the driver and the helper | cppcheck |
| `make check-helper` | `helper-tests.sh` | `trigger6-fast` against a missing device, a device it may not open yet (waits, carries on when access arrives, ends when the device goes, stops on SIGTERM) and a file that is not a character device. A stand-in libyuv (`stub-libyuv.c`) is used | gcc; run as a normal user (root skips the access tests) |
| `make check-kunit` | `kunit-vm.sh` | The KUnit suites `trigger6_drv` and `trigger6_connector` (`kernel/tests/`) in a QEMU VM with a KASAN kernel: no failed test, no KASAN report, no warning or oops | gcc, make, flex, bison, bc, perl, libelf and openssl headers, curl, static libc, qemu-system-x86_64; KVM makes it fast |

## KUnit tests

The suites in `kernel/tests/` are included at the end of `trigger6_drv.c` and `trigger6_connector.c` when the
module is built with `make T6_KUNIT=1`, so they can test the driver's static functions; a normal build contains no
test code. They cover the timing blocks and EDID parsing, the EDID mode limits, the partial-update rectangles and
the frame copy, including the regression test for issue #2 (a framebuffer smaller than the output). Loading a module
built this way runs the tests on any kernel with `CONFIG_KUNIT`; the results are in the kernel log.

`kunit-vm.sh` does this in a VM, so it never touches the running system:

1. downloads the Linux LTS release pinned in `kunit-vm.config` and checks its SHA-256 (taken from kernel.org's
   signed `sha256sums.asc`);
2. builds it once with `x86_64_defconfig` plus `kunit-vm.config` (KUnit, KASAN, DRM and USB built in) into the cache
   directory, `T6_KUNIT_CACHE` (default `~/.cache/trigger6-kunit`, a few GB while building);
3. builds `trigger6.ko` with `T6_KUNIT=1` against it, and an initramfs whose `/init` (`kunit-init.c`) loads the
   module and powers off;
4. boots it in QEMU and checks the log (kept as `last-run.log` in the cache directory).

The kernel version and its SHA-256 are pinned in `kunit-vm.config`; the kernel is rebuilt only when that file changes. `T6_VM_LOCK=<file>` makes the
script hold a shared lock on that file while QEMU runs, for machines that must not run other hypervisors at the
same time.
