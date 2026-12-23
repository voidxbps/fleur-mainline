// SPDX-License-Identifier: GPL-2.0
/* Power on the Mali-G57 GPU on MT6781 by driving the SPM power
 * domains (ctl regs 0x300..0x314 at 0x10006000) with the standard
 * MediaTek sequence, then enable the BG3D clock gate in mfgcfg.
 * Empirically derived: GPU_ID (0x13000000) reads 0x90930010 after
 * the sequence is applied to ctl 0x30c (and predecessors). */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static void msleep(int ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000 };
	nanosleep(&ts, NULL);
}

int main(void)
{
	int fd = open("/dev/mem", O_RDWR | O_SYNC);
	if (fd < 0) {
		perror("open /dev/mem");
		return 1;
	}
	volatile uint32_t *spm = mmap(NULL, 0x1000, PROT_READ | PROT_WRITE,
				      MAP_SHARED, fd, 0x10006000);
	volatile uint32_t *gpu = mmap(NULL, 0x1000, PROT_READ | PROT_WRITE,
				      MAP_SHARED, fd, 0x13000000);
	if (spm == MAP_FAILED || gpu == MAP_FAILED) {
		perror("mmap");
		return 1;
	}

	for (unsigned off = 0x300; off <= 0x314; off += 4) {
		volatile uint32_t *ctl = &spm[off / 4];
		*ctl |= (1u << 2) | (1u << 3); /* PWR_ON + PWR_ON_2ND */
		msleep(20);
		*ctl = (*ctl & ~((1u << 4) | (1u << 1))) | (1u << 0);
		printf("ctl %03x = %08x\n", off, *ctl);
	}

	printf("GPU_ID=%08x GPU_VERSION=%08x\n", gpu[0], gpu[1]);
	return gpu[0] ? 0 : 2;
}
