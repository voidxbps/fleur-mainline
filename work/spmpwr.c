// SPDX-License-Identifier: GPL-2.0
/* spmpwr <ctl_offs_hex> <sta_mask_hex> [label]
 * Power on one MT6785-style SPM domain via /dev/mem, replicating
 * scpsys_ctl_pwrseq_on(): set ON+ON2ND, poll PWR_STATUS, clear
 * CLK_DIS+ISO, set RST_B. SPM base fixed at 0x10006000. */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <time.h>

static volatile uint32_t *spm;

static uint32_t rd(unsigned off)
{
	return spm[off / 4];
}
static void wr(unsigned off, uint32_t v)
{
	spm[off / 4] = v;
	printf("  W %03x = %08x\n", off, v);
}

int main(int argc, char **argv)
{
	if (argc < 3) {
		fprintf(stderr, "usage: %s <ctl_offs> <sta_mask> [label]\n", argv[0]);
		return 1;
	}
	unsigned ctl = strtoul(argv[1], NULL, 0);
	uint32_t mask = strtoul(argv[2], NULL, 0);
	const char *label = argc > 3 ? argv[3] : "?";

	int fd = open("/dev/mem", O_RDWR | O_SYNC);
	if (fd < 0) {
		perror("open /dev/mem");
		return 1;
	}
	spm = mmap(NULL, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0x10006000);
	if (spm == MAP_FAILED) {
		perror("mmap");
		return 1;
	}

	printf("%s ctl=%03x mask=%08x sta(before)=%08x ctl(before)=%08x\n",
	       label, ctl, mask, rd(0x160), rd(ctl));

	/* set PWR_ON (bit2) + PWR_ON_2ND (bit3) */
	wr(ctl, rd(ctl) | (1u << 2) | (1u << 3));

	struct timespec ts = { 0, 1000 * 1000 };
	int i, on = 0;
	for (i = 0; i < 200; i++) {
		if (rd(0x160) & mask) {
			on = 1;
			break;
		}
		nanosleep(&ts, NULL);
	}
	printf("  poll sta: %s after %d ms (sta=%08x)\n", on ? "ON" : "TIMEOUT",
	       i, rd(0x160));
	if (!on)
		return 2;

	/* clear CLK_DIS (bit4) + ISO (bit1), set RST_B (bit0) */
	wr(ctl, rd(ctl) & ~((1u << 4) | (1u << 1)) | (1u << 0));
	printf("  ctl(after)=%08x sta=%08x sta2=%08x\n", rd(ctl), rd(0x160), rd(0x164));
	return 0;
}
