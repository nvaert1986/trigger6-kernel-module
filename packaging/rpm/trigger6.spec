# SPDX-License-Identifier: GPL-2.0-only
#
# Fedora packages trigger6-dkms (kernel module source for DKMS) and
# trigger6-fast (helper, udev rule, systemd service). Build from the
# release tarball, for example in a Fedora container:
#   rpmbuild -ba --define "_sourcedir $PWD" trigger6.spec

Name:           trigger6
# Upstream's version string: tag, tarball directory and DKMS. A pre-release
# like 1.2.1-beta1 becomes Version 1.2.1~beta1, which sorts below 1.2.1.
%global upver 1.3.0-beta2
Version:        1.3.0~beta2
Release:        1%{?dist}
Summary:        Linux DRM driver for MCT Trigger 6 USB to HDMI adapters
License:        GPL-2.0-only
URL:            https://github.com/nvaert1986/trigger6-kernel-module
Source0:        %{url}/archive/refs/tags/v%{upver}/trigger6-kernel-module-%{upver}.tar.gz

BuildRequires:  gcc
BuildRequires:  systemd-rpm-macros

%description
Out-of-tree DRM/KMS kernel module and a user-space helper for the MCT
"T6 USB Station" chipset, as in the StarTech USB32HDES USB 3.0 to HDMI
adapter (USB ID 0711:5601) and the j5create JCA365 dual HDMI adapter
(USB ID 0711:561a); the j5create JUA254 (USB ID 0711:5600) is untested.
Only Trigger 6 based adapters work: units with a Trigger 5 chip (USB IDs
0711:58xx), as some USB32HDES units have, are not supported.

%package -n trigger6-dkms
Summary:        DRM/KMS driver for MCT Trigger 6 USB to HDMI adapters (DKMS)
BuildArch:      noarch
Requires:       dkms >= 3.0
Requires:       kmod
# headers must be there before %%post builds the module
Requires(post): kernel-devel
# DKMS needs it to create its key and sign the module (Secure Boot)
Recommends:     openssl
Recommends:     trigger6-fast

%description -n trigger6-dkms
Out-of-tree kernel module for the MCT "T6 USB Station" chipset, as in the
StarTech USB32HDES USB 3.0 to HDMI adapter (USB ID 0711:5601) and the
j5create JCA365 dual HDMI adapter (USB ID 0711:561a): display, hardware
cursor, gamma table and HDMI audio. The j5create JUA254 (USB ID 0711:5600)
is untested. Only Trigger 6 based adapters work: units with a Trigger 5
chip (USB IDs 0711:58xx), as some USB32HDES units have, are not supported.
DKMS builds it for every installed kernel that has kernel-devel installed.

%package -n trigger6-fast
Summary:        SIMD NV12 helper for the trigger6 USB display driver
# loaded with dlopen(), so rpm cannot find it by itself
Requires:       libyuv.so.0()(64bit)
Recommends:     trigger6-dkms

%description -n trigger6-fast
User-space helper that converts the desktop picture to NV12 with libyuv for
the trigger6 driver (about 60 instead of 29 frames per second at 1920x1080).
A udev rule gives the logged-in user access to the display and starts the
helper as a sandboxed system service for each adapter, also at boot.

%prep
%autosetup -n trigger6-kernel-module-%{upver}

%build
%{__cc} %{optflags} -pthread -o trigger6-fast userspace/trigger6-fast.c -ldl %{build_ldflags}

