# Security policy

## Supported versions

| Version | Security fixes |
|---|---|
| Latest release of the current series (now 1.2.x) | Yes, in the next release of that series |
| Pre-releases of that series | Fixes land there first |
| Older series (1.1.x, 1.0.x) | No: please upgrade |

## Reporting a vulnerability

Please do **not** open a public issue for a security problem. Report it privately through GitHub's private
vulnerability reporting instead:

**<https://github.com/nvaert1986/trigger6-kernel-module/security/advisories/new>**

(or the "Report a vulnerability" button on the repository's **Security** tab). Only you and the maintainer can see
the report.

Please include what you can of the following:

* the driver version (`modinfo -F version trigger6`), kernel version (`uname -r`) and distribution;
* the desktop session (Wayland or Xorg, which desktop) and whether the `trigger6-fast` helper runs;
* what you did, what happened, and what an attacker could do with it (for example read kernel memory, crash the
  system, or gain access to the device without the seat session);
* the kernel log lines from `dmesg` if the kernel reported anything.

## What happens next

* You get a **first response within 14 days**. During a longer absence of the maintainer that may be a short
  acknowledgement, with the analysis after the return.
* Confirmed problems are fixed in the next release of the current series. The release notes and a GitHub security
  advisory name the problem and its fix, and credit you unless you prefer otherwise. Where it fits, a CVE is
  requested through the advisory.
* Please give us a chance to publish the fix before you disclose details publicly; we will agree on a date with you.

## Scope

In scope: the kernel module (`kernel/`), the `trigger6-fast` helper, the bridge device it uses, the udev rule and
systemd unit, and the packages built from this repository.

Out of scope: the Xorg crash when the USB adapter is unplugged (a bug in Xorg, reported to Debian), the adapter's
firmware, and the vendor's drivers for other operating systems.
