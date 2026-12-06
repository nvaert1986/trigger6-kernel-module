// SPDX-License-Identifier: GPL-2.0-only
/*
 * /init of the KUnit VM (tests/kunit-vm.sh): load trigger6.ko, which runs
 * its KUnit suites while loading, then power off. Built statically.
 */
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/reboot.h>
#include <sys/syscall.h>

int main(void)
{
	int fd = open("/trigger6.ko", O_RDONLY | O_CLOEXEC);

	if (fd < 0 || syscall(SYS_finit_module, fd, "", 0)) {
		perror("trigger6.ko");
		printf("T6-KUNIT: load failed\n");
	} else {
		printf("T6-KUNIT: loaded\n");
	}
	fflush(stdout);
	sync();
	reboot(RB_POWER_OFF);
	return 0;
}
