# Contributing to trigger6

Thanks for helping. Bug reports, test results on other adapters or monitors, and code are all welcome. Please write
in English: issues, pull requests, commit messages and code comments.

## Reporting bugs and requesting features

Open an issue: <https://github.com/nvaert1986/trigger6-kernel-module/issues>. The issue tracker is the public,
searchable record of reports and answers. For a bug, please include:

* the driver version (`modinfo -F version trigger6`), kernel (`uname -r`) and distribution;
* the adapter (`lsusb | grep 0711`; only Trigger 6 adapters, `0711:56xx`, are supported), the monitor, and the USB port (USB 3 or USB 2); for an adapter other than the
  StarTech USB32HDES also `cat /sys/bus/usb/drivers/trigger6/*/t6_modes` (1.2.2-beta1 and newer);
* the desktop session (Wayland or Xorg, which desktop) and whether `trigger6-fast` runs
  (`systemctl status 'trigger6-fast@*'`; 1.2.1-beta1 and older: `systemctl --user status trigger6-fast`);
* what you did, what you expected and what happened, and the driver's kernel log lines
  (`dmesg | grep -i trigger6`).

**Security problems** go through the private route in [SECURITY.md](SECURITY.md), not through a public issue.

## Contributing code

Send a pull request against `main`. Requirements for a change to be accepted:

* **Coding style:** the Linux kernel coding style
  ([Documentation/process/coding-style.rst](https://www.kernel.org/doc/html/latest/process/coding-style.html)) for
  `kernel/`. `scripts/checkpatch.pl --no-tree` from a kernel source tree reports no errors or warnings on your diff
  (explain any exception in the pull request). The helper follows the style of `userspace/trigger6-fast.c`.
* **No warnings:** `make check` (below) builds the module with `W=1` and sparse, and the helper with `-Wall
  -Wextra`, without warnings.
* **Tests:** see the test policy below.
* **Supported kernels:** 6.8 and newer (CI builds against 6.8, 6.12 and the newest kernel). Kernel API differences
  are detected in `kernel/Kbuild` from the target headers, in the style of the existing checks (no version number
  comparisons).
* **New adapters and adapter differences:** add the USB ID with a model entry in `kernel/trigger6_model.c`. Code
  checks the per-output limits and quirk flags, never the model (see "Adapter models and quirks" in the README).
* **One logical change per commit**, with a message that says why the change is made. Mention which hardware you
  tested on (adapter, monitor, distribution, desktop session), or that you could not test on hardware.
* **No personal data** in code, tests or commit messages: use invented example data.
* **License:** contributions are accepted under the project's license, GPL-2.0-only (see [LICENSE](LICENSE)).

### Test policy

New functionality and bug fixes come with automated tests wherever the code can be tested without the adapter:
KUnit tests in `kernel/tests/` for driver logic (timings, EDID, partial-update rectangles, frame copies), and the
helper tests in `tests/` for `trigger6-fast`. A bug fix gets a test that fails without the fix where possible.
Parts that only run against the adapter (USB transfers, the chip's responses) are tested by hand on the hardware;
say in the pull request what you tested.

### Running the tests

```bash
make check            # everything below that this machine can run
make check-build      # module with W=1 and sparse against the running kernel's headers; helper with -Wall -Wextra
make check-static     # cppcheck on the driver and the helper
make check-helper     # helper tests (no adapter needed)
make check-kunit      # KUnit tests in a QEMU VM with a KASAN kernel (needs qemu and /dev/kvm or a lot of patience)
```

`tests/README.md` explains what each target needs and how the KUnit VM is built. The same checks run in GitHub
Actions on every push and pull request.

## AI assistance

This project is developed with AI coding assistants, under review of the maintainer. You may use them too, but you
must understand, test and be able to explain what you submit.
