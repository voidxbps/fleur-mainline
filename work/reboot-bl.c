#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <stdint.h>

/* Reboot into bootloader: set WDT NONRST_REG2 bit2 (LK fastboot flag),
 * shorten watchdog length, then trigger software watchdog reset.
 * LK sees watchdog reset + NONRST bit2 -> enters fastboot. */
int main(void)
{
    int fd = open("/dev/mem", O_RDWR);
    if (fd < 0) { perror("open /dev/mem"); return 1; }
    volatile uint32_t *wdt = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
                                  MAP_SHARED, fd, 0x10007000UL);
    if (wdt == MAP_FAILED) { perror("mmap wdt"); return 1; }
    /* NONRST_REG2 (0x24): set bit2 */
    wdt[0x24 / 4] |= (1u << 2);
    /* LENGTH (0x04): key | (1sec << 6 << 5) */
    wdt[0x04 / 4] = ((1u << 6) << 5) | 0x8u;
    fprintf(stderr, "bits set, triggering SWRST\n");
    /* SWRST (0x14): key 0x1209, repeated like vendor kernel */
    for (;;) {
        wdt[0x14 / 4] = 0x1209u;
        usleep(5000);
    }
    return 0;
}
