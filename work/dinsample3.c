#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>

int main(void)
{
    int fd = open("/dev/mem", O_RDONLY);
    if (fd < 0) { perror("open"); return 1; }
    long low[4] = {0,0,0,0};
    long samples = 0;
    uint32_t v = 0;
    for (long i = 0; i < 200000; i++) {
        if (pread(fd, &v, 4, 0x10005240) != 4) continue;
        samples++;
        if (!(v & (1u << 18))) low[0]++;
        if (!(v & (1u << 19))) low[1]++;
        if (!(v & (1u << 26))) low[2]++;
        if (!(v & (1u << 27))) low[3]++;
    }
    printf("samples=%ld i2c1_scl=%ld i2c1_sda=%ld i2c5_scl=%ld i2c5_sda=%ld last=0x%08x\n",
           samples, low[0], low[1], low[2], low[3], v);
    return 0;
}
