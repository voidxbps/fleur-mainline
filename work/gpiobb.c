#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/gpio.h>
#include <stdint.h>

static int fd;
static int lfd = -1;

static void setv(int line, int val)
{
    struct gpiohandle_data data = {{0}};
    data.values[line] = val;
    struct gpiohandle_request r;
    (void)r;
    /* set both lines: caller sets one at a time; use get-modify-set via cached state */
    static unsigned char cur[2] = {1, 1};
    cur[line] = val;
    data.values[0] = cur[0];
    data.values[1] = cur[1];
    ioctl(lfd, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &data);
}

static int getv(int line)
{
    struct gpiohandle_data data = {{0}};
    if (ioctl(lfd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &data) < 0) return -1;
    return data.values[line];
}

static void delay(void)
{
    for (volatile int i = 0; i < 2000; i++) ;
}

static int scl_line = 0, sda_line = 1; /* offsets in req */

static void start(void)
{
    setv(sda_line, 1); setv(scl_line, 1); delay();
    setv(sda_line, 0); delay();
    setv(scl_line, 0); delay();
}

static void stop(void)
{
    setv(sda_line, 0); delay();
    setv(scl_line, 1); delay();
    setv(sda_line, 1); delay();
}

static int write_byte(unsigned char b)
{
    for (int i = 7; i >= 0; i--) {
        setv(sda_line, (b >> i) & 1);
        delay();
        setv(scl_line, 1); delay();
        setv(scl_line, 0); delay();
    }
    setv(sda_line, 1); delay();
    setv(scl_line, 1); delay();
    int ack = getv(sda_line) == 0;
    setv(scl_line, 0); delay();
    return ack;
}

static int probe_addr(int addr)
{
    start();
    int ack = write_byte(addr << 1);
    stop();
    return ack;
}

int main(void)
{
    fd = open("/dev/gpiochip0", O_RDWR);
    if (fd < 0) { perror("open gpiochip0"); return 1; }
    struct gpiohandle_request hreq = {0};
    hreq.lineoffsets[0] = 154; /* SCL5 */
    hreq.lineoffsets[1] = 155; /* SDA5 */
    hreq.flags = GPIOHANDLE_REQUEST_OPEN_DRAIN | GPIOHANDLE_REQUEST_OUTPUT;
    hreq.default_values[0] = 1;
    hreq.default_values[1] = 1;
    strcpy(hreq.consumer_label, "gpiobb");
    hreq.lines = 2;
    if (ioctl(fd, GPIO_GET_LINEHANDLE_IOCTL, &hreq) < 0) { perror("request"); return 1; }
    lfd = hreq.fd;
    printf("requested ok\n");
    /* toggle test: read back levels after setting */
    setv(0, 0); setv(1, 0);
    printf("after drive both 0: scl=%d sda=%d\n", getv(0), getv(1));
    setv(0, 1); setv(1, 1);
    printf("after drive both 1: scl=%d sda=%d\n", getv(0), getv(1));
    int addrs[] = {0x34, 0x18, 0x35, 0x52, 0x2b};
    for (unsigned i = 0; i < 5; i++) {
        int ack = probe_addr(addrs[i]);
        printf("addr 0x%02x: %s\n", addrs[i], ack ? "ACK" : "NACK");
    }
    return 0;
}
