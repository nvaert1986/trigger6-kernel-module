# SPDX-License-Identifier: GPL-2.0-only
# Checks and tests (see CONTRIBUTING.md and tests/README.md). Building and
# installing the module itself: kernel/Makefile and the README.

check: check-build check-static check-helper check-kunit

check-build:
	tests/check-build.sh

check-static:
	tests/check-static.sh

check-helper:
	tests/helper-tests.sh

check-kunit:
	tests/kunit-vm.sh

.PHONY: check check-build check-static check-helper check-kunit
