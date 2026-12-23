// SPDX-License-Identifier: GPL-2.0
/* Scan SPM ctl regs 0x300..0x360: apply driver power-on sequence
 * (set bits 2,3; poll; clear bits 4,1; set bit 0) to each, watching
 * PWR_STATUS (0x160) and GPU_ID (0x13000000) for changes. */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <time.h>

static volatile uint32_t *spm;
static volatile uint32_t *gpu;

static void msleep(int ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000 };
	nanosleep(&ts, NULL);
}

int main(void)
{
	int fd = open("/dev/mem", O_RDWR | O_SYNC);
	if (fd < 0) {
		perror("open");
		return 1;
	}
	spm = mmap(NULL, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0x10006000);
	gpu = mmap(NULL, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0x13000000);
	if (spm == MAP_FAILED || gpu == MAP_FAILED) {
		perror("mmap");
		return 1;
	}

	printf("initial sta=%08x sta2=%08x gpuid=%08x\n", spm[0x160 / 4],
	       spm[0x164 / 4], gpu[0]);
	for (unsigned off = 0x300; off <= 0x360; off += 4) {
		uint32_t before_sta = spm[0x160 / 4];
		uint32_t before_ctl = spm[off / 4];
		/* pwrseq_on: set ON+ON2ND */
		spm[off / 4] = before_ctl | (1u << 2) | (1u << 3);
		msleep(5);
		uint32_t sta1 = spm[0x160 / 4];
		/* release iso/clkdis, assert rst_b */
		spm[off / 4] = spm[off / 4] & ~((1u << 4) | (1u << 1)) | (1u << 0);
		msleep(5);
		uint32_t sta2 = spm[0x160 / 4];
		if (sta1 != before_sta || sta2 != before_sta || gpu[0] != 0)
			printf("ctl %03x: ctl %08x->%08x sta %08x->%08x/%08x gpuid=%08x\n",
			       off, before_ctl, spm[off / 4], before_sta, sta1,
			       sta2, gpu[0]);
	}
	printf("final sta=%08x gpuid=%08x %08x %08x\n", spm[0x160 / 4],
	       gpu[0], gpu[1], gpu[2]);
	return 0;
}
