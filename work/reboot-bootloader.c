// SPDX-License-Identifier: GPL-2.0
/* Reboot into the Android bootloader via the RESTART2 magic-string
 * syscall (the mechanism Android's /system/bin/reboot uses). The
 * MediaTek reboot driver records REBOOT_BOOTLOADER, which LK honours
 * by entering fastboot mode. Runs on-device as root. */
#include <errno.h>
#include <linux/reboot.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(void)
{
	const char *magic = "bootloader";

	if (syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
		    LINUX_REBOOT_CMD_RESTART2, magic) < 0) {
		fprintf(stderr, "reboot(%s) failed: %s\n", magic,
			strerror(errno));
		return 1;
	}
	return 0;
}
