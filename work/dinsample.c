#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <stdint.h>

int main(int argc, char **argv)
{
    unsigned long phys = 0x10005240UL;
    int fd = open("/dev/mem", O_RDONLY);
    if (fd < 0) { perror("open /dev/mem"); return 1; }
    volatile uint32_t *p = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, phys & ~0xFFFUL);
    if (p == MAP_FAILED) { perror("mmap"); return 1; }
    p += (phys & 0xFFF) / 4;
    long low26 = 0, low27 = 0, samples = 0;
    uint32_t prev = *p;
    long trans = 0;
    for (long i = 0; i < 2000000; i++) {
        uint32_t v = *p;
        samples++;
        if (!(v & (1u << 26))) low26++;
        if (!(v & (1u << 27))) low27++;
        if ((v ^ prev) & 0x0c000000u) trans++;
        prev = v;
    }
    printf("samples=%ld scl_low=%ld sda_low=%ld transitions=%ld last=0x%08x\n",
           samples, low26, low27, trans, prev);
    return 0;
}
