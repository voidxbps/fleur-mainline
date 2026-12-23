#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <stdint.h>

static volatile uint32_t *regs;

static void show(const char *name, int off)
{
    uint32_t seen[512];
    int nseen = 0;
    for (long i = 0; i < 3000000; i++) {
        uint32_t v = regs[off / 4];
        int found = 0;
        for (int j = 0; j < nseen; j++) if (seen[j] == v) { found = 1; break; }
        if (!found && nseen < 512) seen[nseen++] = v;
    }
    printf("%s (0x%x) distinct=%d:", name, off, nseen);
    for (int j = 0; j < nseen && j < 12; j++) printf(" %08x", seen[j]);
    printf("\n");
}

int main(void)
{
    int fd = open("/dev/mem", O_RDONLY);
    if (fd < 0) { perror("open"); return 1; }
    regs = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0x11016000UL);
    if (regs == MAP_FAILED) { perror("mmap"); return 1; }
    show("TIMING", 0x20);
    show("LTIMING", 0x2c);
    show("IO_CONFIG", 0x34);
    show("SDA_TIMING", 0x3c);
    show("CLOCK_DIV", 0x48);
    show("CONTROL", 0x10);
    return 0;
}