%install
install -d %{buildroot}%{_usrsrc}/trigger6-%{upver}/kernel
install -m 0644 kernel/Kbuild kernel/Makefile kernel/*.c kernel/*.h \
	%{buildroot}%{_usrsrc}/trigger6-%{upver}/kernel/
install -m 0644 dkms.conf LICENSE README.md %{buildroot}%{_usrsrc}/trigger6-%{upver}/
install -Dm 0644 packaging/debian13/trigger6.conf %{buildroot}%{_sysconfdir}/modprobe.d/trigger6.conf
install -Dm 0755 trigger6-fast %{buildroot}%{_bindir}/trigger6-fast
install -Dm 0644 packaging/debian13/71-trigger6.rules %{buildroot}%{_udevrulesdir}/71-trigger6.rules
# a system service, started by the udev rule for each adapter (also at boot)
install -Dm 0644 packaging/debian13/trigger6-fast@.service %{buildroot}%{_unitdir}/trigger6-fast@.service

%post -n trigger6-dkms
dkms add -m trigger6 -v %{upver} >/dev/null 2>&1 || :
for k in /lib/modules/*; do
	[ -e "$k/build" ] || continue
	dkms install -m trigger6 -v %{upver} -k "${k##*/}" || \
		echo "trigger6: DKMS build for ${k##*/} failed" >&2
done
:

%preun -n trigger6-dkms
# Only on removal: on an upgrade the new package's %post has already run,
# and with the same version this would remove the module it just built.
if [ $1 -eq 0 ]; then
	dkms remove -m trigger6 -v %{upver} --all >/dev/null 2>&1 || :
fi

%post -n trigger6-fast
# Reload here: systemd's and udev's file triggers only run after %%post.
if [ -d /run/systemd/system ]; then
	systemctl daemon-reload >/dev/null 2>&1 || :
	# an upgrade: running helpers switch to the new binary and unit
	if [ $1 -ge 2 ]; then
		systemctl try-restart 'trigger6-fast@*.service' >/dev/null 2>&1 || :
	fi
fi
# start the helper for an adapter that is attached now
if command -v udevadm >/dev/null 2>&1; then
	udevadm control --reload-rules >/dev/null 2>&1 || :
	for d in /sys/class/misc/trigger6-*; do
		[ -e "$d" ] && udevadm trigger --action=add "$d" >/dev/null 2>&1 || :
	done
fi
:

%preun -n trigger6-fast
# Only on removal (an upgrade restarts them in %%post): stop the helpers,
# which would otherwise keep running without their files.
if [ $1 -eq 0 ] && [ -d /run/systemd/system ]; then
	systemctl stop 'trigger6-fast@*.service' >/dev/null 2>&1 || :
fi
:

%files -n trigger6-dkms
%license LICENSE
%{_usrsrc}/trigger6-%{upver}/
%config(noreplace) %{_sysconfdir}/modprobe.d/trigger6.conf

%files -n trigger6-fast
%license LICENSE
%{_bindir}/trigger6-fast
%{_udevrulesdir}/71-trigger6.rules
%{_unitdir}/trigger6-fast@.service

%changelog
* Sun Dec 27 2026 nvaert1986 <25772781+nvaert1986@users.noreply.github.com> - 1.3.0~beta2-1
- Pre-release 1.3.0-beta2: a reconnected monitor gets a fresh picture also when the desktop did not change, and the other output of a dual adapter gets its picture back after the restart that a reconnect causes.

* Thu Dec 17 2026 nvaert1986 <25772781+nvaert1986@users.noreply.github.com> - 1.3.0~beta1-1
- Pre-release 1.3.0-beta1 (untested on the adapter): larger modes up to each output's own mode table (up to 3840x2160 at 30 Hz on output 0 of the tested adapters), frame buffers sized per output, the vendor's device memory layout, adapter model table and quirks= parameter, helper frames copied without page faults under the driver's locks, late helper frames dropped.

* Sat Dec 12 2026 nvaert1986 <25772781+nvaert1986@users.noreply.github.com> - 1.2.2~beta1-1
- Pre-release 1.2.2-beta1: j5create JCA365 dual HDMI adapter (0711:561a) supported, workqueue and cursor blend-mode warnings fixed, t6_modes lists the adapter's modes, review fixes; the package stops the helpers on removal and restarts them on upgrade.

* Mon Dec 07 2026 nvaert1986 <25772781+nvaert1986@users.noreply.github.com> - 1.2.1-1
- Release 1.2.1: the 1.2.1-beta1 fixes plus review fixes. The helper runs as a sandboxed system service per adapter (the bridge node stays root-only), atomic mode sets are checked, two unplug races closed, %%preun removes the module only on removal.

* Sun Dec 06 2026 nvaert1986 <25772781+nvaert1986@users.noreply.github.com> - 1.2.1~beta1-1
- Pre-release 1.2.1-beta1 (fixes untested on the adapter): no read past the framebuffer after a monitor swap on Xorg, helper also started at login, builds on kernel 6.8.

* Tue Nov 10 2026 nvaert1986 <25772781+nvaert1986@users.noreply.github.com> - 1.2.0-1
- Release 1.2.0: partial updates, USB 2 support, optional vblank timer, rectangle writes in flight.

* Fri Nov 06 2026 nvaert1986 <25772781+nvaert1986@users.noreply.github.com> - 1.1.0-1
- Release 1.1.0: HDMI audio, hardware cursor, gamma table, full EDID, ELD and jack.
