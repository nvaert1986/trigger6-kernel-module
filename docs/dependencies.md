# Dependencies: how they are selected, obtained and tracked

## What the project depends on

| Part | Depends on | Notes |
|---|---|---|
| Kernel module (`kernel/`) | The Linux kernel's own interfaces only (DRM/KMS, USB, ALSA for HDMI audio) | Supported kernels: 6.12 LTS and newer. No third-party code |
| Helper (`userspace/trigger6-fast.c`) | The C library, and libyuv, loaded at run time with `dlopen()` | Without libyuv the driver falls back to its slower in-kernel conversion |
| Building | gcc, make, the kernel headers of the target kernel; DKMS for automatic rebuilds | Distribution packages in README "Requirements" |
| Tests (`tests/`) | sparse, cppcheck, QEMU, and a pinned Linux LTS release for the KUnit VM | See [tests/README.md](../tests/README.md) |

## Selecting dependencies

* As few as possible. The module uses only kernel interfaces; the helper only the C library and libyuv. A new
  dependency needs a clear benefit that the kernel or the C library cannot provide.
* Only free software that the major distributions package (Debian, Ubuntu, Fedora, Arch Linux, Gentoo), so users get
  it, and its security updates, from their distribution.
* No vendored copies of other projects, no vendor binaries or firmware in this repository, and no language package
  registries.

## Obtaining dependencies

* Users and the packages install dependencies through the distribution's package manager (apt, dnf, pacman,
  Portage); the packages declare them (`packaging/deb/build-deb.sh`, `packaging/rpm/trigger6.spec`,
  `packaging/arch/PKGBUILD`, and the Gentoo overlay's ebuild).
* Kernel headers come from the distribution, matching the installed kernel.
* The KUnit VM downloads one pinned Linux LTS release from kernel.org over HTTPS and checks its SHA-256 against the
  value pinned in `tests/kunit-vm.config` (taken from kernel.org's signed `sha256sums.asc`).
* CI uses the official distribution container images and GitHub's own actions (`actions/checkout`, `actions/cache`,
  `actions/upload-artifact`).

## Tracking dependencies

* README "Requirements" and [packaging/debian13/DEPENDENCIES.md](../packaging/debian13/DEPENDENCIES.md) list the
  dependencies; DEPENDENCIES.md gets a section per release saying what changed.
* Kernel interface changes are detected from the target kernel's headers in `kernel/Kbuild`, and CI builds against
  the oldest supported kernel series (Debian 13, 6.12), Ubuntu 24.04 (6.8) and the newest kernel (Arch Linux) on every
  push, so a new kernel that breaks the build shows up quickly.
* Security updates of libyuv, the C library and the kernel reach users through their distributions; this project
  pins none of them. The pinned test kernel is updated to a newer LTS release when needed.
