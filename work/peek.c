// SPDX-License-Identifier: GPL-2.0
/* peek <phys> <count32> [offset] - dump 32-bit regs via /dev/mem */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	if (argc >= 4 && !strcmp(argv[1], "z")) {
		unsigned long phys = strtoul(argv[2], NULL, 0);
		unsigned long bytes = strtoul(argv[3], NULL, 0);
		int fd = open("/dev/mem", O_RDWR | O_SYNC);
		if (fd < 0) { perror("open"); return 1; }
		void *base = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, phys & ~0xfffUL);
		if (base == MAP_FAILED) { perror("mmap"); return 1; }
		memset((char *)base + (phys & 0xfff), 0, bytes);
		printf("zeroed %lu bytes at %lx\n", bytes, phys);
		return 0;
	}
	if (argc >= 4 && !strcmp(argv[1], "w")) {
		unsigned long phys = strtoul(argv[2], NULL, 0);
		uint32_t val = strtoul(argv[3], NULL, 0);
		int fd = open("/dev/mem", O_RDWR | O_SYNC);
		if (fd < 0) {
			perror("open /dev/mem");
			return 1;
		}
		void *base = mmap(NULL, 0x1000, PROT_READ | PROT_WRITE,
				  MAP_SHARED, fd, phys & ~0xfffUL);
		if (base == MAP_FAILED) {
			perror("mmap");
			return 1;
		}
		volatile uint32_t *p = (volatile uint32_t *)((char *)base + (phys & 0xfff));
		printf("before %08lx: %08x\n", phys, *p);
		*p = val;
		printf("after  %08lx: %08x\n", phys, *p);
		return 0;
	}
	if (argc < 3) {
		fprintf(stderr, "usage: %s <phys_hex> <count32> [offset_hex] | w <phys> <value32>\n", argv[0]);
		return 1;
	}
	unsigned long phys = strtoul(argv[1], NULL, 0);
	int count = atoi(argv[2]);
	unsigned long off = argc > 3 ? strtoul(argv[3], NULL, 0) : 0;
	int fd = open("/dev/mem", O_RDWR | O_SYNC);
	if (fd < 0) {
		perror("open /dev/mem");
		return 1;
	}
	size_t len = off + count * 4;
	void *base = mmap(NULL, len, PROT_READ | PROT_WRITE,
			  MAP_SHARED, fd, phys & ~0xfffUL);
	if (base == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	volatile uint32_t *p = (volatile uint32_t *)((char *)base + (off + (phys & 0xfff)));
	for (int i = 0; i < count; i++)
		printf("%08lx: %08x\n", phys + off + i * 4, p[i]);
	return 0;
}
