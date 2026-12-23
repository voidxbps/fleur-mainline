#define _GNU_SOURCE
#include <fcntl.h>
#include <unistd.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <string.h>
#include <stdio.h>
#include <dirent.h>

/* Minimal V2-style init: mount rootfs from sdc7 (or vda under QEMU),
 * bind-mount dev/proc/sys, chroot and exec systemd. Writes a UDC
 * listing to /newroot/fleur-udc-info for USB bring-up diagnostics. */
static void kmsg(const char *s)
{
    int fd = open("/dev/kmsg", O_WRONLY);
    if (fd < 0) return;
    write(fd, s, strlen(s));
    close(fd);
}

int main(void)
{
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    kmsg("FLEUR_INIT_V2_START\n");

    mkdir("/newroot", 0755);
    int ok = 0;
    for (int i = 0; i < 30 && !ok; i++) {
        if (mount("/dev/block/sdc59", "/newroot", "ext4", 0, "rw") == 0) { ok = 1; kmsg("FLEUR_INIT_V2_ROOT_SDC59\n"); }
        else if (mount("/dev/block/sdc7", "/newroot", "ext4", 0, "rw") == 0) { ok = 1; kmsg("FLEUR_INIT_V2_ROOT_SDC7\n"); }
        else if (mount("/dev/vda", "/newroot", "ext4", 0, "rw") == 0) ok = 1;
        else sleep(1);
    }
    if (!ok) { kmsg("FLEUR_INIT_V2_ROOT_FAIL\n"); while (1) pause(); }
    kmsg("FLEUR_INIT_V2_ROOT_OK\n");

    /* UDC diagnostic for USB bring-up */
    {
        char buf[4096];
        int n = 0;
        int f = open("/sys/class/udc", O_RDONLY | O_DIRECTORY);
        if (f >= 0) {
            DIR *d = fdopendir(f);
            struct dirent *e;
            while ((e = readdir(d))) {
                if (e->d_name[0] == '.') continue;
                n += snprintf(buf + n, sizeof(buf) - n, "UDC %s\n", e->d_name);
            }
            closedir(d);
        } else {
            n = snprintf(buf, sizeof(buf), "NO_UDC_DIR\n");
        }
        int o = open("/newroot/fleur-udc-info", O_CREAT | O_WRONLY | O_TRUNC, 0644);
        if (o >= 0) { write(o, buf, strlen(buf)); close(o); }
    }

    mkdir("/newroot/dev", 0755);
    mount("/dev", "/newroot/dev", NULL, MS_BIND, NULL);
    mkdir("/newroot/proc", 0755);
    mount("/proc", "/newroot/proc", NULL, MS_BIND, NULL);
    mkdir("/newroot/sys", 0755);
    mount("/sys", "/newroot/sys", NULL, MS_BIND, NULL);
    kmsg("FLEUR_INIT_V2_EXEC_SYSTEMD\n");
    sync();
    chdir("/newroot");
    chroot(".");
    chdir("/");
    execl("/usr/lib/systemd/systemd", "systemd", NULL);
    kmsg("FLEUR_INIT_V2_EXEC_FAIL\n");
    while (1) pause();
    return 1;
}
