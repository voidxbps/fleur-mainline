#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>

static int probe_addr(int fd, int addr)
{
    struct i2c_msg msg = { .addr = addr, .flags = 0, .len = 1, .buf = (unsigned char[]){0x00} };
    struct i2c_rdwr_ioctl_data rdwr = { .msgs = &msg, .nmsgs = 1 };
    /* zero-length write = ACK probe */
    msg.len = 0;
    return ioctl(fd, I2C_RDWR, &rdwr) < 0 ? -1 : 0;
}

static int read_reg(int fd, int addr, int reg, unsigned char *out)
{
    unsigned char r = reg;
    struct i2c_msg msgs[2] = {
        { .addr = addr, .flags = 0, .len = 1, .buf = &r },
        { .addr = addr, .flags = I2C_M_RD, .len = 1, .buf = out },
    };
    struct i2c_rdwr_ioctl_data rdwr = { .msgs = msgs, .nmsgs = 2 };
    return ioctl(fd, I2C_RDWR, &rdwr) < 0 ? -1 : 0;
}

int main(int argc, char **argv)
{
    int buses[20]; for(int i=0;i<20;i++) buses[i]=i;
    int addrs[128]; for (int i=8;i<0x78;i++) addrs[i]=i;
    for (int bi = 0; bi < 20; bi++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/i2c-%d", buses[bi]);
        int fd = open(path, O_RDWR);
        if (fd < 0) { printf("bus %d: open fail\n", buses[bi]); continue; }
        for (unsigned ai = 8; ai < 0x78; ai++) {
            int a = addrs[ai];
            if (probe_addr(fd, a) == 0) {
                unsigned char v = 0xEE;
                int r = read_reg(fd, a, 0x00, &v);
                printf("bus %d addr 0x%02x ACK reg0=%s0x%02x\n", buses[bi], a, r==0?"":"(readfail) ", v);
            }
        }
        close(fd);
    }
    return 0;
}
