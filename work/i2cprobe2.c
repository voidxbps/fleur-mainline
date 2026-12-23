#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>

static int read_reg(int fd, int addr, int reg, unsigned char *out)
{
    unsigned char r = reg;
    struct i2c_msg msgs[2] = {
        { .addr = addr, .flags = 0, .len = 1, .buf = &r },
        { .addr = addr, .flags = I2C_M_RD, .len = 1, .buf = out },
    };
    struct i2c_rdwr_ioctl_data rdwr = { .msgs = msgs, .nmsgs = 2 };
    return ioctl(fd, I2C_RDWR, &rdwr) < 0 ? -errno : 0;
}

int main(void)
{
    /* focus: bus5 addrs + bus1 control addrs */
    struct { int bus; int addr; } targets[] = {
        {5,0x34},{5,0x18},{5,0x35},{1,0x0c},{1,0x10},{1,0x50},{1,0x60},
        {6,0x34},{6,0x28},{2,0x0c},{4,0x18},{0,0x38},{3,0x1a},{7,0x36},{8,0x36},{9,0x4e},
    };
    for (unsigned t = 0; t < sizeof(targets)/sizeof(targets[0]); t++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/i2c-%d", targets[t].bus);
        int fd = open(path, O_RDWR);
        if (fd < 0) { printf("bus %d open fail\n", targets[t].bus); continue; }
        unsigned char v = 0xEE;
        int r = read_reg(fd, targets[t].addr, 0x00, &v);
        printf("bus %d addr 0x%02x: %s val=0x%02x\n", targets[t].bus, targets[t].addr,
               r==0?"OK":strerror(-r), v);
        close(fd);
    }
    return 0;
}
