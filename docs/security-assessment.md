# Design and security assessment

This page describes who and what takes part in the system (actors and actions), where the trust boundaries are, and
the most likely and most harmful security problems with how the project counters them. It is reviewed at each minor
release; last review: 1.3.0-beta1 (2026-12).

## Actors and actions

| Actor | Runs as | Actions |
|---|---|---|
| **The adapter** (MCT Trigger 6, USB) | Hardware, firmware not controlled by this project | Reports its capabilities (device information block, mode table), the monitor's EDID, and events (monitor plugged, flip done); receives frames, cursor images, audio and commands over USB |
| **Kernel module** `trigger6.ko` | Kernel | Binds to the adapter's USB interface; offers a DRM/KMS device (`/dev/dri/cardN`), an ALSA sound card, the bridge device `/dev/trigger6-<bus>-<dev>-out0-nv12`, and `t6_metrics` and `t6_modes` in sysfs; converts or forwards frames and sends them to the adapter |
| **Desktop compositor or X server** | The user of the seat | Opens the DRM device (access granted to the active seat user by logind), sets modes, creates framebuffers, submits frames and damage, moves the cursor |
| **Helper** `trigger6-fast` | root, in a sandboxed systemd system service per adapter (`trigger6-fast@.service`: no capabilities, no network, read-only system, only its own bridge device) | Reads frames from the bridge device, converts them to NV12 with libyuv, writes them back |
| **udev and logind** | System | Apply `71-trigger6.rules`: give the active seat user access (uaccess ACL) to the DRM device, and start the helper service for the bridge device |
| **Sound server** (PipeWire, PulseAudio) | The user of the seat | Plays audio through the ALSA card |
| **Administrator** | root | Loads the module, sets module parameters (including `quirks=`) |

Data path: compositor framebuffer → kernel module (copies the picture, or only the changed area) → helper over the
bridge device (NV12) or the in-kernel conversion → USB bulk transfers → adapter. [README "How it works"](../README.md#how-it-works)
describes it in detail.

## Trust boundaries

1. **USB device → kernel.** Everything the adapter reports (EDID, mode table, device information, events, transfer
   status) is untrusted input: a faulty or malicious USB device must not be able to corrupt kernel memory.
2. **User space → kernel.** The compositor (DRM ioctls: framebuffers, modes, damage) and the helper (bridge device:
   packets of picture data) pass data and sizes into the kernel.
3. **Users of the machine.** The picture on the adapter is the seat user's screen: no user may read it from, or
   write it to, the bridge device; only the helper service can.

## Threats and mitigations

| # | Threat | Likelihood / impact | Mitigation |
|---|---|---|---|
| 1 | Memory-safety bug in the copy or conversion of frames, for example sizes from different sources disagreeing (issue #2: an output larger than the framebuffer after a monitor swap on Xorg) | Likely / high (kernel oops, reading kernel memory) | Copies bounded by the plane's source rectangle and the destination size, under the lock that guards size changes; KUnit regression test under KASAN; sparse and cppcheck in CI |
| 2 | Crafted or broken data from the USB device (EDID, extension blocks, mode table, events) | Possible / high | EDID checksum checked, extension blocks kept only up to the first bad one, at most `T6_EDID_MAX_BLOCKS`; mode table read with its exact length; timings limited to the adapter's maximum size and clock; KUnit tests for the EDID parsing |
| 3 | A local user reads or injects the screen picture through the bridge device | Possible / medium | The device node is created `0600` root-only and gets no uaccess ACL; only the helper's system service opens it, and its sandbox allows it no other device node (`DeviceAllow=/dev/%i`); one opener at a time |
| 4 | Malformed packets on the bridge device (sizes, formats) | Possible / high | Every packet is checked before use: magic, format, width and height within the output's limit and even, stride and length must match exactly, and the data must fit the staging buffer |
| 5 | Unplugging during use (races, use after free) | Likely / high | `drm_dev_enter`/`drm_dev_exit` around every device access and `drm_dev_unplug` on disconnect; USB transfers cancelled and waited for; tested with unplugs while sending |
| 6 | A hung, slow or crashed helper stops the display, or stalls the driver | Likely / low | The kernel converts frames itself when the helper has not answered for 200 ms, and drops a helper frame that arrives after that; frames are copied to and from the helper with page faults off under the driver's locks, so slow helper memory cannot hold them; the service restarts a crashed helper |
| 7 | Repeated USB transport errors | Possible / low | Frame traffic on that output is halted and logged ("Halting T6 frame traffic ...") instead of retrying endlessly |
| 8 | Tampered source or packages | Unlikely / high | Releases built from the tag tarball in clean containers, SHA-256 checksums published; CI token read-only, no secrets; the default branch accepts only reviewed pull requests with passing checks |

Out of scope: the Xorg crash when the USB adapter is unplugged (a bug in Xorg), the adapter's firmware, and the
security of the distributions' kernel, libyuv and C library.

## Most likely and most harmful

Memory-safety bugs in kernel code that handles sizes from several sources (threats 1, 2 and 4) are both the most
likely and the most harmful. They are why every change runs through KASAN-instrumented KUnit tests, sparse and
cppcheck, and why a fix for such a bug comes with a regression test (see the test policy in
[CONTRIBUTING.md](../CONTRIBUTING.md)). Report suspected problems privately as described in
[SECURITY.md](../SECURITY.md).
